import importlib.util
import sqlite3
import tempfile
import unittest
from pathlib import Path

SPEC=importlib.util.spec_from_file_location("face_web_server",Path(__file__).with_name("server.py"))
server=importlib.util.module_from_spec(SPEC); SPEC.loader.exec_module(server)

class SingleCameraTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); root=Path(self.tmp.name)
        server.DATA=root; server.DB=root/"settings.db"; server.GALLERY=root/"gallery.db"
        server.WORKER=None; server.WANT_RUNNING=False
        with server.connect(): pass
    def tearDown(self): self.tmp.cleanup()
    def test_save_and_update_camera(self):
        server.save_camera("Main entrance","rtsp://127.0.0.1:554/stream")
        config=server.settings()
        self.assertEqual(config["camera_name"],"Main entrance")
        self.assertEqual(config["rtsp_url"],"rtsp://127.0.0.1:554/stream")
        server.save_camera("Updated","rtsps://127.0.0.1:322/stream")
        config=server.settings()
        self.assertEqual(config["camera_name"],"Updated")
        self.assertEqual(config["rtsp_url"],"rtsps://127.0.0.1:322/stream")
    def test_reject_invalid_camera_config(self):
        with self.assertRaises(ValueError): server.save_camera("","rtsp://127.0.0.1/stream")
        with self.assertRaises(ValueError): server.save_camera("Camera","http://127.0.0.1/stream")
        with self.assertRaises(ValueError): server.save_camera("Camera","rtsp://[invalid/stream")
    def test_migrate_first_legacy_camera(self):
        with sqlite3.connect(server.DB) as db:
            db.execute("CREATE TABLE cameras(id TEXT PRIMARY KEY,name TEXT NOT NULL,rtsp TEXT NOT NULL,enabled INTEGER NOT NULL,created_at INTEGER NOT NULL)")
            db.executemany("INSERT INTO cameras VALUES(?,?,?,?,?)",[
                ("cam_2","Second","rtsp://127.0.0.1/2",1,2),
                ("cam_1","First","rtsp://127.0.0.1/1",1,1)])
        server.migrate_legacy_camera()
        config=server.settings()
        self.assertEqual(config["camera_name"],"First")
        self.assertEqual(config["rtsp_url"],"rtsp://127.0.0.1/1")
    def test_webhook_allowlist(self):
        server.check_webhook("https://open.feishu.cn/open-apis/bot/v2/hook/abc_123")
        with self.assertRaises(ValueError): server.check_webhook("https://example.com/open-apis/bot/v2/hook/abc")
        with self.assertRaises(ValueError): server.check_webhook("http://open.feishu.cn/open-apis/bot/v2/hook/abc")

if __name__=="__main__": unittest.main()
