# Changelog

Release notes are written for users first: a short title, a one-sentence
summary, sections grouped by area, and a short Notes section. GitHub Releases
use the matching `## vX.Y.Z` section from this file as the release body and
title. See `RELEASE_NOTES_TEMPLATE.md` for the format.

## v2.3.0 — Native PS5 app, store listings, and hardening

Adds a native PS5 title (`PPSA91085`) that launches the bundled bridge helper
from the home screen and opens the settings page, packaged as a `.zip` for
ProsperoStore and RecompStore. The existing `volbridge.elf` payload/installer
path remains available, and this release also includes a broad correctness,
security and robustness pass across the host, watcher, settings server, web
page, output adapters and tooling. No config or API format changes.

### Highlights
- **Native PS5 app:** `PPSA91085` (`native/`) launches `volbridge.elf` through
  the local ELF loader on port 9021 when the bridge is not already running,
  waits for the settings server on port 8085, and opens the settings page in the
  PS5 browser. Opening it again while the bridge runs just opens the settings
  page. Installed by copying the `PPSA91085/` folder to `/data/homebrew/` (or
  through a store).
- **Store-ready release asset:** `PPSA91085.zip` contains the complete app
  folder (`eboot.bin`, `sce_module/`, `sce_sys/`, and the bundled
  `assets/payload/volbridge.elf`) and is attached alongside `volbridge.elf` and
  `SHA256SUMS`. The app carries its own clean-room runtime module and reports a
  raised `contentVersion` for store update checks.
- **ProsperoStore / RecompStore listings:** native title metadata, icon,
  screenshots and submission notes are in `native/` and listed below in the
  README.

### Fixed
- **Outputs and adapters:** credential, option and pairing changes now reload
  the active output; pairing handshakes run on the network worker thread so
  PS5 `sceHttp`/TLS calls stay on the owning thread. Relative-volume outputs
  now actually unmute before changing volume and surface status-sync errors.
  Restored Philips/UPnP fallback endpoint probing when no explicit port is
  configured, fixed profile `{port}` fallback to the scheme default, and kept
  local mute state for profiles without a status mute parser.
  - Cast: correlate `requestId`, validate muted values, and reconnect/close on
    transport or protobuf errors.
  - MusicCast: clamp feature ranges/steps and update state from the rounded
    device volume. HEOS: invalidate cached player ID on config changes and
    validate it. Denon: propagate send/ack errors. LG/Samsung: reconnect dead
    sockets and surface errors correctly; LG allows unmute at volume bounds and
    Samsung query parameters are URL-encoded. Home Assistant entity IDs are
    validated before URL/JSON use. Panasonic/Vizio/BluOS parse device values
    strictly; Vizio mute query failures propagate and pairing sessions are
    tracked per IP.
  - Transport/WebSocket: fixed 1s poll-slice timeout, expired read deadlines
    and TLS socket timeouts (blocking socket timeouts on PS5); fragmented
    WebSocket messages, interleaved pings, strict 101 upgrade headers,
    handshake deadline/chunked reads, preserved post-handshake bytes and
    reused `/dev/urandom` descriptor.
  - HTTP/profile validation rejects control characters in headers; base-path
    joins respect path boundaries; placeholder resolution is shared.
- **Host services and settings API:** fixed malformed request-line parsing
  (NUL/CRLF), made the listener nonblocking, serialized config/credential/
  profile/PIN updates, enforced same-origin checks on all `/api/` routes and
  rejected non-HTTP `Origin`/`Referer` schemes. Concurrent PIN attempts can no
  longer exceed the lockout budget. Regular-file checks reject non-regular
  config/credential/profile/log files; credential and profile writes retry
  temp names, fsync directories, and remove superseded profile files.
  Config writes are serialized internally, discovery framing rejects malformed
  duplicate/conflicting headers and truncated bodies, and the network worker
  no longer busy-spins if output creation fails or logs unknown event bytes.
- **Home tile and watcher:** tile mount validation uses `open()` instead of
  `access()`, tracker writes retry/fsync, read-only `/system_ex` mkdir
  recovery covers `/system_ex/app`, and the watcher no longer restores authid
  `0` after failed elevation or leaves sockets blocking when `fcntl` fails.
  Pending events age from their own timestamps; transient unreadable config
  keeps last-known controls.
- **Parsing and performance:** XML decoding is bounded, tag/attribute parsing
  is quote-aware and nested-tag aware, JSON rejects non-finite/overflow
  numbers but accepts valid underflow, `get_path("$")` resolves the root;
  PBKDF2-HMAC-SHA256 precomputes pad states (~2× faster PIN hashing/verify),
  JSON stringification no longer allocates per node, and the settings page
  avoids rebuilding the output list every 2s when unchanged.
- **Web UI:** normalized non-object JSON errors, guarded concurrent PIN
  unlocks, escaped status IP HTML, preserved richer profiles in raw mode,
  corrected default GET command handling, guarded stale editor/list/setup
  async responses, surfaced learn-poll errors, and fixed hidden Setup labels.
