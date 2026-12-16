#!/usr/bin/env python3
"""Mock-engine tests for install.sh install/uninstall behaviour."""
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import threading
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = pathlib.Path(__file__).resolve().parent.parent
INSTALL = ROOT / "install.sh"


class State:
    def __init__(self):
        self.lock = threading.Lock()
        self.autoload_enabled = True
        self.autoload_list = ["local/kstuff", "!1000"]
        self.payloads = {}
        self.uploads = []
        self.delete_calls = 0


STATE = State()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, fmt, *args):
        pass

    def _reply(self, code, obj):
        data = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/api/ps5/pldmgr":
            with STATE.lock:
                payloads = [
                    {"filename": name, "folder": "volbridge", "path": name}
                    for name in STATE.payloads
                ]
                body = {
                    "ok": True,
                    "present": True,
                    "autoload": {
                        "enabled": STATE.autoload_enabled,
                        "list": list(STATE.autoload_list),
                    },
                    "payloads": payloads,
                }
            self._reply(200, body)
            return
        self._reply(404, {"ok": False, "error": "not found"})

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        length = int(self.headers.get("Content-Length", "0") or "0")
        raw = self.rfile.read(length) if length else b""
        query = urllib.parse.parse_qs(parsed.query)
        if parsed.path == "/api/ps5/pldmgr/upload":
            filename = (query.get("filename") or ["volbridge.elf"])[0]
            with STATE.lock:
                STATE.uploads.append({"filename": filename, "bytes": len(raw)})
                STATE.payloads["volbridge.elf"] = raw
            self._reply(200, {"ok": True, "bytes": len(raw), "folder": "volbridge"})
            return
        if parsed.path == "/api/ps5/pldmgr/autoload":
            body = json.loads(raw.decode("utf-8"))
            with STATE.lock:
                STATE.autoload_enabled = bool(body.get("enabled"))
                STATE.autoload_list = list(body.get("list") or [])
            self._reply(200, {"ok": True})
            return
        if parsed.path == "/api/ps5/pldmgr/delete":
            body = json.loads(raw.decode("utf-8"))
            filename = body.get("filename", "")
            with STATE.lock:
                STATE.delete_calls += 1
                STATE.payloads.pop(filename, None)
            self._reply(200, {"ok": True})
            return
        self._reply(404, {"ok": False, "error": "not found"})


def run_install(args, env_extra=None):
    env = os.environ.copy()
    # Verify the installer bypasses proxy env vars for local engine calls.
    for key in ("HTTP_PROXY", "HTTPS_PROXY", "http_proxy", "https_proxy",
                "ALL_PROXY", "all_proxy"):
        env[key] = "http://127.0.0.1:1"
    if env_extra:
        env.update(env_extra)
    return subprocess.run(
        [str(INSTALL), "--host", "192.0.2.10", "--engine", BASE_URL] + args,
        cwd=str(ROOT), env=env, capture_output=True, text=True)


def main() -> int:
    global BASE_URL
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    BASE_URL = f"http://127.0.0.1:{server.server_address[1]}"
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()

    try:
        with tempfile.TemporaryDirectory() as tmp:
            elf = pathlib.Path(tmp) / "volbridge.elf"
            payload = b"\x7fELF fake payload for installer tests\n"
            elf.write_bytes(payload)

            r = run_install(["--file", str(elf)])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert "added local/volbridge to the autoload list" in r.stdout
            assert STATE.autoload_enabled is True
            assert STATE.autoload_list == ["local/kstuff", "!1000", "local/volbridge"]
            assert STATE.payloads.get("volbridge.elf") == payload
            assert len(STATE.uploads) == 1
            assert STATE.uploads[0]["bytes"] == len(payload)

            r = run_install(["--file", str(elf)])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert "autoload already contains local/volbridge" in r.stdout
            assert STATE.autoload_list.count("local/volbridge") == 1
            assert len(STATE.uploads) == 2

            r = run_install(["--uninstall"])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert "removed local/volbridge from the autoload list" in r.stdout
            assert "deleted stored payload volbridge.elf" in r.stdout
            assert STATE.autoload_list == ["local/kstuff", "!1000"]
            assert STATE.autoload_enabled is True
            assert "volbridge.elf" not in STATE.payloads
            assert STATE.delete_calls == 1

            r = run_install(["--uninstall"])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert "was not in the autoload list" in r.stdout
            assert STATE.autoload_list == ["local/kstuff", "!1000"]

            # Re-enable test with autoload disabled: installer must preserve it.
            with STATE.lock:
                STATE.autoload_enabled = False
            r = run_install(["--file", str(elf)])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert "autoload is currently disabled" in r.stdout
            assert STATE.autoload_enabled is False
            assert STATE.autoload_list == ["local/kstuff", "!1000", "local/volbridge"]

            r = run_install(["--file", str(pathlib.Path(tmp) / "missing.elf")])
            assert r.returncode != 0
            assert "file not found" in r.stderr
    finally:
        server.shutdown()
        server.server_close()

    r = subprocess.run([str(INSTALL)], cwd=str(ROOT), capture_output=True, text=True)
    assert r.returncode != 0
    assert "missing --host" in r.stderr

    print("installer tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
