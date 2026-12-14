"""Exercise the same HTTP endpoints used by the UI, with the synthetic camera."""
import json
import sys
import time
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

BASE = sys.argv[1].rstrip("/") if len(sys.argv) > 1 else "http://127.0.0.1:18081"

def request(path, body=None, headers=None):
    return urlopen(Request(BASE + path, data=None if body is None else json.dumps(body).encode(),
                           headers=headers or {}, method="GET" if body is None else "PUT"), timeout=3)

def read(path):
    with request(path) as response:
        return json.load(response)

deadline = time.monotonic() + 35
while True:
    try:
        assert read("/health")["ok"]
        break
    except HTTPError:
        raise  # An HTTP response is not a transient transport failure.
    except (URLError, TimeoutError, ConnectionError):
        # Docker can publish the port before the service starts accepting connections.
        if time.monotonic() >= deadline:
            raise
        time.sleep(.4)
assert b"/app.js" in request("/").read()
try:
    request("/api/state", headers={"Host": "not-local.example"})
except HTTPError as e:
    assert e.code == 403
else:
    raise AssertionError("non-local Host header accepted")
cfg = read("/api/config")
assert cfg["demo"] and len(cfg["seats"]) == 2 and "rtsp_url" not in cfg
cfg["phone_ms"] = 1000
try:
    request("/api/config", cfg, {"Content-Type": "application/json"})
except HTTPError as e:
    assert e.code == 403
else:
    raise AssertionError("cross-origin guard missing")
with request("/api/config", cfg, {"Content-Type": "application/json", "X-Requested-With": "Workstation"}) as response:
    assert json.load(response)["phone_ms"] == 1000

deadline = time.monotonic() + 30
saw_offline = False
while time.monotonic() < deadline:
    state = read("/api/state")
    if state["camera_state"] == "offline":
        assert all(s["presence"] == "unknown" and not s["away_ms"] for s in state["seats"])
        saw_offline = True
    events = read("/api/events")
    if saw_offline and {e["type"] for e in events if e["status"] == "closed"} >= {"away", "suspected_phone_use"}:
        print("Workstation demo: protected config, away/return, phone candidate and offline confirmed.")
        break
    time.sleep(.25)
else:
    raise AssertionError("missing demo events or offline state")
