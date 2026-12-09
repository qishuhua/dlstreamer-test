"""Local admin plane. Native C++ handles all video inference."""
import base64
import hashlib
import hmac
import json
import os
import re
import secrets
import signal
import sqlite3
import subprocess
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit
from urllib.request import Request, urlopen

os.umask(0o077)
DATA = Path("/data")
DB = DATA / "settings.db"
BINARY = "/opt/app/face-alert"
GALLERY = DATA / "gallery.db"
PASSWORD = os.environ.get("ADMIN_PASSWORD", "")
USER = os.environ.get("ADMIN_USER", "admin")
LOCK = threading.RLock()
PROCESS = None
WANT_RUNNING = False
STOP = threading.Event()
MAX_PHOTO = 8 * 1024 * 1024

def connect():
    db = sqlite3.connect(DB, timeout=5)
    db.execute("CREATE TABLE IF NOT EXISTS config(k TEXT PRIMARY KEY,v TEXT NOT NULL)")
    return db

def settings():
    with connect() as db:
        return dict(db.execute("SELECT k,v FROM config"))

def save(values):
    with connect() as db:
        db.executemany("INSERT INTO config VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v", values.items())

def stop_worker():
    global PROCESS
    if PROCESS is not None:
        if PROCESS.poll() is None:
            PROCESS.terminate()
            try:
                PROCESS.wait(timeout=12)
            except subprocess.TimeoutExpired:
                PROCESS.kill()
                PROCESS.wait()
        PROCESS = None

def start_worker():
    global PROCESS
    s = settings()
    if not s.get("rtsp") or not s.get("webhook"):
        return
    env = dict(os.environ, SOURCE_TYPE="rtsp", RTSP_URL=s["rtsp"], CAMERA_NAME=s.get("camera_name", "Camera"),
               FEISHU_WEBHOOK_URL=s["webhook"], FEISHU_WEBHOOK_SECRET=s.get("secret", ""), GALLERY_DB=str(GALLERY))
    PROCESS = subprocess.Popen([BINARY], env=env, stdin=subprocess.DEVNULL)

def restart_worker():
    stop_worker()
    if WANT_RUNNING:
        start_worker()

def supervisor():
    while not STOP.wait(5):
        with LOCK:
            if WANT_RUNNING and (PROCESS is None or PROCESS.poll() is not None):
                try:
                    start_worker()
                except OSError:
                    print("worker start failed", flush=True)

def people():
    if not GALLERY.exists():
        return []
    with sqlite3.connect(GALLERY, timeout=5) as db:
        try:
            return [{"id": a, "name": b, "photos": c} for a,b,c in db.execute(
                "SELECT p.id,p.name,count(e.id) FROM persons p JOIN embeddings e ON p.id=e.person_id GROUP BY p.id,p.name ORDER BY p.id")]
        except sqlite3.OperationalError:
            return []

