# Changelog

## v1.6.1

- Unified config.ini parsing/reading in shared host-testable
  `config_util.hpp` for the settings server, network worker and ShellUI
  watcher; all now accept the same 16 KiB limit instead of the worker/watcher
  truncating at 2 KiB when comments/unknown keys grow the file.
- Config reads now distinguish missing/error/oversized files; saves refuse to
  overwrite an unreadable or oversized config instead of dropping unknown keys
  or the PIN, and the settings status reads one config snapshot per request.
- Fixed Test connection reporting success from a stale response after changing
  only `wiim_scheme` (compares applied scheme as well as IP/sync).
- Hardened HTTP parsing: duplicate `Host`, `Content-Length`, `Origin`,
  `Referer`, `Sec-Fetch-Site` and PIN headers are rejected; embedded NULs in
  IPs/steps are rejected; volume step parsing is strict digits only.
- Saved config writes now fsync the directory after rename; `/data/ps5vol` is
  created/chmodded to `0755` (the config file itself stays `0600`), avoiding
  access() failures for payload processes with a different real uid.
- Clarified `sceHttpCreateTemplate` auto-proxy argument usage and updated
  networking/home-tile comments.
- CI tags now verify a matching `CHANGELOG.md` entry; added tests for >2 KiB
  configs, read-status handling, duplicate headers, NUL input and oversized
  config safeguards.

## v1.6.0

- Fixed concurrent settings saves racing on a fixed temp path and losing
  read-modify-write changes; config saves are serialized, use a unique temp
  file, and `fsync` before rename.
- Settings config saving now preserves comments, blank lines and unknown keys
  instead of rewriting the whole file.
- Added a 5-second total HTTP request deadline (HTTP 408) so slow/incomplete
  clients cannot hold the four settings-server slots indefinitely.
- Tightened IPv4 validation: reject `0.0.0.0/8`, link-local `169.254.0.0/16`
  and reserved `240.0.0.0/4` in both WiiM config and discovery.
- Installer release downloads now fail closed when `SHA256SUMS` or a SHA-256
  tool is missing or mismatched; added explicit `--allow-unverified`.
- Moved ShellUI watcher config polling to a background thread and synchronized
  hook/pad state with mutexes and a generation counter (no filesystem I/O on
  the GamePad hook thread).
- Added async-signal-safe crash logging, process-name verification for the host
  duplicate-instance marker, per-message network log throttling, timeout-setup
  logging, and shared raw button mask with the controller table.
- Added plain-HTTP WiiM support via `wiim_scheme=https|http` (config + settings
  page protocol selector; the HTTPS WiiM Amp Pro path remains the tested one).
- Diagnostics now show watcher PID/injection failures, tile error text, last
  controller event and last WiiM worker error/age, with status also exposed by
  `/api/config`.
- Discovery: numeric/hex XML entity decoding, tags with attributes/namespaces,
  strict HTTP status parsing, and extracted host-testable parsing helpers.
- Removed the legacy Media-tab tile opt-out/toggle code; the tile is strictly
  automatic/restored at payload start.
- Tests/CI: added config/discovery helper tests, a host-compiled
  `settings_server` HTTP integration suite (routing, Host/PIN/CSRF, slowloris
  deadline, throttle, concurrent saves), browserless settings-page JS behavior
  tests, release checksum mock tests, clang-format config/check, SPDX headers,
  updated pinned Actions and Node.js setup.

## v1.5.0

- Fixed the WiiM HTTP worker never reopening its connection after an HTTP/TLS
  error, WiiM outage, or `wiim_ip` change (the `g_conn == -1` truthiness bug);
  reconnect and IP-change recovery now work without restarting the payload.
- Added 2 s `libSceHttp` resolve/connect/send/receive timeouts and cleaned up
  partial network initialization so a dead WiiM cannot wedge the worker.
- Bounded UPnP discovery total time, restricted description fetches to LAN IPv4
  addresses, added a 4 s result cache/serialization, and sent the correct Host
  header for non-80 ports.
- Added watcher online/offline and Media-tile status to Diagnostics, a 10 s
  press-to-bind timeout, and a clear message when the watcher is offline.
- Added quick **Vol − / Vol + / Mute** test buttons backed by `POST /api/volume`.
- Added PIN protection state display, restored the previous PIN on non-401
  unlock errors, and rejected D-pad up/down modifiers with the D-pad axis.
- Hardened the settings server: Host allow-list (IPv4/localhost), per-source-IP
  wrong-PIN throttling (5 failures -> 15 s HTTP 429), strict
  `Content-Length`/HTTP-version parsing, `Sec-Fetch-Site` rejection, and
  `X-Frame-Options`/`Referrer-Policy`/`Content-Security-Policy` headers.
- Saved `config.ini` with mode `0600` because it can contain the settings PIN.
- Installer: `--file` no longer requires `curl`; Python engine errors are
  reported cleanly on timeouts/OS errors.
- Tests/CI: extracted host-testable `settings_util.hpp` and added tests for
  settings validation/security helpers, tile planning and JSON escaping;
  added Node syntax check for the embedded page JS, mock-engine installer
  tests, `./test.sh`, shellcheck in CI, pinned GitHub Actions and Dependabot.
- Docs: added this changelog, updated README/COMPATIBILITY for v1.5.0, and
  clarified that the Media-tab tile is automatic with no settings-page toggle.

## v1.4.0

- Optional settings PIN (`X-PS5Vol-Pin`) and same-origin `Origin`/`Referer`
  POST validation.
- `install.sh --uninstall` and local-engine proxy bypass.
- Shared controller button table across watcher, settings server and generated
  page JavaScript.
- CI version/tag check and tag-driven GitHub Release publishing.

## v1.3.0

- Settings-page diagnostics and logs.
- SSDP/UPnP discovery for WiiM/Linkplay devices.
- CI Docker build, checksums and release artifacts.
- One-command `install.sh` installer using the ps5upload engine/Payload
  Manager.