- **Tooling:** web asset embedding substitutes markers in one pass and rejects
  duplicate markers; release-note extraction is fence-aware with clean I/O
  errors; `install.sh` validates release URLs, uses `--` before curl URLs,
  handles malformed HTTP/JSON/engine responses and payload read errors, and
  prints checksum OK in the `shasum` path.

### Developer notes
- Added the `native/` PS5 title build (PS5 Payload SDK, clean-room runtime and
  FSELF packaging) and included `PPSA91085.zip` in the build and release
  workflow. The launcher was verified on console for installation/launch,
  existing-bridge detection, browser launch and clean exit.
- Added regression coverage for pending event aging, header parsing without
  final CRLF, XML/HTTP framing, JSON edge cases, legacy PIN rendering, PBKDF2
  iteration limits, output option reloads, Cast request IDs, Vizio relative
  unmute, profile mute/port/base-path behavior, WebSocket fragmentation and
  HTTP/WebSocket adapters.

### Notes
- Native app install requires a jailbroken PS5 with an ELF loader on port 9021
  (such as etaHEN/elfldr) and ShadowMountPlus for the home-screen folder; the
  app starts the helper on launch, so open it once after each reboot. Store
  installs also require the store's normal prerequisites.
- Exact update/install instructions and store links are in the README. The
  existing Media-tab shortcut (`VOLB00001`) and payload-only installation path
  remain unchanged.

## v2.2.1 — Setup panel fix and refreshed docs

Keeps the built-in **Setup** panel hidden until requested and refreshes the
README graphics for the 17-adapter v2.2.0 feature set.

### Fixed
- Keep the built-in output **Setup** panel hidden until its button is clicked;
  refreshing the page while unlocked could leave an empty Setup section visible.
- Clarify the discovery hint to mention built-in output rules and custom-profile
  discovery rules.

### Docs
- Regenerated the settings page, outputs manager, discovery GIF and 1280×640
  social preview with v2.2.0 demo data, and added an Output Setup/pairing
  screenshot to the README.

### Notes
- Host-only web UI/docs update: replace `volbridge.elf` and restart the payload;
  config files, API routes, UDP protocol, tile ID and installer behavior are
  unchanged.

## v2.2.0 — Wide-net adapters, pairing, and profile upgrades

Expands PS5 Volume Bridge from three built-in outputs to 17, adds pairing and
per-output credentials, and upgrades custom HTTP profiles for keypress,
decimal and ratio-based APIs. Existing configs and WiiM behavior are
unchanged.

### Highlights
- **New built-in outputs:** `bluos` (Bluesound/NAD), `denon` (Denon/Marantz
  AVR TCP), `heos` (HEOS CLI), `onkyo` (Onkyo/Pioneer/Integra eISCP),
  `roku_tv` (Roku TV ECP), `bravia` (Sony Bravia REST), `philips_js`
  (Philips JointSpace HTTP/HTTPS), `upnp` (generic UPnP/DLNA
  RenderingControl), `vizio` (Vizio SmartCast HTTPS), `panasonic` (Panasonic
  VIERA classic NRC/DMR SOAP), `lg_webos` (LG webOS SSAP WebSocket),
  `samsung` (Samsung Tizen WebSocket), `cast` (Google Cast/Android TV
  receiver volume) and `homeassistant` (Home Assistant REST media_player).
- **TV pairing & credentials:** new **Setup** UI and APIs for per-output
  credentials/PSKs. Automated pairing is implemented for LG webOS
  (`client_key`), Samsung Tizen (`token`) and Vizio SmartCast
  (`auth_token`); Bravia PSK, Philips username/password, HEOS pid and Home
  Assistant entity/token fields are supported too. Secrets are stored only in
  `/data/ps5vol/output-credentials.json` (mode `0600`) and never returned by
  the API.
- **Profile upgrades:** decimal status parsing with optional `"scale"`
  (e.g. Home Assistant 0–1 volumes), `{volume_ratio}` / `{target_ratio}`
  placeholders, and `"mode": "relative"` for keypress devices with repeated
  step commands and `mute_toggle`.
- **New profile examples:** Kodi JSON-RPC, VLC HTTP, Home Assistant
  media_player and Roku TV ECP.

### Settings page and API
- Built-in output rows now show **Setup** for credentials and TV pairing;
  device state displays “Volume unavailable” for relative-only/unknown-state
  devices.
- Added `POST/DELETE /api/outputs/{id}/auth` for credential fields and
  `POST /api/outputs/{id}/pair` for two-step/PIN pairing flows. Output
  descriptors now expose `credential_keys`, `supports_pairing` and `auth_set`
  (never secret values).
- Outputs API resolves any registered built-in ID in addition to bare custom
  profile IDs.

### Fixed
- Embedded web assets are split into bounded raw-string chunks and joined at
  runtime, avoiding C++ single-string-literal length failures after the page
  grew past 64 KiB.
- LG webOS auto-port selection now keeps `ws://:3000` fallback available when
  no port is configured.

### Developer notes
- Added shared HTTP/TCP/WebSocket/raw-TLS/Cast protocol helpers and host mock
  HTTP, TCP, WebSocket, Cast protobuf and credentials/pairing tests.
