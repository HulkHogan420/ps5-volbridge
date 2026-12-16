#!/usr/bin/env bash
# One-command installer for PS5 Volume Bridge.
#
# Downloads the latest release (or uses --file), uploads volbridge.elf into
# Payload Manager through a running ps5upload engine, and adds local/volbridge
# to Payload Manager's boot autoload list.
#
# Requirements on this computer: curl, python3, and a reachable ps5upload
# engine (default http://127.0.0.1:19113).
set -euo pipefail

REPO="HulkHogan420/ps5-volbridge"
HOST="${PS5_HOST:-}"
ENGINE="${PS5UPLOAD_URL:-http://127.0.0.1:19113}"
VERSION="${PS5VOL_VERSION:-latest}"
FILE=""

usage() {
  cat <<'EOF'
Usage: ./install.sh --host <PS5_IP> [options]

Options:
  --host <ip>        PS5 LAN address (or set PS5_HOST)
  --engine <url>     ps5upload engine URL (or set PS5UPLOAD_URL)
                     default: http://127.0.0.1:19113
  --version <tag>    Release tag to download, e.g. v1.3.0 (default: latest)
  --file <path>      Install a local volbridge.elf instead of downloading
  -h, --help         Show this help

After installing, reboot the PS5, wait about two minutes, then open the PS5
Volume Bridge tile in the Media tab (or http://<PS5_IP>:8085/) and use
Discover WiiM on the settings page.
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
    -h|--help) usage; exit 0 ;;
    *) echo "[install] unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
done

[[ -n "$HOST" ]] || { usage >&2; die "missing --host <PS5_IP> (or PS5_HOST)"; }
command -v curl >/dev/null 2>&1 || die "curl is required"
command -v python3 >/dev/null 2>&1 || die "python3 is required"
ENGINE="${ENGINE%/}"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

if [[ -z "$FILE" ]]; then
  if [[ "$VERSION" == "latest" ]]; then
    BASE_URL="https://github.com/${REPO}/releases/latest/download"
  else
    BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
  fi
  echo "[install] downloading volbridge.elf (${VERSION})..."
  curl -fsSL --max-time 120 -o "${TMP_DIR}/volbridge.elf" "${BASE_URL}/volbridge.elf" \
    || die "could not download ${BASE_URL}/volbridge.elf"
  if curl -fsSL --max-time 30 -o "${TMP_DIR}/SHA256SUMS" "${BASE_URL}/SHA256SUMS"; then
    if command -v sha256sum >/dev/null 2>&1; then
      (cd "${TMP_DIR}" && grep ' volbridge\.elf$' SHA256SUMS | sha256sum -c -) \
        || die "checksum verification failed"
    elif command -v shasum >/dev/null 2>&1; then
      expected="$(grep ' volbridge\.elf$' "${TMP_DIR}/SHA256SUMS" | awk '{print $1}')"
      actual="$(shasum -a 256 "${TMP_DIR}/volbridge.elf" | awk '{print $1}')"
      [[ "$expected" == "$actual" ]] || die "checksum verification failed"
    else
      echo "[install] warning: no sha256sum/shasum found; skipping checksum check" >&2
    fi
  else
    echo "[install] warning: SHA256SUMS not available for ${VERSION}; skipping checksum check" >&2
  fi
  FILE="${TMP_DIR}/volbridge.elf"
else
  [[ -f "$FILE" ]] || die "file not found: $FILE"
fi

echo "[install] uploading to Payload Manager on ${HOST} via ${ENGINE}..."

python3 - "$ENGINE" "$HOST" "$FILE" <<'PY'
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request

engine, host, path = sys.argv[1].rstrip("/"), sys.argv[2], sys.argv[3]
payload = open(path, "rb").read()

def request(method, route, data=None, headers=None):
    req = urllib.request.Request(engine + route, data=data, method=method,
                                 headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            body = resp.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as e:
        body = e.read().decode("utf-8", "replace")
        raise SystemExit("[install] error: engine answered HTTP %d for %s: %s"
                         % (e.code, route, body[:400]))
    except urllib.error.URLError as e:
        raise SystemExit("[install] error: cannot reach ps5upload engine at %s (%s)"
                         % (engine, e.reason))
    try:
        return json.loads(body) if body else {}
    except json.JSONDecodeError:
        raise SystemExit("[install] error: unexpected answer from engine for %s: %s"
                         % (route, body[:400]))

# 1. Upload the payload to Payload Manager under local/volbridge/volbridge.elf.
query = urllib.parse.urlencode({"host": host, "filename": "volbridge.elf",
                                "confirmed": "true"})
up = request("POST", "/api/ps5/pldmgr/upload?" + query, payload,
             {"Content-Type": "application/octet-stream"})
if not up.get("ok"):
    raise SystemExit("[install] error: Payload Manager did not accept the upload: %s"
                     % json.dumps(up)[:400])
print("[install] uploaded volbridge.elf (%s bytes) to folder %s"
      % (up.get("bytes", len(payload)), up.get("folder", "volbridge")))

# 2. Read Payload Manager's autoload list and append local/volbridge if needed.
q = urllib.parse.urlencode({"host": host})
info = request("GET", "/api/ps5/pldmgr?" + q)
if not info.get("present"):
    raise SystemExit("[install] error: Payload Manager is not answering on the PS5 "
                     "(port 8084). Start it and try again.")
auto = info.get("autoload") or {}
entries = list(auto.get("list") or [])
enabled = bool(auto.get("enabled"))
if "local/volbridge" in entries:
    print("[install] autoload already contains local/volbridge")
else:
    entries.append("local/volbridge")
    answer = request("POST", "/api/ps5/pldmgr/autoload",
                     json.dumps({"host": host, "enabled": enabled,
                                 "list": entries}).encode("utf-8"),
                     {"Content-Type": "application/json"})
    if not answer.get("ok"):
        raise SystemExit("[install] error: could not update autoload: %s"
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

cat <<EOF

Installed. Next steps:
  1. Reboot the PS5.
  2. Wait about two minutes for the ready notification.
  3. Open the PS5 Volume Bridge tile in the Media tab, or http://${HOST}:8085/.
  4. Enter the WiiM IP (try "Discover WiiM on LAN") and click Save & apply.
EOF
