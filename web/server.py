"""Authenticated web control plane; C++ workers own RTSP decode and inference."""
import base64, hashlib, hmac, json, os, re, secrets, signal, sqlite3, subprocess, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit
from urllib.request import Request, urlopen

os.umask(0o077)
DATA=Path("/data"); DB=DATA/"settings.db"; GALLERY=DATA/"gallery.db"; BINARY="/opt/app/face-alert"
PASSWORD=os.environ.get("ADMIN_PASSWORD",""); USER=os.environ.get("ADMIN_USER","admin")
MAX_CAMERAS=9; MAX_PHOTO=8*1024*1024
LOCK=threading.RLock(); PROCESSES={}; WANT_RUNNING=False; STOP=threading.Event()

def connect():
    db=sqlite3.connect(DB,timeout=8)
    db.execute("PRAGMA busy_timeout=8000")
    db.execute("CREATE TABLE IF NOT EXISTS config(k TEXT PRIMARY KEY,v TEXT NOT NULL)")
    db.execute("""CREATE TABLE IF NOT EXISTS cameras(
      id TEXT PRIMARY KEY,name TEXT NOT NULL,rtsp TEXT NOT NULL,
      enabled INTEGER NOT NULL DEFAULT 1,created_at INTEGER NOT NULL)""")
    return db

def settings():
    with connect() as db: return dict(db.execute("SELECT k,v FROM config"))

def save(values):
    with connect() as db:
        db.executemany("INSERT INTO config(k,v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v",values.items())

def validate_rtsp(url):
    p=urlsplit(url)
    if p.scheme not in ("rtsp","rtsps") or not p.hostname or len(url)>4096 or p.fragment or any(ord(c)<32 for c in url):
        raise ValueError("RTSP 地址不合法")
    return url

def camera_rows():
    with connect() as db:
        return db.execute("SELECT id,name,rtsp,enabled FROM cameras ORDER BY created_at,id").fetchall()

def upsert_camera(camera_id,name,rtsp):
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,32}",camera_id):
        raise ValueError("摄像机编号仅允许字母、数字、下划线和短横线，最多 32 位")
    if not name or len(name)>100 or any(ord(c)<32 for c in name):
        raise ValueError("摄像机名称不能为空且最多 100 个字符")
    validate_rtsp(rtsp)
    with connect() as db:
        exists=db.execute("SELECT 1 FROM cameras WHERE id=?",(camera_id,)).fetchone()
        count=db.execute("SELECT count(*) FROM cameras").fetchone()[0]
        if not exists and count>=MAX_CAMERAS: raise ValueError("最多接入 9 路摄像机")
        db.execute("""INSERT INTO cameras(id,name,rtsp,enabled,created_at) VALUES(?,?,?,1,?)
          ON CONFLICT(id) DO UPDATE SET name=excluded.name,rtsp=excluded.rtsp""",
          (camera_id,name,rtsp,int(time.time())))

def delete_camera(camera_id):
    with connect() as db: db.execute("DELETE FROM cameras WHERE id=?",(camera_id,))

def set_camera_enabled(camera_id,enabled):
    with connect() as db:
        cur=db.execute("UPDATE cameras SET enabled=? WHERE id=?",(1 if enabled else 0,camera_id))
        if cur.rowcount!=1: raise ValueError("摄像机不存在")

def people():
    if not GALLERY.exists(): return []
    with sqlite3.connect(GALLERY,timeout=8) as db:
        try:
            return [{"id":a,"name":b,"photos":c} for a,b,c in db.execute(
              "SELECT p.id,p.name,count(e.id) FROM persons p LEFT JOIN embeddings e ON p.id=e.person_id GROUP BY p.id,p.name ORDER BY p.id")]
        except sqlite3.OperationalError: return []

def stop_worker(camera_id):
    proc=PROCESSES.pop(camera_id,None)
    if proc is not None and proc.poll() is None:
        proc.terminate()
        try: proc.wait(timeout=12)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait()

def stop_all():
    for camera_id in list(PROCESSES): stop_worker(camera_id)

def start_worker(camera):
    camera_id,name,rtsp,enabled=camera
    old=PROCESSES.get(camera_id)
    if old is not None and old.poll() is None: return
    PROCESSES.pop(camera_id,None)
    s=settings()
    if not enabled or not s.get("webhook"): return
    child_env=dict(os.environ)
    child_env.update({"SOURCE_TYPE":"rtsp","RTSP_URL":rtsp,"CAMERA_ID":camera_id,"CAMERA_NAME":name,
      "FEISHU_WEBHOOK_URL":s["webhook"],"FEISHU_WEBHOOK_SECRET":s.get("secret",""),"GALLERY_DB":str(GALLERY)})
    PROCESSES[camera_id]=subprocess.Popen([BINARY],env=child_env,stdin=subprocess.DEVNULL,
      stdout=None,stderr=None,close_fds=True)