- Added `output_credentials` store tests and profile scale/relative/ratio HTTP
  tests; `test.sh` and CMake updated for all new adapters.

### Notes
- Existing `config.ini` files without `output=` continue to use `wiim`;
  comments/unknown keys, legacy PIN migration, UDP protocol, tile ID and
  installer behavior are preserved.
- WiiM/Linkplay, custom HTTPS profiles, output CRUD/probe and discovery match
  rules were verified on the console with a WiiM Amp Pro. The additional
  adapters and pairing/WebSocket/TLS/Cast paths are covered by host
  mock-server/protocol tests and have not yet been verified on real hardware;
  hardware reports are welcome. PS5 `wss://` and Cast TLS use the raw
  `SceSsl` transport.
- Host-only update: replace `volbridge.elf` and restart the payload; the
  watcher and tile ID are unchanged.

## v2.1.0 — Multi-output adapters and custom HTTP profiles

Turns the WiiM bridge into a multi-output controller: use built-in
WiiM/Linkplay, Yamaha MusicCast or Sonos adapters, or add declarative HTTP
profiles from the settings page without rebuilding the payload. Existing
config files and the default WiiM setup keep working unchanged.

### Highlights
- **Output backends:** `output=wiim` (default WiiM/Linkplay), `musiccast`
  (Yamaha MusicCast YXC HTTP/JSON) and `sonos` (local UPnP RenderingControl
  SOAP on port 1400). The built-in `wiim` ID and existing `wiim_scheme` /
  `wiim_ip` behavior are preserved.
- **Custom HTTP outputs:** JSON profiles in `/data/ps5vol/outputs/*.json`
  selected as `custom:<profile-id>` with bounded request templates (GET, POST
  or PUT), JSON-path or regex status parsers, multi-step commands, static
  headers, mute support and device volume scaling.
- **Outputs API:** `GET /api/outputs`, `GET /api/outputs/{id}`,
  `POST /api/outputs/test`, `POST /api/outputs/{id}` and
  `DELETE /api/outputs/{id}` validate, probe, save, reload and delete custom
  profiles with the same PIN/CSRF protections as the rest of `/api/*`.
- **Discovery matching:** `/api/discover` now returns extra UPnP metadata and
  a `matches` array for built-in outputs and custom profile `discovery`
  rules (case-insensitive substrings; AND across manufacturer/model/name
  categories, OR within each list). The result cache refreshes after profile
  changes.

### Settings page
- Added the **Output device** selector, an **Outputs** manager to create,
  validate/test, edit and delete custom HTTP profiles (simple form or
  advanced JSON), and discovery match fields in the profile editor.
- **Discover devices on LAN** shows matching outputs from WiiM/Linkplay,
  MusicCast, Sonos and custom profiles; clicking a result fills the IP and
  selects the matching output. Test connection now checks the selected
  output instead of assuming the WiiM scheme.
- Added `profiles/README.md` with custom profile schema/API documentation and
  example JSON profiles under `profiles/examples/`.

### Fixed
- PS5 custom HTTP transport now shares one process-wide `sceHttp`
  context/template with the WiiM client and serializes requests;
  `/api/outputs/test` probes run on the network worker thread. This fixes
  probe failures (`0x80431076`) seen on console while another output was
  active.
- `wiim_scheme` no longer overrides the scheme of custom profiles or other
  built-in outputs.

### Developer notes
- Added the output registry/backend abstraction, strict JSON DOM and profile
  parser, atomic `0600` profile store, POSIX/PS5 HTTP transports, host tests
  for profile parsing, custom-profile HTTP, MusicCast/Sonos mock servers,
  output API CRUD and settings-page JS flows; `test.sh` and CMake updated.
- Added shared PS5 `ps5_net` initialization and a worker-thread probe queue
  for custom output testing.

### Notes
- Existing `config.ini` files without `output=` continue to use `wiim`;
  comments/unknown keys and legacy PIN migration are preserved. The settings
  PIN and API behavior are unchanged.
- MusicCast and Sonos adapters are covered by host socket-level mock tests but
  have not yet been verified against real hardware; WiiM/Linkplay, custom
  HTTPS profiles, output CRUD/probe and discovery/profile matching were
  verified on the console with a WiiM Amp Pro.
- Host-only update: replace `volbridge.elf` and restart the payload; the
  watcher and tile ID are unchanged.

## v2.0.0 — Modular refactor and asset build

Completes the 2.0 roadmap: modular common/host/watcher/web layout, extracted
services, generated web assets, and host-testable watcher helpers while
keeping the existing payload behavior and config/API compatibility.

### Changed
- Reorganized first-party code into `common/`, `host/`, `watcher/`, `web/`,
  `assets/`, and `tests/unit` + `tests/integration/`; removed unused upstream
  FPS/overlay source files from the built tree.
- Extracted host services: `ConfigStore` (cached config, atomic writes, PIN
  migration/cache), `WiimClient` (WiiM HTTP/HTTPS worker), `DiscoveryService`,
  `HomeTileService`, and a `SettingsBackend` interface that decouples the
  settings HTTP server from host networking/tile/runtime services.
