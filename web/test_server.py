import importlib.util, tempfile, unittest
from pathlib import Path
SPEC=importlib.util.spec_from_file_location("face_web_server",Path(__file__).with_name("server.py"))
server=importlib.util.module_from_spec(SPEC); SPEC.loader.exec_module(server)

class CameraTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); root=Path(self.tmp.name)
        server.DATA=root; server.DB=root/"settings.db"; server.GALLERY=root/"gallery.db"; server.PROCESSES={}
        with server.connect(): pass
    def tearDown(self): self.tmp.cleanup()
    def test_nine_camera_limit_and_update(self):
        for i in range(9): server.upsert_camera("cam_"+str(i),"Camera "+str(i),"rtsp://127.0.0.1/"+str(i))
        self.assertEqual(len(server.camera_rows()),9)
        with self.assertRaises(ValueError): server.upsert_camera("cam_10","Camera 10","rtsp://127.0.0.1/10")
        server.upsert_camera("cam_0","Updated","rtsp://127.0.0.1/new")
        self.assertEqual(len(server.camera_rows()),9); self.assertEqual(server.camera_rows()[0][1],"Updated")
    def test_enable_delete(self):
        server.upsert_camera("cam_a","A","rtsp://127.0.0.1/a")
        server.set_camera_enabled("cam_a",False); self.assertFalse(server.camera_rows()[0][3])
        server.delete_camera("cam_a"); self.assertEqual(server.camera_rows(),[])
    def test_reject_invalid_camera(self):
        with self.assertRaises(ValueError): server.upsert_camera("bad id","A","rtsp://127.0.0.1/a")
        with self.assertRaises(ValueError): server.upsert_camera("cam_a","A","http://127.0.0.1/a")

if __name__=="__main__": unittest.main()