def sync_workers():
    rows=camera_rows()
    enabled={row[0] for row in rows if row[3]}
    for camera_id in list(PROCESSES):
        if camera_id not in enabled: stop_worker(camera_id)
    if not WANT_RUNNING: return
    for camera in rows:
        if camera[3]: start_worker(camera)

def restart_all():
    stop_all()
    sync_workers()

def supervisor():
    while not STOP.wait(3):
        with LOCK:
            if WANT_RUNNING:
                try: sync_workers()
                except Exception as exc: print("worker supervisor error: "+type(exc).__name__,flush=True)

def cli(*args):
    child_env=dict(os.environ,GALLERY_DB=str(GALLERY))
    try:
        result=subprocess.run([BINARY,*args],env=child_env,stdin=subprocess.DEVNULL,
          stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
    except subprocess.TimeoutExpired: raise ValueError("人脸注册推理超时")
    if result.returncode:
        detail=result.stdout.decode("utf-8","replace")[-500:]
        raise ValueError("操作失败："+detail)

def check_webhook(url):
    p=urlsplit(url)
    if p.scheme!="https" or p.hostname not in ("open.feishu.cn","open.larksuite.com") or p.username or p.password or p.port not in (None,443) or not re.fullmatch(r"/open-apis/bot/v2/hook/[A-Za-z0-9_-]+",p.path) or p.query or p.fragment:
        raise ValueError("仅允许飞书/Lark 官方机器人 Webhook")

def test_webhook():
    s=settings(); url=s.get("webhook",""); check_webhook(url)
    payload={"msg_type":"text","content":{"text":"人脸告警服务：机器人连接测试"}}
    if s.get("secret"):
        ts=str(int(time.time()))
        payload.update(timestamp=ts,sign=base64.b64encode(hmac.new((ts+"\n"+s["secret"]).encode(),b"",hashlib.sha256).digest()).decode())
    try:
        with urlopen(Request(url,data=json.dumps(payload).encode(),headers={"Content-Type":"application/json"}),timeout=8) as response:
            reply=json.loads(response.read(65536))
        if str(reply.get("code",reply.get("StatusCode")))!="0": raise ValueError("飞书返回错误，请检查机器人配置")
    except Exception as exc:
        if isinstance(exc,ValueError): raise
        raise ValueError("飞书测试失败，请检查网络及机器人配置")

class Handler(BaseHTTPRequestHandler):
    def log_message(self,fmt,*args): pass
    def authorized(self):
        expected="Basic "+base64.b64encode((USER+":"+PASSWORD).encode()).decode()
        return secrets.compare_digest(self.headers.get("Authorization",""),expected)
    def reply(self,code,data,content_type="application/json; charset=utf-8"):
        body=data if isinstance(data,bytes) else json.dumps(data,ensure_ascii=False).encode()
        self.send_response(code); self.send_header("Content-Type",content_type)
        self.send_header("Content-Length",str(len(body))); self.send_header("Cache-Control","no-store")
        self.send_header("X-Content-Type-Options","nosniff"); self.send_header("X-Frame-Options","DENY")
        self.send_header("Content-Security-Policy","default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' blob:; frame-ancestors 'none'")
        if code==401: self.send_header("WWW-Authenticate",'Basic realm="Face Alert"')
        self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        if not self.authorized(): return self.reply(401,{"error":"Authentication required"})
        if self.path in ("/","/app.js","/style.css"):
            name={"/":"index.html","/app.js":"app.js","/style.css":"style.css"}[self.path]
            mime={"/":"text/html; charset=utf-8","/app.js":"application/javascript; charset=utf-8","/style.css":"text/css; charset=utf-8"}[self.path]
            return self.reply(200,(Path(__file__).parent/name).read_bytes(),mime)
        if self.path=="/api/state":
            with LOCK:
                s=settings(); cameras=[]
                for camera_id,name,_rtsp,enabled in camera_rows():
                    proc=PROCESSES.get(camera_id)
                    cameras.append({"id":camera_id,"name":name,"enabled":bool(enabled),"running":bool(proc and proc.poll() is None)})
                return self.reply(200,{"people":people(),"cameras":cameras,"camera_limit":MAX_CAMERAS,
                  "webhook_configured":bool(s.get("webhook")),"secret_configured":bool(s.get("secret")),
                  "running":any(c["running"] for c in cameras),"running_count":sum(c["running"] for c in cameras),"enabled":WANT_RUNNING})
        return self.reply(404,{"error":"Not found"})
    def do_POST(self):
        global WANT_RUNNING
        if not self.authorized(): return self.reply(401,{"error":"Authentication required"})
        if self.headers.get("X-Requested-With")!="FaceAlert" or self.headers.get("Content-Type","").split(";")[0]!="application/json":
            return self.reply(403,{"error":"Invalid request"})
        try:
            length=int(self.headers.get("Content-Length","0"))
            if length<1 or length>12*1024*1024: return self.reply(413,{"error":"Request too large"})
            data=json.loads(self.rfile.read(length))
            if not isinstance(data,dict): raise ValueError("Invalid payload")
            with LOCK:
                if self.path=="/api/enroll":
                    person_id=str(data.get("id","")).strip(); name=str(data.get("name","")).strip()
                    if not re.fullmatch(r"[A-Za-z0-9_-]{1,64}",person_id) or not name or len(name)>100 or any(ord(c)<32 for c in name):
                        raise ValueError("人员编号格式不正确或姓名无效")
                    if data.get("consent") is not True: raise ValueError("请确认已获得人脸数据处理授权")
                    photo=base64.b64decode(data["photo"],validate=True)
                    if len(photo)>MAX_PHOTO or not (photo.startswith(b"\xff\xd8\xff") or photo.startswith(b"\x89PNG\r\n\x1a\n")):
                        raise ValueError("仅支持不超过 8MB 的 JPEG/PNG")
                    suffix=".jpg" if photo.startswith(b"\xff\xd8") else ".png"
                    with tempfile.NamedTemporaryFile(dir=DATA,suffix=suffix) as image:
                        image.write(photo); image.flush(); cli("--enroll",person_id,name,image.name)
                    restart_all()
                elif self.path=="/api/remove":
                    cli("--remove",str(data["id"])); restart_all()
                elif self.path=="/api/camera":
                    camera_id=str(data.get("id","")).strip()
                    upsert_camera(camera_id,str(data.get("name","")).strip(),str(data.get("rtsp","")).strip())
                    stop_worker(camera_id)
                    if WANT_RUNNING: sync_workers()
                elif self.path=="/api/camera/toggle":
                    camera_id=str(data.get("id","")).strip(); enabled=data.get("enabled") is True
                    set_camera_enabled(camera_id,enabled)
                    if not enabled: stop_worker(camera_id)
                    elif WANT_RUNNING: sync_workers()
                elif self.path=="/api/camera/delete":
                    camera_id=str(data.get("id","")).strip(); stop_worker(camera_id); delete_camera(camera_id)
                elif self.path=="/api/feishu":
                    webhook=str(data.get("webhook","")).strip()
                    if webhook: check_webhook(webhook)
                    elif not settings().get("webhook"): raise ValueError("请输入 Webhook")
                    values={}
                    if webhook: values["webhook"]=webhook
                    if data.get("clear_secret"): values["secret"]=""
                    elif data.get("secret"): values["secret"]=str(data["secret"])
                    save(values); restart_all()
                elif self.path=="/api/test": test_webhook()
                elif self.path=="/api/start":
                    if not settings().get("webhook"): raise ValueError("请先配置飞书机器人")
                    if not any(row[3] for row in camera_rows()): raise ValueError("请至少启用一路摄像机")
                    WANT_RUNNING=True; save({"enabled":"1"}); sync_workers()
                elif self.path=="/api/stop":
                    WANT_RUNNING=False; save({"enabled":"0"}); stop_all()
                else: return self.reply(404,{"error":"Not found"})
            return self.reply(200,{"ok":True})
        except (ValueError,KeyError,TypeError) as exc: return self.reply(400,{"error":str(exc)[:500]})
        except Exception as exc:
            print("request failed: "+type(exc).__name__,flush=True)
            return self.reply(500,{"error":"操作失败，请检查服务日志"})

def main():
    global WANT_RUNNING
    import sys
    if len(sys.argv)>1: os.execv(BINARY,[BINARY,*sys.argv[1:]])
    if len(PASSWORD)<12: raise SystemExit("Set ADMIN_PASSWORD to at least 12 characters")
    DATA.mkdir(parents=True,exist_ok=True)
    with connect() as db: WANT_RUNNING=dict(db.execute("SELECT k,v FROM config")).get("enabled")=="1"
    threading.Thread(target=supervisor,daemon=True).start()
    server=ThreadingHTTPServer(("0.0.0.0",8080),Handler)
    def shutdown(*_):
        STOP.set(); threading.Thread(target=server.shutdown,daemon=True).start()
    signal.signal(signal.SIGTERM,shutdown); signal.signal(signal.SIGINT,shutdown)
    try: server.serve_forever()
    finally:
        with LOCK: stop_all()
        server.server_close()

if __name__=="__main__": main()