- Split watcher responsibilities with `watcher/controls.*` (config cache),
  `watcher/pending_send.hpp` (host-testable pending UDP queues), and shared
  `common/loopback_protocol.hpp` constants.
- Moved the settings page into real `web/index.html`, `web/app.css`, and
  `web/app.js` assets; `tools/embed_assets.py` generates the embedded C++
  header during builds and tests.
- Discovery response parsing now uses `std::string_view` slices to avoid
  repeated chunked-body copies.

### Developer notes
- Host tests now live under `tests/unit/` and `tests/integration/`, with added
  pending-send and web-asset checks; CI formats all first-party C++ sources
  dynamically.
- `ROADMAP_2.0.md` records the completed 2.0 architecture.

### Notes
- Existing `config.ini` files (including legacy plaintext PIN migration),
  settings API routes, UDP protocol, Media-tab title, installer options, and
  release asset names remain compatible with 1.x.
- Reboot (or reload SceShellUI) when convenient to load the reorganized
  embedded watcher on console.

## v1.6.11 — Final 1.x hardening and 2.0 baseline

Closes the remaining 1.x race/cleanup edges, adds a PIN verification cache,
and records the 2.0 refactor plan.

### Fixed
- Discovery rejects a stalled close-delimited response instead of returning a
  truncated body after timeout, and deduplicates responder IPs even when a
  non-WiiM device advertises several UPnP locations.
- Legacy plaintext `settings_pin` entries are removed even when a valid
  `settings_pin_hash` is already present; startup migration is now covered by
  an integration test.
- `/api/learn?start=1` snapshots the raw-capture baseline atomically with the
  arm/reset operation, preventing a fast press/release from racing the page's
  baseline.
- Host loopback events and raw-control traffic now use separate persistent UDP
  sockets with a short `EAGAIN` retry, avoiding cross-port ICMP/error poisoning
  and reducing transient quick-volume failures.
- Wake-pipe error handling now disables the writer and closes both ends instead
  of leaking a descriptor / writing to an unpolled pipe.
- Home-tile status performs filesystem checks outside the tile mutex.

### Performance
- Added a short-lived successful PIN verification cache keyed by the stored
  hash, avoiding repeated PBKDF2 work during `/api/learn` polling while still
  applying the failed-attempt throttle.

### Developer notes
- Added a socket-level discovery HTTP timeout/framing test and startup PIN
  migration tests (including the mixed plaintext+hash case).
- Added [`ROADMAP_2.0.md`](ROADMAP_2.0.md) describing the 2.0 module layout,
  refactor order, and compatibility constraints; v1.6.11 is the final 1.x
  baseline.

### Notes
- Reinstall for the host/worker fixes. Reboot (or reload SceShellUI) when
  convenient to load the embedded watcher pending-retry changes.
- The settings PIN is still sent over plain HTTP on the LAN; keep the
  settings page on a trusted network.

## v1.6.10 — Chunked parsing, PIN hashing, and capture cleanup

Makes UPnP discovery framing robust, stores settings PINs as salted hashes,
retries transient watcher sends, and adds tested purge cleanup.

### Fixed
- UPnP discovery now parses response headers once and uses a shared
  incremental chunked-body parser that handles empty bodies, trailers,
  truncated/malformed framing and a zero-chunk lookalike inside chunk data.
- Watcher event and raw UDP sends retry transient `EAGAIN` conditions on
  subsequent hook calls (latest raw snapshot, bounded short event queue)
  instead of immediately dropping the update.
- Raw capture control traffic now stops after a 4-second grace period without
  a matching session acknowledgement, while legacy/session-0 raw packets are
  still accepted; only a matching tagged session acknowledgement clears the
  pending state, with a one-time fallback log.
- Home-tile diagnostics and restore now require the staged title artifacts as
  well as the marker, so deleting the tile on the PS5 home screen is detected
  and the next payload start re-registers it.

### Security and cleanup
- Settings PINs saved from the page are now stored as salted
  PBKDF2-HMAC-SHA256 (`settings_pin_hash`), not plaintext. Legacy
  `settings_pin=...` entries still unlock the page and are migrated to a hash
  at startup or on the next save; comments and unknown keys are preserved.
- `install.sh --uninstall --purge` uses the ps5upload engine to delete
  `/data/ps5vol`, `/user/app/VOLB00001` and `/user/appmeta/VOLB00001` after
  removing the payload, and reports retry instructions if any path could not
  be removed.

### Developer notes
- Added PBKDF2 vectors, legacy PIN migration, hashed config save and installer
  purge/failure tests; expanded discovery chunk/response framing tests.

### Notes
- Reinstall for the host/worker/page changes. Reboot (or reload SceShellUI)
  when convenient to load the embedded watcher transient-send retry changes.
- The settings PIN is still sent over plain HTTP on the LAN; keep the
  settings page on a trusted network.

## v1.6.9 — Socket recovery and discovery parsing

Hardens watcher UDP send recovery, bounds capture-start retries, and handles
Content-Length/chunked UPnP description responses.

