"""Single-camera web control plane; one C++ process owns RTSP decode and inference."""
import base64, hashlib, hmac, json, os, re, secrets, signal, sqlite3, subprocess, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit
from urllib.request import Request, urlopen

os.umask(0o077)
DATA=Path("/data")
DB=DATA/"settings.db"
GALLERY=DATA/"gallery.db"
BINARY="/opt/app/face-alert"
PASSWORD=os.environ.get("ADMIN_PASSWORD","")
USER=os.environ.get("ADMIN_USER","admin")
MAX_PHOTO=8*1024*1024
CAMERA_ID="camera-01"
LOCK=threading.RLock()
WORKER=None
WANT_RUNNING=False
STOP=threading.Event()

def connect():
    db=sqlite3.connect(DB,timeout=8)
    db.execute("PRAGMA busy_timeout=8000")
    db.execute("CREATE TABLE IF NOT EXISTS config(k TEXT PRIMARY KEY,v TEXT NOT NULL)")
    return db

def settings():
    with connect() as db:
        return dict(db.execute("SELECT k,v FROM config"))

def save(values):
    if not values:
        return
    with connect() as db:
        db.executemany("INSERT INTO config(k,v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v",values.items())

def migrate_legacy_camera():
    # Upgrade the temporary multi-camera schema by retaining its first configured camera.
    with connect() as db:
        exists=db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='cameras'").fetchone()
        current=dict(db.execute("SELECT k,v FROM config"))
        if exists and not current.get("rtsp_url"):
            row=db.execute("SELECT name,rtsp FROM cameras ORDER BY enabled DESC,created_at,id LIMIT 1").fetchone()
            if row and row[1]:
                db.executemany("INSERT INTO config(k,v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v",
                               {"camera_name":row[0],"rtsp_url":row[1]}.items())

def validate_rtsp(url):
    try:
        p=urlsplit(url)
        valid=(p.scheme in ("rtsp","rtsps") and p.hostname is not None and p.port not in (0,)
               and len(url)<=4096 and not p.fragment and not any(ord(c)<32 for c in url))
    except ValueError:
        valid=False
    if not valid:
        raise ValueError("RTSP 地址不合法，请检查 rtsp:// 或 rtsps:// 地址")
    return url

def save_camera(name,rtsp):
    name=name.strip()
    if not name or len(name)>100 or any(ord(c)<32 for c in name):
        raise ValueError("摄像机名称不能为空且最多 100 个字符")
    validate_rtsp(rtsp)
    save({"camera_name":name,"rtsp_url":rtsp})

def people():
    if not GALLERY.exists():
        return []
    with sqlite3.connect(GALLERY,timeout=8) as db:
        try:
            return [{"id":a,"name":b,"photos":c} for a,b,c in db.execute(
                "SELECT p.id,p.name,count(e.id) FROM persons p LEFT JOIN embeddings e ON p.id=e.person_id "
                "GROUP BY p.id,p.name ORDER BY p.id")]
        except sqlite3.OperationalError:
            return []

def stop_worker():
    global WORKER
    proc=WORKER
    WORKER=None
    if proc is not None and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=12)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()

def start_worker():
    global WORKER
    if WORKER is not None and WORKER.poll() is None:
        return
    WORKER=None
    cfg=settings()
    rtsp=cfg.get("rtsp_url","")
    if not rtsp:
        raise ValueError("请先保存 RTSP 地址")
    child_env=dict(os.environ)
    child_env.pop("ADMIN_PASSWORD",None)
    child_env.update({
        "SOURCE_TYPE":"rtsp","RTSP_URL":rtsp,"CAMERA_ID":CAMERA_ID,
        "CAMERA_NAME":cfg.get("camera_name","默认摄像机"),
        "FEISHU_WEBHOOK_URL":cfg.get("webhook",""),
        "FEISHU_WEBHOOK_SECRET":cfg.get("secret",""),
        "GALLERY_DB":str(GALLERY)})
    WORKER=subprocess.Popen([BINARY],env=child_env,stdin=subprocess.DEVNULL,
                            stdout=None,stderr=None,close_fds=True)

def restart_worker():
    stop_worker()
    if WANT_RUNNING:
        start_worker()

