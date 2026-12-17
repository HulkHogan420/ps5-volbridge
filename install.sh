#!/usr/bin/env bash
# One-command installer / uninstaller for PS5 Volume Bridge.
#
# Install: downloads the latest release (or uses --file), uploads volbridge.elf
# into Payload Manager through a running ps5upload engine, and adds
# local/volbridge to Payload Manager's boot autoload list.
#
# Uninstall: removes local/volbridge from autoload and deletes the stored
# payload from Payload Manager. --purge also asks ps5upload to remove the
# console data folders. See the README for cleaning up the Media tile.
#
# Requirements on this computer: python3, a reachable ps5upload engine
# (default http://127.0.0.1:19113), and curl (plus sha256sum/shasum) when
# downloading a release.
set -euo pipefail

REPO="HulkHogan420/ps5-volbridge"
HOST="${PS5_HOST:-}"
ENGINE="${PS5UPLOAD_URL:-http://127.0.0.1:19113}"
VERSION="${PS5VOL_VERSION:-latest}"
FILE=""
MODE="install"
PURGE=0
ALLOW_UNVERIFIED=0

usage() {
  cat <<'EOF'
Usage: ./install.sh --host <PS5_IP> [options]
       ./install.sh --host <PS5_IP> --uninstall [--purge]

Options:
  --host <ip>        PS5 LAN address (or set PS5_HOST)
  --engine <url>     ps5upload engine URL (or set PS5UPLOAD_URL)
                     default: http://127.0.0.1:19113
  --version <tag>    Release tag to download, e.g. v2.2.1 (default: latest)
  --file <path>      Install a local volbridge.elf instead of downloading
  --allow-unverified Download without SHA-256 verification (not recommended)
  --uninstall        Remove local/volbridge from autoload and Payload Manager
  --purge            With --uninstall: also remove console data and tile files
  -h, --help         Show this help

After installing, reboot the PS5, wait about two minutes, then open the PS5
Volume Bridge tile in the Media tab (or http://<PS5_IP>:8085/) and use
Discover devices on LAN on the settings page.
EOF
}

die() {
  echo "[install] error: $*" >&2
  exit 1
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --host) [[ $# -ge 2 ]] || die "--host needs a value"; HOST="$2"; shift 2 ;;
    --engine) [[ $# -ge 2 ]] || die "--engine needs a value"; ENGINE="$2"; shift 2 ;;
    --version) [[ $# -ge 2 ]] || die "--version needs a value"; VERSION="$2"; shift 2 ;;
    --file) [[ $# -ge 2 ]] || die "--file needs a value"; FILE="$2"; shift 2 ;;
    --allow-unverified) ALLOW_UNVERIFIED=1; shift ;;
    --uninstall) MODE="uninstall"; shift ;;
    --purge) PURGE=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "[install] unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
done

[[ -n "$HOST" ]] || { usage >&2; die "missing --host <PS5_IP> (or PS5_HOST)"; }
[[ "$MODE" == "uninstall" || "$PURGE" == "0" ]] || die "--purge requires --uninstall"
command -v python3 >/dev/null 2>&1 || die "python3 is required"
ENGINE="${ENGINE%/}"

TMP_DIR=""
cleanup() {
  if [[ -n "$TMP_DIR" ]]; then
    rm -rf "$TMP_DIR"
  fi
}
trap cleanup EXIT

if [[ "$MODE" == "install" ]]; then
  if [[ -z "$FILE" ]]; then
    command -v curl >/dev/null 2>&1 || die "curl is required to download the release"
    TMP_DIR="$(mktemp -d)"
    if [[ -n "${PS5VOL_RELEASE_BASE_URL:-}" ]]; then
      BASE_URL="${PS5VOL_RELEASE_BASE_URL%/}"
    elif [[ "$VERSION" == "latest" ]]; then
      BASE_URL="https://github.com/${REPO}/releases/latest/download"
    else
      BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
    fi
    case "$BASE_URL" in
      http://*|https://*) ;;
      *) die "release base URL must start with http:// or https://" ;;
    esac
    echo "[install] downloading volbridge.elf (${VERSION})..."
    curl -fsSL --max-time 120 -o "${TMP_DIR}/volbridge.elf" -- "${BASE_URL}/volbridge.elf" \
      || die "could not download ${BASE_URL}/volbridge.elf"
    if [[ "$ALLOW_UNVERIFIED" == "1" ]]; then
      echo "[install] warning: skipping checksum verification (--allow-unverified)" >&2
    else
      curl -fsSL --max-time 30 -o "${TMP_DIR}/SHA256SUMS" -- "${BASE_URL}/SHA256SUMS" \
        || die "could not download ${BASE_URL}/SHA256SUMS (pass --allow-unverified to override)"
      if command -v sha256sum >/dev/null 2>&1; then
        (cd "${TMP_DIR}" && grep ' volbridge\.elf$' SHA256SUMS | sha256sum -c -) \
          || die "checksum verification failed"
      elif command -v shasum >/dev/null 2>&1; then
        if ! expected="$(grep ' volbridge\.elf$' "${TMP_DIR}/SHA256SUMS" | awk '{print $1}')"; then
          die "checksum verification failed (no volbridge.elf entry)"
        fi
        actual="$(shasum -a 256 "${TMP_DIR}/volbridge.elf" | awk '{print $1}')"
        [[ -n "$expected" && "$expected" == "$actual" ]] || die "checksum verification failed"
        echo "volbridge.elf: OK"
      else
        die "no sha256sum/shasum found; install a SHA-256 tool or pass --allow-unverified"
      fi
    fi
    FILE="${TMP_DIR}/volbridge.elf"
  else
    [[ -f "$FILE" ]] || die "file not found: $FILE"
  fi
  echo "[install] uploading to Payload Manager on ${HOST} via ${ENGINE}..."
else
  echo "[uninstall] removing PS5 Volume Bridge from Payload Manager on ${HOST} via ${ENGINE}..."
fi

python3 - "$MODE" "$ENGINE" "$HOST" "$FILE" "$PURGE" <<'PY'
import http.client
import json
import sys
import urllib.error
import urllib.parse
import urllib.request

mode, engine, host, path = sys.argv[1], sys.argv[2].rstrip("/"), sys.argv[3], sys.argv[4]
purge = len(sys.argv) > 5 and sys.argv[5] == "1"

# Local engine calls must never go through HTTP(S)_PROXY from the environment.
opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

def request(method, route, data=None, headers=None):
    req = urllib.request.Request(engine + route, data=data, method=method,
                                 headers=headers or {})
    try:
        with opener.open(req, timeout=60) as resp:
            body = resp.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as e:
        body = e.read().decode("utf-8", "replace")
        raise SystemExit("[ps5vol] error: engine answered HTTP %d for %s: %s"
                         % (e.code, route, body[:400]))
    except (urllib.error.URLError, TimeoutError, OSError,
            http.client.HTTPException) as e:
        reason = getattr(e, "reason", e)
        raise SystemExit("[ps5vol] error: cannot reach ps5upload engine at %s (%s)"
                         % (engine, reason))
    try:
        answer = json.loads(body) if body else {}
    except json.JSONDecodeError:
        raise SystemExit("[ps5vol] error: unexpected answer from engine for %s: %s"
                         % (route, body[:400]))
    if not isinstance(answer, dict):
        raise SystemExit("[ps5vol] error: unexpected answer from engine for %s: %s"
                         % (route, body[:400]))
    return answer

def pldmgr_info():
    info = request("GET", "/api/ps5/pldmgr?" + urllib.parse.urlencode({"host": host}))
    if not info.get("present"):
        raise SystemExit("[ps5vol] error: Payload Manager is not answering on the PS5 "
                         "(port 8084). Start it and try again.")
    return info

def set_autoload(entries, enabled):
    return request("POST", "/api/ps5/pldmgr/autoload",
                   json.dumps({"host": host, "enabled": enabled,
                               "list": entries}).encode("utf-8"),
                   {"Content-Type": "application/json"})

if mode == "uninstall":
    info = pldmgr_info()
    auto = info.get("autoload") or {}
    entries = list(auto.get("list") or [])
    remaining = [e for e in entries if e != "local/volbridge"]
    if len(remaining) != len(entries):
        answer = set_autoload(remaining, bool(auto.get("enabled")))
        if not answer.get("ok"):
            raise SystemExit("[ps5vol] error: could not update autoload: %s"
                             % json.dumps(answer)[:400])
        print("[uninstall] removed local/volbridge from the autoload list")
    else:
        print("[uninstall] local/volbridge was not in the autoload list")
    try:
        answer = request("POST", "/api/ps5/pldmgr/delete",
                         json.dumps({"host": host, "filename": "volbridge.elf"}).encode("utf-8"),
                         {"Content-Type": "application/json"})
        if answer.get("ok"):
            print("[uninstall] deleted stored payload volbridge.elf from Payload Manager")
        else:
            print("[uninstall] note: Payload Manager did not confirm deleting the stored "
                  "payload: %s" % json.dumps(answer)[:200])
    except SystemExit as e:
        print("[uninstall] note: stored payload was not removed (%s)" % e)
    if purge:
        purge_paths = [
            "/data/ps5vol",
            "/user/app/VOLB00001",
            "/user/appmeta/VOLB00001",
        ]
        failed = []
        for purge_path in purge_paths:
            try:
                answer = request(
                    "POST", "/api/ps5/fs/delete",
                    json.dumps({"host": host, "path": purge_path}).encode("utf-8"),
                    {"Content-Type": "application/json"})
                if answer.get("ok"):
                    print("[uninstall] purged %s" % purge_path)
                else:
                    print("[uninstall] note: could not purge %s: %s"
                          % (purge_path, json.dumps(answer)[:200]))
                    failed.append(purge_path)
            except SystemExit as e:
                print("[uninstall] note: could not purge %s (%s)" % (purge_path, e))
                failed.append(purge_path)
        if failed:
            print("[uninstall] purge incomplete; reboot the PS5 and run "
                  "./install.sh --host %s --uninstall --purge again" % host)
            sys.exit(1)
    print("[uninstall] done")
    sys.exit(0)

try:
    with open(path, "rb") as payload_file:
        payload = payload_file.read()
except OSError as e:
    raise SystemExit("[ps5vol] error: could not read %s: %s" % (path, e))

# 1. Upload the payload to Payload Manager under local/volbridge/volbridge.elf.
query = urllib.parse.urlencode({"host": host, "filename": "volbridge.elf",
                                "confirmed": "true"})
up = request("POST", "/api/ps5/pldmgr/upload?" + query, payload,
             {"Content-Type": "application/octet-stream"})
if not up.get("ok"):
    raise SystemExit("[ps5vol] error: Payload Manager did not accept the upload: %s"
                     % json.dumps(up)[:400])
print("[install] uploaded volbridge.elf (%s bytes) to folder %s"
      % (up.get("bytes", len(payload)), up.get("folder", "volbridge")))

# 2. Read Payload Manager's autoload list and append local/volbridge if needed.
info = pldmgr_info()
auto = info.get("autoload") or {}
entries = list(auto.get("list") or [])
enabled = bool(auto.get("enabled"))
if "local/volbridge" in entries:
    print("[install] autoload already contains local/volbridge")
else:
    entries.append("local/volbridge")
    answer = set_autoload(entries, enabled)
    if not answer.get("ok"):
        raise SystemExit("[ps5vol] error: could not update autoload: %s"
                         % json.dumps(answer)[:400])
    print("[install] added local/volbridge to the autoload list")

if not enabled:
    print("[install] note: Payload Manager autoload is currently disabled; "
          "enable it on the PS5 for boot auto-start")
if "local/kstuff" not in entries:
    print("[install] note: local/kstuff was not in the autoload list; "
          "volbridge must load after a kstuff payload")

print("[install] done")
PY

if [[ "$MODE" == "uninstall" ]]; then
  if [[ "$PURGE" == "1" ]]; then
    cat <<EOF

Uninstall steps:
  1. Reboot the PS5 so the running payload, watcher hook and tile mount go away.
  2. Purge removed /data/ps5vol and the staged tile folders. If the PS5
     Volume Bridge tile still appears on the home screen, remove it there
     (Options > Delete).
EOF
  else
    cat <<EOF

Uninstall steps:
  1. Reboot the PS5 so the running payload, watcher hook and tile mount go away.
  2. The PS5 Volume Bridge tile may still be on the home screen; remove it there
     (Options > Delete), or remove the staged files under:
       /user/app/VOLB00001
       /user/appmeta/VOLB00001
  3. Optional cleanup on the console: delete /data/ps5vol
     (settings, logs and tile source files), or reinstall and run
     install.sh --uninstall --purge.
EOF
  fi
else
  cat <<EOF

Installed. Next steps:
  1. Reboot the PS5.
  2. Wait about two minutes for the ready notification.
  3. Open the PS5 Volume Bridge tile in the Media tab, or http://${HOST}:8085/.
  4. Enter the amplifier IP (try "Discover devices on LAN") and click Save & apply.
EOF
fi