### Fixed
- Watcher event/raw UDP sockets now reset with the existing 2-second backoff
  and a log message when `sendto()` fails with a socket error, instead of
  keeping a broken descriptor until ShellUI reload.
- Capture-start retries are capped at four `'S'` attempts; after that the host
  keeps the capture window alive with `'A'` refresh packets until a raw packet
  acknowledges the session or legacy/fallback packets arrive.
- UPnP discovery responses now honor `Content-Length` and decode chunked
  transfer-coded bodies, avoiding truncated/framed descriptions from servers
  that do not close immediately.
- Home-tile marker presence is revalidated every five seconds instead of being
  cached forever, so external marker removal is reflected in Diagnostics.

### Developer notes
- Added chunked-body decoding tests (normal, extensions, empty, truncated,
  invalid size/terminator).

### Notes
- Reinstall for the host/worker fixes. Reboot (or reload SceShellUI) when
  convenient to load the embedded watcher socket recovery changes.

## v1.6.8 — Fallback backoff and final polish

Slows arm retries against missing/legacy control sockets, logs fallback raw
capture once per session, and tightens diagnostics and page error handling.

### Fixed
- Failed raw-capture control sends now retry at the 500 ms arm-refresh cadence
  instead of resetting the timer to zero (which caused 100 ms socket churn
  against legacy watchers or closed control ports).
- Raw capture logs once per capture session when a legacy untagged watcher or
  explicit session-0 fallback watcher is used, making silent protocol fallback
  visible in Diagnostics.
- Watcher control drain avoids spinning on spurious readable events and clears
  the active flag when entering continuous fallback streaming.
- Runtime status treats a failed process-name lookup for the cached PID as
  unknown and falls back to a full process scan instead of trusting the PID.
- Settings page save/volume/unlock error paths share the JSON error helpers.

### Developer notes
- Existing raw-capture helper tests and page behavior tests cover the shared
  acceptance and error-handling paths.

### Notes
- Reinstall for the host/page fixes. Reboot (or reload SceShellUI) when
  convenient to load the embedded watcher fallback polish.

## v1.6.7 — Raw session ordering and fallback fixes

Hardens the raw-capture session handshake and removes the steady-state full
process scan from runtime diagnostics.