def supervisor():
    while not STOP.wait(3):
        with LOCK:
            if WANT_RUNNING:
                try:
                    start_worker()
                except Exception as exc:
                    print("worker supervisor error: "+type(exc).__name__,flush=True)

def cli(*args):
    child_env=dict(os.environ,GALLERY_DB=str(GALLERY))
    child_env.pop("ADMIN_PASSWORD",None)
    try:
        result=subprocess.run([BINARY,*args],env=child_env,stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
    except subprocess.TimeoutExpired:
        raise ValueError("人脸注册推理超时")
    if result.returncode:
        raise ValueError("操作失败："+result.stdout.decode("utf-8","replace")[-500:])

def check_webhook(url):
    try:
        p=urlsplit(url)
        valid=(p.scheme=="https" and p.hostname in ("open.feishu.cn","open.larksuite.com")
               and p.username is None and p.password is None and p.port in (None,443)
               and re.fullmatch(r"/open-apis/bot/v2/hook/[A-Za-z0-9_-]+",p.path)
               and not p.query and not p.fragment)
    except ValueError:
        valid=False
    if not valid:
        raise ValueError("仅允许飞书/Lark 官方机器人 Webhook")

def test_webhook():
    cfg=settings()
    url=cfg.get("webhook","")
    check_webhook(url)
    payload={"msg_type":"text","content":{"text":"人员识别告警服务：机器人连接测试"}}
    if cfg.get("secret"):
        ts=str(int(time.time()))
        payload.update(timestamp=ts,sign=base64.b64encode(
            hmac.new((ts+"\n"+cfg["secret"]).encode(),b"",hashlib.sha256).digest()).decode())
    try:
        with urlopen(Request(url,data=json.dumps(payload).encode(),
             headers={"Content-Type":"application/json"}),timeout=8) as response:
            result=json.loads(response.read(65536))
        if str(result.get("code",result.get("StatusCode")))!="0":
            raise ValueError("飞书返回错误，请检查机器人配置")
    except Exception as exc:
        if isinstance(exc,ValueError):
            raise
        raise ValueError("飞书测试失败，请检查网络及机器人配置")

class Handler(BaseHTTPRequestHandler):
    def log_message(self,fmt,*args):
        pass

    def authorized(self):
        expected="Basic "+base64.b64encode((USER+":"+PASSWORD).encode()).decode()
        return secrets.compare_digest(self.headers.get("Authorization",""),expected)

    def reply(self,code,data,content_type="application/json; charset=utf-8"):
        body=data if isinstance(data,bytes) else json.dumps(data,ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type",content_type)
        self.send_header("Content-Length",str(len(body)))
        self.send_header("Cache-Control","no-store")
        self.send_header("X-Content-Type-Options","nosniff")
        self.send_header("X-Frame-Options","DENY")
        self.send_header("Content-Security-Policy","default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' blob:; frame-ancestors 'none'")
        if code==401:
            self.send_header("WWW-Authenticate",'Basic realm="Face Alert"')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if not self.authorized():
            return self.reply(401,{"error":"Authentication required"})
        if self.path in ("/","/app.js","/style.css"):
            name={"/":"index.html","/app.js":"app.js","/style.css":"style.css"}[self.path]
            mime={
                "/":"text/html; charset=utf-8",
                "/app.js":"application/javascript; charset=utf-8",
                "/style.css":"text/css; charset=utf-8",
            }[self.path]
            return self.reply(200,(Path(__file__).parent/name).read_bytes(),mime)
        if self.path=="/api/state":
            with LOCK:
                cfg=settings()
                running=bool(WORKER is not None and WORKER.poll() is None)
                return self.reply(200,{
                    "people":people(),
                    "camera_name":cfg.get("camera_name",""),
                    "rtsp_configured":bool(cfg.get("rtsp_url")),
                    "webhook_configured":bool(cfg.get("webhook")),
                    "secret_configured":bool(cfg.get("secret")),
                    "running":running,
                    "enabled":WANT_RUNNING})
        return self.reply(404,{"error":"Not found"})

    def do_POST(self):
        global WANT_RUNNING
        if not self.authorized():
            return self.reply(401,{"error":"Authentication required"})
        if self.headers.get("X-Requested-With")!="FaceAlert" or self.headers.get("Content-Type","").split(";")[0]!="application/json":
            return self.reply(403,{"error":"Invalid request"})
        try:
            length=int(self.headers.get("Content-Length","0"))
            if length<1 or length>12*1024*1024:
                return self.reply(413,{"error":"Request too large"})
            data=json.loads(self.rfile.read(length))
            if not isinstance(data,dict):
                raise ValueError("Invalid payload")
            with LOCK:
                if self.path=="/api/enroll":
                    person_id=str(data.get("id","")).strip()
                    name=str(data.get("name","")).strip()
                    if not re.fullmatch(r"[A-Za-z0-9_-]{1,64}",person_id) or not name or len(name)>100 or any(ord(c)<32 for c in name):
                        raise ValueError("人员编号格式不正确或姓名无效")
                    if data.get("consent") is not True:
                        raise ValueError("请确认已获得人脸数据处理授权")
                    photo=base64.b64decode(data["photo"],validate=True)
                    if len(photo)>MAX_PHOTO or not (photo.startswith(b"\xff\xd8\xff") or photo.startswith(b"\x89PNG\r\n\x1a\n")):
                        raise ValueError("仅支持不超过 8MB 的 JPEG/PNG")
                    suffix=".jpg" if photo.startswith(b"\xff\xd8") else ".png"
                    with tempfile.NamedTemporaryFile(dir=DATA,suffix=suffix) as image:
                        image.write(photo)
                        image.flush()
                        cli("--enroll",person_id,name,image.name)
                    restart_worker()
                elif self.path=="/api/remove":
                    cli("--remove",str(data["id"]))
                    restart_worker()
                elif self.path=="/api/camera":
                    save_camera(str(data.get("name","")),str(data.get("rtsp","")).strip())
                    restart_worker()
                elif self.path=="/api/feishu":
                    webhook=str(data.get("webhook","")).strip()
                    if webhook:
                        check_webhook(webhook)
                    elif not settings().get("webhook"):
                        raise ValueError("请输入 Webhook")
                    values={}
                    if webhook:
                        values["webhook"]=webhook
                    if data.get("clear_secret"):
                        values["secret"]=""
                    elif data.get("secret"):
                        values["secret"]=str(data["secret"])
                    save(values)
                    restart_worker()
                elif self.path=="/api/test":
                    test_webhook()
                elif self.path=="/api/start":
                    if not settings().get("rtsp_url"):
                        raise ValueError("请先配置 RTSP 地址")
                    WANT_RUNNING=True
                    save({"enabled":"1"})
                    start_worker()
                elif self.path=="/api/stop":
                    WANT_RUNNING=False
                    save({"enabled":"0"})
                    stop_worker()
                else:
                    return self.reply(404,{"error":"Not found"})
            return self.reply(200,{"ok":True})
        except (ValueError,KeyError,TypeError) as exc:
            return self.reply(400,{"error":str(exc)[:500]})
        except Exception as exc:
            print("request failed: "+type(exc).__name__,flush=True)
            return self.reply(500,{"error":"操作失败，请检查服务日志"})

def main():
    global WANT_RUNNING
    import sys
    if len(sys.argv)>1:
        os.execv(BINARY,[BINARY,*sys.argv[1:]])
    if not PASSWORD:
        raise SystemExit("Set ADMIN_PASSWORD before starting")
    DATA.mkdir(parents=True,exist_ok=True)
    migrate_legacy_camera()
    WANT_RUNNING=settings().get("enabled")=="1"
    if WANT_RUNNING:
        try:
            start_worker()
        except Exception as exc:
            print("initial worker start failed: "+type(exc).__name__,flush=True)
    threading.Thread(target=supervisor,daemon=True).start()
    server=ThreadingHTTPServer(("0.0.0.0",8080),Handler)
    def shutdown(*_):
        STOP.set()
        threading.Thread(target=server.shutdown,daemon=True).start()
    signal.signal(signal.SIGTERM,shutdown)
    signal.signal(signal.SIGINT,shutdown)
    try:
        server.serve_forever()
    finally:
        with LOCK:
            WANT_RUNNING=False
            stop_worker()
        server.server_close()

if __name__=="__main__":
    main()
