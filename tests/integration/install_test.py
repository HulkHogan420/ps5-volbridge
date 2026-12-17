#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Mock-engine tests for install.sh install/uninstall behaviour."""
import hashlib
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import threading
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
INSTALL = ROOT / "install.sh"


class State:
    def __init__(self):
        self.lock = threading.Lock()
        self.autoload_enabled = True
        self.autoload_list = ["local/kstuff", "!1000"]
        self.payloads = {}
        self.uploads = []
        self.delete_calls = 0
        self.deleted_paths = []
        self.fs_delete_fail = set()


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

    def _reply_bytes(self, code, data, content_type="application/octet-stream"):
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path.endswith("/volbridge.elf"):
            self._reply_bytes(200, RELEASE_PAYLOAD)
            return
        if parsed.path.endswith("/SHA256SUMS"):
            if parsed.path.startswith("/release-nosum/"):
                self._reply(404, {"error": "not found"})
                return
            digest = hashlib.sha256(
                b"wrong payload" if parsed.path.startswith("/release-bad/")
                else RELEASE_PAYLOAD).hexdigest()
            self._reply_bytes(200,
                              f"{digest}  volbridge.elf\n".encode("utf-8"),
                              "text/plain")
            return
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
        if parsed.path == "/api/ps5/fs/delete":
            body = json.loads(raw.decode("utf-8"))
            target = body.get("path", "")
            with STATE.lock:
                if target in STATE.fs_delete_fail:
                    self._reply(502, {"ok": False, "error": "console delete failed"})
                    return
                STATE.deleted_paths.append(target)
            self._reply(200, {"ok": True})
            return
        self._reply(404, {"ok": False, "error": "not found"})


PROXY_KEYS = ("HTTP_PROXY", "HTTPS_PROXY", "http_proxy", "https_proxy",
              "ALL_PROXY", "all_proxy")
RELEASE_PAYLOAD = b"\x7fELF release payload for installer tests\n"


def reset_state():
    with STATE.lock:
        STATE.autoload_enabled = True
        STATE.autoload_list = ["local/kstuff", "!1000"]
        STATE.payloads = {}
        STATE.uploads = []
        STATE.delete_calls = 0
        STATE.deleted_paths = []
        STATE.fs_delete_fail = set()


def run_install(args, env_extra=None, proxy_bypass_check=True):
    env = os.environ.copy()
    for key in PROXY_KEYS:
        if proxy_bypass_check:
            # Verify the installer bypasses proxy env vars for local engine calls.
            env[key] = "http://127.0.0.1:1"
        else:
            env.pop(key, None)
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
            assert STATE.deleted_paths == []

            r = run_install(["--uninstall"])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert "was not in the autoload list" in r.stdout
            assert STATE.autoload_list == ["local/kstuff", "!1000"]
            assert STATE.deleted_paths == []

            # --uninstall --purge asks ps5upload to remove console data and
            # staged tile folders.
            r = run_install(["--uninstall", "--purge"])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            expected_paths = [
                "/data/ps5vol",
                "/user/app/VOLB00001",
                "/user/appmeta/VOLB00001",
            ]
            assert STATE.deleted_paths == expected_paths
            for path in expected_paths:
                assert "[uninstall] purged %s" % path in r.stdout

            # A failed purge is reported and exits non-zero; it can be retried.
            with STATE.lock:
                STATE.deleted_paths = []
                STATE.fs_delete_fail = {"/user/app/VOLB00001"}
            r = run_install(["--uninstall", "--purge"])
            assert r.returncode != 0
            assert "could not purge /user/app/VOLB00001" in r.stdout
            assert "purge incomplete" in r.stdout
            assert STATE.deleted_paths == ["/data/ps5vol", "/user/appmeta/VOLB00001"]
            with STATE.lock:
                STATE.fs_delete_fail = set()
                STATE.deleted_paths = []
            r = run_install(["--uninstall", "--purge"])
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert STATE.deleted_paths == expected_paths

            r = run_install(["--purge"])
            assert r.returncode != 0
            assert "--purge requires --uninstall" in r.stderr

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

            # Release download paths (requires curl in the test environment).
            reset_state()
            r = run_install(
                ["--version", "v9.9.9"],
                env_extra={"PS5VOL_RELEASE_BASE_URL": BASE_URL + "/release"},
                proxy_bypass_check=False)
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert STATE.payloads.get("volbridge.elf") == RELEASE_PAYLOAD
            assert "volbridge.elf: OK" in r.stdout

            reset_state()
            r = run_install(
                ["--version", "v9.9.9"],
                env_extra={"PS5VOL_RELEASE_BASE_URL": BASE_URL + "/release-nosum"},
                proxy_bypass_check=False)
            assert r.returncode != 0
            assert "SHA256SUMS" in r.stderr
            assert STATE.uploads == []

            reset_state()
            r = run_install(
                ["--version", "v9.9.9", "--allow-unverified"],
                env_extra={"PS5VOL_RELEASE_BASE_URL": BASE_URL + "/release-nosum"},
                proxy_bypass_check=False)
            assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
            assert "skipping checksum verification" in r.stderr
            assert STATE.payloads.get("volbridge.elf") == RELEASE_PAYLOAD

            reset_state()
            r = run_install(
                ["--version", "v9.9.9"],
                env_extra={"PS5VOL_RELEASE_BASE_URL": BASE_URL + "/release-bad"},
                proxy_bypass_check=False)
            assert r.returncode != 0
            assert "checksum verification failed" in r.stderr
            assert STATE.uploads == []
    finally:
        server.shutdown()
        server.server_close()

    env_without_host = {
        k: v for k, v in os.environ.items() if k != "PS5_HOST"
    }
    r = subprocess.run([str(INSTALL)], cwd=str(ROOT), capture_output=True,
                       text=True, env=env_without_host)
    assert r.returncode != 0
    assert "missing --host" in r.stderr

    print("installer tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