### Fixed
- Watcher control-error fallback now resets its raw session tag to `0` (the
  host's explicit fallback/legacy path) and requests an immediate snapshot, so
  continuous fallback streaming is accepted after earlier sessioned captures.
- Host session allocation and the `'S'` start control packet are now serialized
  under the raw-state lock, preventing concurrent start requests from sending
  session IDs out of order. The host keeps resending the start packet until the
  watcher acknowledges the session with a raw snapshot (or a legacy/fallback
  packet arrives), covering dropped or failed start packets.
- Raw packet handling now passes an explicit legacy/tagged flag into the
  session filter, clarified in a shared testable helper
  (`common/raw_capture_util.hpp`).
- Config/Test/Logs fetch paths reuse the shared JSON error parser.

### Performance
- Runtime status refresh checks the cached SceShellUI PID with PID-specific
  liveness/process-name checks before falling back to a full process-list scan,
  avoiding a sysctl process snapshot every second while the ShellUI is stable.

### Developer notes
- Added `raw_capture_util_test.cpp` for session wrap, legacy/fallback/sessioned
  acceptance, and start-packet encoding/decoding; wired into `test.sh` and the
  CI formatting list.

### Notes
- Reinstall for the host/worker fixes. Reboot (or reload SceShellUI) when
  convenient to load the embedded watcher fallback/session behavior; older
  loaded watchers remain compatible with the v1.6.7 host.

## v1.6.6 — Capture session tags and diagnostics polish

Finishes the remaining capture-session and locked-page edge cases and reduces
unnecessary diagnostics DOM updates.

### Fixed
- Discovery and capture startup now parse JSON error responses and show the
  specific server message (for example `config.ini is too large`) instead of
  only `HTTP 500`.
- If `config.ini` becomes unreadable while the page is locked, diagnostics and
  the logs button stay reachable; after repair, a later 401 restores the locked
  status card reliably before unlocking.
- Raw-capture control socket drain now treats `EAGAIN`/`EWOULDBLOCK` as normal
  completion and falls back to continuous streaming on real `recv` errors
  instead of arming capture from a failed receive.
- Capture-start packets carry a session ID (`'S'` + 4 bytes) that the watcher
  echoes in raw snapshots, so the host rejects stale raw packets queued from a
  previous capture session. The host still accepts legacy 4-byte raw packets
  and the watcher still understands legacy single-byte control packets.

### Performance
- Activity diagnostics split event/error labels and their ages into separate
  spans, so only the small age spans update on each poll instead of replacing
  the full activity line.

### Developer notes
- Added page behavior tests for JSON error details in Discovery/capture
  startup, locked-page diagnostics visibility during config errors, locked
  status recovery, and split activity spans.

### Notes
- Reinstall for the host/settings-page fixes. Reboot (or reload SceShellUI)
  when convenient to load the embedded watcher session-ID tagging; legacy
  watchers remain compatible with the v1.6.6 host.

## v1.6.5 — Capture start sync and recovery polish

Closes the remaining status/capture edge cases and makes socket and config
failures recover without a payload restart.

### Fixed
- The status card now resets its cached connected-state key whenever the
  locked or error message replaces it, so unlocking or recovering from a
  config error restores “Connected” even when IP, volume and mute did not
  change.
- Capture start is now explicit (`/api/learn?start=1`): the host resets its
  raw snapshot and sends a start token that makes the watcher force a fresh
  button snapshot even if the previous capture window is still active. Rapid
  cancel/restart no longer replays an old chord; the idle reset remains as a
  fallback for older clients.
- Raw-capture control-socket errors now fall back to continuous raw streaming
  and log once instead of silently disabling press-to-bind. The watcher also
  closes its control socket on early startup failure.
- If the runtime-status thread fails to start, the main loop falls back to
  refreshing the cached watcher status itself instead of leaving the PID stale.
- The network worker now retries opening the raw-input UDP socket with backoff
  after a transient failure instead of leaving press-to-bind unavailable until
  restart. `do_get` also avoids a zero-length `sceHttpReadData` call when a
  response fills its buffer.
- GET `/api/logs` remains available when `config.ini` is unreadable/oversized
  so diagnostics can still be viewed while repairing the file. PIN checks use
  a constant-time comparison.
- Discovery ignores re-entrant clicks and keeps its button disabled through
  save/test busy periods.

### Performance
- `/api/learn` skips repeated `stat()` checks on the config cache within a
  short 500 ms recheck window; saves still invalidate immediately.
- The settings page caches the `#sync_age` element instead of looking it up on
  every poll.

### Developer notes
- Added tests for lock/unlock and error-recovery status restoration, explicit
  capture-start query handling, constant-time comparison, logs recovery with an
  oversized config, and synchronized fake DOM text/HTML updates.

### Notes
- Reinstall for the host, settings page and worker fixes. Reboot (or reload
  SceShellUI) when convenient to load the updated embedded watcher with start
  tokens and control-error fallback; older loaded watchers remain compatible
  with the v1.6.5 host.

## v1.6.4 — Smarter capture and cleaner background work

Removes remaining page-ordering races and idle background work while hardening
socket recovery and keeping press-to-bind capture active only while listening.

### Fixed
- Save & apply, unlock and **Test connection** no longer let an older config
  response overwrite the form. Configured IP/step/scheme values and the worker's
  applied values are reported separately, so the form no longer briefly reverts
  after a save and **Test connection** waits for the applied IP and scheme.
- Cancelling and restarting press-to-bind capture ignores stale in-flight
  `/api/learn` responses instead of mixing them into the new capture. Save and
  test disable config fields while in flight, and test polling now checks HTTP
  error responses.
- Host runtime diagnostics are refreshed by a background status thread, so
  watcher PID/online/failure information stays current even while the main loop
  is waiting on watcher startup or injection. The status snapshot is packed into
  one atomic value so fields cannot be mixed.
- Network worker sync/retry timestamps now measure from HTTP completion rather
  than request start, avoiding immediate back-to-back retries after slow calls.
  The worker also recovers from UDP/wake poll error events instead of spinning,
  and the settings listener treats transient client accept errors as retryable
  instead of recreating the listening socket.
- Discovery stops cleanly on persistent poll errors, and the SSDP responder list
  is capped. The watcher's loopback UDP sockets are nonblocking and retry
  initialization with backoff instead of staying dead after a first failure.
- Saving over an oversized config now reports `config.ini is too large` on POST
  as well as GET. The installer's `shasum` path reports a clear checksum error
  when `SHA256SUMS` has no `volbridge.elf` entry.

### Performance
- The settings server and ShellUI watcher cache the parsed config briefly using
  file stat identity plus a short TTL, and saves invalidate the cache. This
  avoids reopening/parsing `config.ini` on every 100 ms capture poll.
- Press-to-bind raw button snapshots are streamed only while the host arms a
  capture session. Ordinary gameplay button changes no longer wake the host
  worker; capture start still syncs the current button mask for compatibility.
- The hook uses a single lazy-timestamp gesture evaluator: idle frames and
  no-op holds skip clock reads, and active updates no longer evaluate the
  gesture plan twice. Tests exhaustively verify lazy and explicit timestamp
  equivalence.
- The settings page updates only the sync-age span while status details are
  unchanged. The host reuses one loopback UDP sender for quick volume and
  capture-arm packets, and the home-tile marker is cached instead of checked on
  every status poll.

### Developer notes
- Expanded host tests cover applied/configured endpoint fields, exhaustive
  lazy-clock equivalence, stale config-response races, capture cancel/restart
  races, test connection applied IP/scheme checks and oversized POST messages.
- Updated installer usage example and docs for v1.6.4.

### Notes
- Reinstall for the host, settings page and network worker fixes. Reboot (or
  reload SceShellUI) when convenient to load the updated embedded watcher with
  capture-gated raw streaming and the lazy hook evaluator; an older loaded
  watcher continues to work with the updated host.

## v1.6.3 — Faster polling and steadier background work

Reduces idle work in the settings page, host worker and controller watcher
while fixing release-note matching and surfacing clearer config errors.

### Fixed
- The settings page no longer overlaps its config or press-to-bind polling
  when a request is slow, and pauses background polling while the tab is
  hidden. After a save or unlock, a forced refresh still runs once the current
  request finishes.
- HTTP 500 config-read errors now show the specific reason (for example
  `config.ini is too large`) instead of only a generic status code.
- **Test connection** now checks the worker's applied protocol, avoiding a
  brief false result after switching between `https` and `http`.
- Release notes for a tag no longer match a longer version sharing the same
  prefix (for example `v1.6.1` vs `v1.6.10`). CI's changelog heading check uses
  the same exact boundary, and the test suite uses a synthetic changelog
  fixture instead of relying on an old release entry.
- The network worker now reports whether `config.ini` is missing, unreadable,
  too large or has an invalid `wiim_ip`, on startup and after a rejected
  reload.

### Performance
- The ShellUI watcher hook publishes active controls as one lock-free packed
  atomic snapshot and skips `clock_gettime` on input frames where no
  time-dependent transition or repeat can occur. Gesture behavior is
  unchanged; tests cover the lazy-timestamp fast path.
- The network worker waits until its next sync/retry deadline instead of
  waking every 200 ms, and a small wake pipe handles config reloads
  immediately.
- Settings requests reuse one config read per API call, read runtime status
  from atomics refreshed by the host main loop instead of scanning processes
  on every poll, and serve a cached copy of the generated HTML page.
- Config parsing scans without per-line or per-key allocations, and device
  discovery lowercases each responder field once instead of per check.

### Developer notes
- Added tests for lazy timestamp cases, parser edge cases, page polling
  guards, visibility pausing, applied-scheme connection checks, error detail
  display and exact release-note tag boundaries.

### Notes
- The host, settings page and network worker changes take effect after
  reinstalling. Reboot (or reload SceShellUI) when convenient to pick up the
  updated embedded watcher hook optimization; gestures and settings are
  identical either way.

## v1.6.2 — Self-healing settings listener

Keeps the settings page reachable after rest mode, network resets, or any
event that invalidates the listening socket while the host stays alive.

### Fixed
- The settings server now polls its listening socket and recreates it if
  `accept`/socket errors occur or the socket becomes invalid. Listener errors
  are logged instead of silently leaving port 8085 closed.
- The listener is refreshed after a long idle period, providing recovery even
  if a stale socket would otherwise block in `accept` forever.

### Notes
- Volume control, the watcher, and the Media-tab tile are unaffected; this
  only restores the settings page listener. Reinstall the payload to pick up
  the fix, or reboot when convenient.

## v1.6.1 — Config fixes and request hardening

A reliability release focused on safe config handling, stricter request
validation, and cleaner diagnostics.

### Settings page
- Config saves now keep comments, blank lines and unknown keys even when the
  file grows beyond 2 KiB. Saving refuses to overwrite a config that is
  unreadable or too large instead of dropping unknown settings or the PIN.
- **Test connection** now waits for the newly saved connection protocol
  (`https`/`http`) before reporting success, avoiding a stale "Connected"
  result after switching protocols on the same IP.
- Malformed requests are rejected cleanly: duplicate `Host`,
  `Content-Length`, `Origin`, `Referer`, `Sec-Fetch-Site` and PIN headers,
  embedded NUL characters, and non-numeric volume steps.

### Reliability
- The settings server, network worker and ShellUI watcher now share one
  16 KiB config reader/parser instead of the worker and watcher truncating at
  2 KiB.
- Config writes fsync both the file and its directory. `/data/ps5vol` uses
  mode `0755` (the config itself stays `0600`) so payload file checks work
  reliably across real/effective UIDs.
- Diagnostics read one consistent config snapshot per status request.

### Developer notes
- `tests/` now covers large configs, read-status handling, duplicate headers,
  NUL input and oversized-config protection.
- CI tags now verify a matching entry in this changelog.
- Clarified the `sceHttpCreateTemplate` auto-proxy argument and updated
  networking/home-tile comments.

### Notes
- Reboot the PS5 to load the updated embedded watcher parser; the running host
  and settings page updates take effect immediately after reinstalling.

## v1.6.0 — Hardening, diagnostics and plain HTTP support

A broad reliability and security update with better diagnostics and an option
for Linkplay devices that only expose plain HTTP.

### Settings page
- Added **Vol − / Vol + / Mute** quick test buttons that send the same commands
  as the controller.
- Diagnostics now show watcher online/PID/injection failures, Media-tile
  status and error text, the last controller event, and the last WiiM error
  with its age.
- Added PIN protection state display, a 10-second press-to-bind timeout, and
  a clear message when the watcher is offline.
- D-pad up/down can no longer be chosen as the modifier while the volume axis
  is D-pad.
- Added a **WiiM connection protocol** selector (`https` default, or `http`).

### Reliability
- Config saves are serialized, use a unique temp file, preserve comments and
  unknown keys, and are written with mode `0600`.
- Requests have a 5-second total deadline (HTTP 408), so incomplete/slow
  clients cannot hold the four settings-server slots.
- Earlier watcher/host improvements are preserved: the watcher polls config on
  a background thread with synchronized hook state, crash logging is
  async-signal-safe, and the duplicate-instance marker checks the process name.
- Discovery parses numeric/hex XML entities and tags with attributes, and uses
  strict HTTP status parsing.

### Fixed
- IPv4 validation now rejects `0.0.0.0/8`, link-local `169.254.0.0/16` and
  reserved `240.0.0.0/4` in both WiiM config and discovery.
- Installer downloads now fail closed when `SHA256SUMS` or a SHA-256 tool is
  missing or mismatched; use `--allow-unverified` only for old/custom releases.

### Developer notes
- Added host-compiled settings-server HTTP integration tests, browserless
  settings-page behavior tests, config/discovery helper tests, release
  checksum mock tests, clang-format checks and SPDX headers.
- Removed the legacy Media-tab tile opt-out/toggle code; the tile is strictly
  automatic/restored at payload start.

### Notes
- Reboot when convenient to load the updated embedded watcher (background
  config polling). Plain-HTTP WiiM support is implemented but only the HTTPS
  WiiM Amp Pro path has been verified on hardware.

## v1.5.0 — Reconnect fix and settings polish

Fixes automatic WiiM recovery and makes the settings page much easier to
diagnose and test.

### Fixed
- The WiiM worker now reopens its HTTP connection after an HTTP/TLS error,
  WiiM outage, or `wiim_ip` change, and reconnects automatically without
  restarting the payload.
- Added 2-second `libSceHttp` resolve/connect/send/receive timeouts and cleaned
  up partial network initialization.

### Settings page
- Diagnostics show watcher online/offline state and Media-tile status.
- Press-to-bind capture times out after 10 seconds and warns when the watcher
  is offline.
- Added **Vol − / Vol + / Mute** quick test buttons, PIN protection state, and
  D-pad/modifier conflict validation.
- Restored the previous PIN on non-401 unlock errors.

### Security
- Added a Host allow-list (IPv4/localhost), per-source-IP wrong-PIN throttling
  (5 failures → 15 s HTTP 429), `Sec-Fetch-Site` rejection, stricter
  `Content-Length`/HTTP-version parsing, and frame/CSP/referrer headers.
- `config.ini` is saved with mode `0600` because it can contain the PIN.

### Discovery and installer
- Discovery is bounded in total time, restricted to LAN IPv4 addresses, cached
  for 4 seconds, and sends the correct Host header for non-80 ports.
- `install.sh --file` no longer requires `curl`; Python engine errors are
  reported cleanly on timeouts/OS errors.

### Developer notes
- Split out host-testable settings helpers, added tile-planning/JSON/config
  tests, a Node syntax check for the embedded page JS, mock-engine installer
  tests, `./test.sh`, shellcheck in CI, pinned GitHub Actions and Dependabot.

### Notes
- Reboot to load the embedded watcher's background config polling and shared
  button table changes.

## v1.4.0 — Settings PIN and release workflow

Adds optional protection for the settings API and automates releases.

### Settings page
- Optional settings PIN (`X-PS5Vol-Pin`) with an unlock card, set/change/clear
  controls, and a readable HTML page while locked.
- Same-origin `Origin`/`Referer` checks on POST requests; cross-origin browser
  posts are refused while curl/installer clients without those headers remain
  allowed.

### Installer and release tooling
- Added `install.sh --uninstall` to remove `local/volbridge` from autoload and
  delete the stored payload from Payload Manager.
- Installer calls to the local ps5upload engine bypass environment proxies.
- CI verifies `version.hpp` against tags and publishes GitHub Releases from
  `v*` tags with `volbridge.elf` and a host-only `SHA256SUMS`.

### Developer notes
- Shared controller button table across the watcher, settings server and
  generated page JavaScript, with a host test.

## v1.3.0 — Diagnostics, discovery and installer

Onboarding, diagnostics and project-infrastructure release.

### Settings page
- **Discover WiiM on LAN**: SSDP/UPnP discovery lists Linkplay/WiiM devices
  with their name, model and IP; click a result to fill the WiiM IP field.
- **Test connection**: saves the current settings, then checks whether the
  WiiM answers and reports the result.
- **Diagnostics** card: installed version and **Show logs** / **Refresh logs**
  for the last 8 KiB of `volbridge.log`, `shellui.log` and `crash.log`.

### Documentation and tooling
- `COMPATIBILITY.md` records tested and untested hardware/features.
- GitHub Actions builds the payload with the pinned Docker builder, creates
  checksums and uploads artifacts.
- One-command `install.sh --host <PS5_IP>` downloads the release with checksum
  verification, uploads it into Payload Manager and updates the autoload list
  without disturbing existing entries.
- Added host controller-logic tests in `tests/pad_test.cpp`.

### Notes
- Controls, Media-tab tile and ready notification are unchanged from v1.2.0.
- Tested on PS5 system software 13.60 with a WiiM Amp Pro. License: GPL-3.0.