def cli(*args):
    env = dict(os.environ, GALLERY_DB=str(GALLERY))
    try:
        r = subprocess.run([BINARY, *args], env=env, stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
    except subprocess.TimeoutExpired:
        raise ValueError("注册推理超时")
    if r.returncode:
        raise ValueError("操作失败：请确认图片仅包含一张清晰人脸，且模型可正常加载")

def check_webhook(url):
    p = urlsplit(url)
    if p.scheme != "https" or p.hostname not in ("open.feishu.cn", "open.larksuite.com") or p.username or p.password or p.port not in (None,443) or not re.fullmatch(r"/open-apis/bot/v2/hook/[A-Za-z0-9_-]+",p.path) or p.query or p.fragment:
        raise ValueError("仅允许飞书/Lark 官方机器人 Webhook")

def test_webhook():
    s = settings()
    url = s.get("webhook","")
    check_webhook(url)
    payload = {"msg_type":"text","content":{"text":"人脸告警服务：机器人连接测试"}}
    if s.get("secret"):
        ts = str(int(time.time()))
        payload.update(timestamp=ts, sign=base64.b64encode(hmac.new((ts+"\n"+s["secret"]).encode(),b"",hashlib.sha256).digest()).decode())
    try:
        with urlopen(Request(url, data=json.dumps(payload).encode(), headers={"Content-Type":"application/json"}),timeout=8) as r:
            reply = json.loads(r.read(65536))
        if str(reply.get("code",reply.get("StatusCode"))) != "0":
            raise ValueError("飞书返回错误，请检查配置")
    except Exception:
        raise ValueError("飞书测试失败，请检查网络及机器人配置")

class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass
    def authorized(self):
        expected = "Basic "+base64.b64encode((USER+":"+PASSWORD).encode()).decode()
        return secrets.compare_digest(self.headers.get("Authorization",""),expected)
    def reply(self, code, data, content_type="application/json; charset=utf-8"):
        b = data if isinstance(data,bytes) else json.dumps(data,ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type",content_type)
        self.send_header("Content-Length",str(len(b)))
        self.send_header("Cache-Control","no-store")
        self.send_header("X-Content-Type-Options","nosniff")
        self.send_header("X-Frame-Options","DENY")
        self.send_header("Content-Security-Policy","default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' blob:; frame-ancestors 'none'")
        if code==401:
            self.send_header("WWW-Authenticate",'Basic realm="Face Alert"')
        self.end_headers()
        self.wfile.write(b)
    def do_GET(self):
        if not self.authorized():
            return self.reply(401,{"error":"Authentication required"})
        if self.path in ("/","/app.js","/style.css"):
            name={"/":"index.html","/app.js":"app.js","/style.css":"style.css"}[self.path]
            mime={"/":"text/html; charset=utf-8","/app.js":"application/javascript; charset=utf-8","/style.css":"text/css; charset=utf-8"}[self.path]
            return self.reply(200,(Path(__file__).parent/name).read_bytes(),mime)
        if self.path=="/api/state":
            with LOCK:
                s=settings()
                return self.reply(200,{"people":people(),"camera_name":s.get("camera_name",""),"rtsp_configured":bool(s.get("rtsp")),"webhook_configured":bool(s.get("webhook")),"secret_configured":bool(s.get("secret")),"running":PROCESS is not None and PROCESS.poll() is None,"enabled":WANT_RUNNING})
        return self.reply(404,{"error":"Not found"})
    def do_POST(self):
        global WANT_RUNNING
        if not self.authorized():
            return self.reply(401,{"error":"Authentication required"})
        if self.headers.get("X-Requested-With")!="FaceAlert" or self.headers.get("Content-Type","").split(";")[0]!="application/json":
            return self.reply(403,{"error":"Invalid request"})
        try:
            n=int(self.headers.get("Content-Length","0"))
            if n<1 or n>12*1024*1024:
                return self.reply(413,{"error":"Request too large"})
            d=json.loads(self.rfile.read(n))
            if not isinstance(d,dict):
                raise ValueError("Invalid payload")
            with LOCK:
                if self.path=="/api/enroll":
                    pid=str(d.get("id","")).strip()
                    name=str(d.get("name","")).strip()
                    if not re.fullmatch(r"[A-Za-z0-9_-]{1,64}",pid) or not name or len(name)>100 or any(ord(x)<32 for x in name):
                        raise ValueError("人员编号须为字母、数字、下划线或短横线，姓名不能为空")
                    if d.get("consent") is not True:
                        raise ValueError("请确认已获得人脸数据使用授权")
                    photo=base64.b64decode(d["photo"],validate=True)
                    if len(photo)>MAX_PHOTO or not (photo.startswith(b"\xff\xd8\xff") or photo.startswith(b"\x89PNG\r\n\x1a\n")):
                        raise ValueError("仅支持不超过 8MB 的 JPEG/PNG")
                    with tempfile.NamedTemporaryFile(dir=DATA,suffix=".jpg" if photo.startswith(b"\xff\xd8") else ".png") as f:
                        f.write(photo);f.flush();cli("--enroll",pid,name,f.name)
                    restart_worker()
                elif self.path=="/api/remove":
                    cli("--remove",str(d["id"]));restart_worker()
                elif self.path=="/api/camera":
                    url=str(d.get("rtsp","")).strip()
                    name=str(d.get("name","")).strip()
                    if url:
                        p=urlsplit(url)
                        if p.scheme not in ("rtsp","rtsps") or not p.hostname or len(url)>4096:
                            raise ValueError("RTSP 地址不合法")
                    elif not settings().get("rtsp"):
                        raise ValueError("请输入 RTSP 地址")
                    if not name or len(name)>100: raise ValueError("请输入摄像机名称")
                    values={"camera_name":name}
                    if url: values["rtsp"]=url
                    save(values);restart_worker()
                elif self.path=="/api/feishu":
                    url=str(d.get("webhook","")).strip()
                    if url: check_webhook(url)
                    elif not settings().get("webhook"): raise ValueError("请输入 Webhook")
                    values={}
                    if url: values["webhook"]=url
                    if d.get("clear_secret"): values["secret"]=""
                    elif d.get("secret"): values["secret"]=str(d["secret"])
                    save(values);restart_worker()
                elif self.path=="/api/test":
                    test_webhook()
                elif self.path=="/api/start":
                    s=settings()
                    if not s.get("rtsp") or not s.get("webhook"):
                        raise ValueError("请先配置摄像机和飞书机器人")
                    WANT_RUNNING=True;save({"enabled":"1"});restart_worker()
                elif self.path=="/api/stop":
                    WANT_RUNNING=False;save({"enabled":"0"});stop_worker()
                else:
                    return self.reply(404,{"error":"Not found"})
            return self.reply(200,{"ok":True})
        except (ValueError, KeyError, TypeError) as e:
            return self.reply(400,{"error":str(e)[:200]})
        except Exception:
            return self.reply(500,{"error":"操作失败，请检查服务日志"})

def main():
    global WANT_RUNNING
    import sys
    if len(sys.argv)>1:
        os.execv(BINARY,[BINARY,*sys.argv[1:]])
    if len(PASSWORD)<12:
        raise SystemExit("Set ADMIN_PASSWORD to at least 12 characters")
    DATA.mkdir(exist_ok=True)
    WANT_RUNNING=settings().get("enabled")=="1"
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
        with LOCK: stop_worker()
        server.server_close()

if __name__=="__main__":
    main()
