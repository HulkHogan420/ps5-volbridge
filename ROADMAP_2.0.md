# PS5 Volume Bridge 2.0 refactor

**Status: implemented in v2.0.0.** `v1.6.11` remains tagged as the final 1.x
compatibility baseline. The payload, installer, settings page, config format,
and UDP protocol are preserved while the first-party code now lives in the
modular layout below.

## Completed scope

- Shared pure helpers live under `common/`; loopback ports/tokens/packet
  framing are centralized in `common/loopback_protocol.hpp`.
- Host services are separated into `ConfigStore`, `WiimClient`,
  `DiscoveryService`, `HomeTileService`, and a `SettingsBackend` interface
  implemented by `host/default_backend.cpp`; settings HTTP tests inject fakes.
- Watcher config polling and pending UDP send queues are extracted into
  `watcher/controls.*` and `watcher/pending_send.hpp` with host tests.
- The settings page is real `web/index.html`, `web/app.css`, and `web/app.js`
  assets combined by `tools/embed_assets.py` into a generated build header.
- Unused upstream overlay/FPS source files were removed; required OnionHEN
  injection/detour libraries stay under `upstream/source/` with explicit CMake
  roles.
- Existing 1.x config files (including legacy PIN migration), API routes, UDP
  protocol, tile ID, installer, and release asset names remain compatible.

## Goals

- Keep the standalone PS5 payload architecture, automatic Media-tab tile,
  optional settings PIN, Host/CSRF checks, and existing controller gestures.
- Split the current files into focused modules with explicit interfaces and
  host-testable pure helpers.
- Shrink the watcher's responsibilities: only read `GamePad.GetData`, manage
  the raw-capture control/session protocol, and send loopback events.
- Make the settings page a normal web asset instead of a raw string embedded
  in `settings_server.cpp`.
- Preserve upgrade compatibility for `config.ini`, including hashed PINs,
  legacy plaintext PIN migration, comments/unknown keys, and `0600` writes.
- Preserve release/install compatibility (`volbridge.elf` asset,
  `SHA256SUMS`, `install.sh` options, payload manager layout).

## Implemented layout

```text
common/
  button_table.hpp        controller bits + modifier canonicalization
  settings_util.hpp       validation, headers, Host/Origin/PIN helpers
  config_util.hpp         config parse/render + atomic read helpers
  pin_hash_util.hpp       PBKDF2 PIN hashing + verification cache helpers
  raw_capture_util.hpp    capture session IDs/acceptance helpers
  discovery_util.hpp      pure HTTP/XML/chunked parsing helpers
  json_util.hpp
  loopback_protocol.hpp   event/raw/control packet constants + framing
host/
  main.cpp                lifecycle, watcher injection, ready toast
  runtime_status.hpp/.cpp watcher/PID/injection status snapshot
  config_store.hpp/.cpp   cached config, atomic writes, PIN migration/cache
  wiim_client.hpp/.cpp    WiiM HTTP/HTTPS API, timeouts, reconnect/sync
  net_bridge.hpp/.cpp     UDP listeners, raw capture state machine
  discover.hpp/.cpp       SSDP + UPnP description fetch/parse service
  home_tile.hpp/.cpp      HomeTileService: tile files, nullfs bind, registration
  settings_server.hpp/.cpp HTTP routing, middleware, JSON/form handlers
  default_backend.cpp     SettingsBackend adapter for real host services
  version.hpp             version string
watcher/
  main.cpp                ShellUI hook + watcher threads
  controls.hpp/.cpp       config control polling/cache
  pending_send.hpp        bounded pending event/raw snapshot queues
  vol_watcher.hpp         pure controller gesture logic
web/
  index.html
  app.css
  app.js                  combined into generated C++ at build time
tools/
  embed_assets.py         turns web assets into generated C++ at build time
tests/
  unit/                   pure header/module tests
  integration/            HTTP, socket, config migration, installer mocks
```

## Refactor order

1. **Freeze the baseline**
   - Keep `v1.6.11` CI green and collect the current host/unit tests as the
     regression suite.
   - Add pure helper tests first when moving code; do not change behavior while
     moving files.

2. **Extract the pure/common layer**
   - Move shared headers into `common/` behind one include directory.
   - Introduce `loopback_protocol.hpp` for ports, tokens, packet lengths, and
     session encoding so host/watcher/tests cannot drift.
   - Extract the pending-send state machine from `shellui/main.cpp` into a
     host-testable helper.

3. **Separate host services behind interfaces**
   - `ConfigStore`: cache, atomic write, comment preservation, PIN migration.
   - `WiimClient`: request creation, sync, command mapping, error snapshot.
   - `DiscoveryService`: SSDP scan + bounded HTTP parsing, with cleanup.
   - `HomeTileService`: file staging, mount lifecycle, registration status.
   - `SettingsHttpServer`: request parsing/middleware/routes only; handlers
     call the services above.
   - This enables host integration tests to replace the WiiM/tile/runtime
     backends cleanly instead of duplicating stubs.

4. **Move the web UI out of C++**
   - Put HTML/CSS/JS in `web/` and generate the embedded page at build time.
   - Keep `BUTTONS` generated from `common/button_table.hpp`.
   - Add JavaScript tests against the actual asset files and an HTTP smoke test
     against the built page.
   - Keep `/api/*` response shapes stable during the refactor; add versioned
     API handling only if a route must change.

5. **Hardening cleanup**
   - Consider an explicit PIN session/cookie or short-lived verified-token flow
     instead of sending the PIN on every poll.
   - Make discovery fetch parsing fully incremental (no repeated body copies).
   - Add a safe app.db/tile-state check only if it can be tested on console
     firmware; otherwise keep the staged-artifact best-effort check documented.
   - Review true hardware validation of watcher hook/capture changes after a
     reboot or SceShellUI reload before declaring 2.0 ready.

6. **Remove obsolete tree**
   - Stop carrying unused upstream FPS-monitor overlay files that are not part
     of the build, while preserving GPL notices and upstream attribution.
   - Keep `upstream/` support libraries only while needed by injection/detour
     code; make their build role explicit in CMake.

## Compatibility constraints

- PS5 Payload SDK v0.50, clang/lld 18, C++20, Docker build path.
- No new runtime dependency outside what the payload SDK provides; host tests
  stay runnable in the Linux builder image.
- `wiim_scheme` HTTPS/HTTP behavior, volume-step mapping, gesture tokens,
  raw-capture session framing, and tile ID `VOLB00001` stay compatible.
- `install.sh --host`, `--file`, `--version`, `--uninstall`, and `--purge`
  continue to work; mock-engine tests remain mandatory.
- Release assets stay `volbridge.elf` + host-only `SHA256SUMS`; changelog
  headings continue to drive GitHub Release titles/bodies.
- Preserve GPL-3.0-or-later licensing and upstream copyright notices; include
  `(AI-assisted)` in commits/PRs/issues/messages per repository policy.

## Follow-up validation

- Hardware reboot / SceShellUI reload is still recommended after updating to
  exercise the embedded watcher build on console; host/API and build tests are
  covered in CI.
- Live `install.sh --uninstall --purge` remains best verified on a disposable
  console state after reboot; mock-engine tests cover success/retry paths.
