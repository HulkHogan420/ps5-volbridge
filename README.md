# PS5 Volume Bridge

[![Build](https://github.com/HulkHogan420/ps5-volbridge/actions/workflows/build.yml/badge.svg)](https://github.com/HulkHogan420/ps5-volbridge/actions/workflows/build.yml)

Control your TV volume from a DualSense on a jailbroken PS5, with no phone, PC, or Home Assistant needed while you play.

`volbridge.elf` runs in the background on the PS5, watches a controller gesture in the system UI, and sends volume/mute commands to a **WiiM Amp Pro** over your local network. In an eARC/CEC setup the WiiM is the device that actually attenuates the audio, and the TV's native volume overlay follows the WiiM's reported state. A small settings page on the PS5 lets you change the WiiM IP, volume step and **controller controls** from a phone or PC without editing files or rebooting. A **PS5 Volume Bridge** shortcut is also added to the PS5 Media tab so you can open the settings page from the console itself.

Tested on a PS5 on system software **13.60** with a **WiiM Amp Pro** on firmware `Linkplay.5.2.834734`, connected to a Hisense TV over eARC/CEC. See [`COMPATIBILITY.md`](COMPATIBILITY.md) for what is tested and what is untested.

> This is homebrew for a jailbroken console. It is not affiliated with Sony Interactive Entertainment or WiiM / Linkplay. Use at your own risk.

## Controls

The controls are configurable on the settings page. Out of the box they are:

| Gesture (default) | Action |
| --- | --- |
| Hold **R3** (right-stick click), push right stick **up** | Volume up by `volume_step` (default 1) |
| Hold **R3**, push right stick **down** | Volume down by `volume_step` |
| Keep the stick tilted while holding R3 | Repeat after ~0.4 s, then every ~0.15 s |
| **Double-tap R3** quickly with the stick centred | Toggle mute |

Available settings:

- **Volume modifier — press-to-bind:** click the modifier field on the settings page, then press any controller button or chord (1–4 buttons) and release. Examples: `R3`, `L3`, `L1 + R1`, `Options + R2`.
  - Bindable buttons: `L1`, `R1`, `L2`, `R2`, `L3`, `R3`, `Touchpad`, `Options`, `Create`, D-pad up/down/left/right, `Triangle`, `Circle`, `Cross`, `Square`.
  - Not bindable: **PS** and **Mute** — the system intercepts them before the watcher can read them.
  - `Create` is readable, but pressing it may also trigger the PS5 capture menu.
  - Stick directions are axes, not buttons, so tilt is selected with the axis dropdown rather than captured as a binding.
- **Volume axis:** `Right stick up/down`, `Left stick up/down`, or `D-pad up/down`.
- **Mute:** always **double-tap the chosen modifier** with the selected axis centred (for a chord like `L1 + R1`, press and release all buttons twice).

Notes:

- D-pad up/down cannot be used as the modifier when the volume axis is D-pad (the modifier itself would tilt that axis); the settings page and API reject that combination.
- The axis must be near centre when the modifier is pressed. Pressing the modifier while already aiming does not change the volume; recentre the axis, then push up or down.
- A single modifier tap does nothing, so the gesture does not fire accidentally in games that use that button. A tilted tap is a volume gesture, not a mute tap.
- Volume up/down also unmutes, matching typical TV remote behaviour.
- The gestures are read-only. **The game still receives the modifier and axis input**, so pick a combination that doesn't clash with the games you play (for example, R3 can mean melee or lock-on in some games, and plain unmodified buttons collide even more than chords).

## Settings page

While `volbridge.elf` is running, open this from any device on the same LAN:

```text
http://<PS5-IP>:8085/
```

**From the PS5 itself:** open the **PS5 Volume Bridge** icon in the **Media** tab. It is a browser shortcut that opens `http://127.0.0.1:8085/` on the console, so no phone or PC is needed.

The page shows:

- whether the WiiM is reachable, its current volume (0–100) and mute state, and how recently it synced;
- **WiiM IP address** and **WiiM connection protocol** (`HTTPS` default, or `HTTP` for some other Linkplay devices), with **Discover WiiM on LAN** (SSDP/UPnP discovery that lists Linkplay/WiiM devices with their name, model and IP; click a result to fill the field) and **Test connection** (saves the current settings, then reports whether the WiiM answers);
- **volume step (1–20)**;
- **Volume modifier** press-to-bind: click the field, press a button or chord on the DualSense, release to confirm; the page shows what is currently held and then the captured combination;
- **Volume axis** dropdown;
- a quick reminder of the controller gestures;
- **Vol − / Vol + / Mute** quick test buttons that send the same volume/mute commands as the controller;
- **Change settings PIN (optional)**, **Remove PIN protection**, and the current PIN protection state;
- **Diagnostics**: installed version, watcher online/offline state (PID and injection failure count/stopped flag), Media-tile status and last tile error, last controller event, last WiiM worker error, **Show logs** / **Refresh logs** for the host log, watcher log and crash log (last 8 KiB of each). Logs contain local IP addresses; redact them before sharing publicly.

For press-to-bind, the ShellUI watcher streams raw primary-controller button snapshots to the host over loopback, so the settings page can capture any readable button or chord without extra software. Capturing a binding does not apply it until you click **Save & apply**. Capture stops with a message after 10 seconds, and the page warns instead of listening when the watcher is offline.

Saving validates the values, atomically writes `/data/ps5vol/config.ini` (preserving comments, blank lines and unknown keys/values; saved with mode `0600`), and applies them live (no reboot or payload restart):

- the WiiM worker picks up a new IP or step within a fraction of a second; a changed IP reconnects automatically;
- the ShellUI watcher re-reads the control settings about once a second and switches gestures immediately without reloading the hook.

If the WiiM is not reachable at a new address, the status card shows "Not reachable yet" while the worker keeps retrying.

The page is served from the PS5 itself, has no external resources, and works offline on your LAN.

### Settings PIN and request security

- **Optional settings PIN.** Set a PIN on the page or with `settings_pin=...` in `config.ini` (4–64 visible ASCII characters, no spaces). When a PIN is set, every `/api/*` request needs it in the `X-PS5Vol-Pin` header (GET `/api/logs` stays reachable if `config.ini` cannot be read, so diagnostics can still be viewed while repairing it); the HTML page itself stays readable so it can show an unlock card. The PIN is sent in plain HTTP headers on your LAN; saves from the page store only a salted PBKDF2-HMAC-SHA256 hash (`settings_pin_hash=...`) in `config.ini` (mode `0600`), and legacy plaintext `settings_pin=...` entries are read and migrated automatically. It is not a PS5 login. Leave it unset to keep the old open behaviour. Clear it on the page with **Remove PIN protection** + **Save & apply** (or `clear_pin=1` via curl with the current PIN header). The API never returns the PIN, only `pin_set` in `/api/config`. After 5 wrong supplied PINs from one source IP, `/api/*` returns HTTP 429 for 15 seconds; background page polls without a PIN do not count towards that limit.
- **Host check and CSRF check.** Requests must use an allowed `Host` header: an IPv4 literal (for example `http://<PS5-IP>:8085/`) or `localhost`. Arbitrary DNS hostnames are refused with HTTP 403, which blocks browser DNS-rebinding attempts; use the PS5's IP address or the Media-tab tile, not a custom hostname. A `POST` whose `Origin` or `Referer` header is present must also match `http://<Host>`, and `Sec-Fetch-Site: cross-site` is refused. Clients that send no `Origin`/`Referer` (for example `curl`) remain allowed. Responses include `X-Frame-Options: DENY`, `Referrer-Policy: no-referrer` and a restrictive Content-Security-Policy. Each request has a 5-second total deadline (returns HTTP 408) so slow/incomplete connections cannot hold the four client slots. Keep the PS5 on a trusted network and do not expose port 8085 to the internet.

## How it works

```text
DualSense
   │  modifier + volume axis, double-tap modifier
   ▼
SceShellUI watcher (vol_shellui.elf, injected by the host)
   │  UDP 127.0.0.1:39032  ('U' = positive axis Y / down, 'D' = negative axis Y / up, 'M' = mute)
   ▼
volbridge.elf host  ──HTTPS──►  WiiM Amp Pro (https://<wiim_ip>/httpapi.asp?command=...)
   │                                  │
   │                                  └── eARC/CEC ──► TV shows its native volume overlay
   └── keeps the watcher attached across ShellUI restarts and rest mode
```

- **Watcher:** hooks `GamePad.GetData` inside `SceShellUI` (the same read-only shortcut technique used by shell overlays), reads `control_modifier` / `control_axis` from the config about once a second, tracks the configured gesture, and sends one-byte UDP events to the host. Controls are read from a lock-free snapshot, idle frames skip clock reads, and press-to-bind raw snapshots stream only while the settings page arms a capture. It draws nothing and does not consume or alter game input.
- **Host:** reads `/data/ps5vol/config.ini`, listens for watcher events on loopback, syncs the WiiM's current volume/mute state every second, and sends `setPlayerCmd:vol:<n>` / `setPlayerCmd:mute:<n>`. It uses `libSceHttp` with an accept-all SSL callback for HTTPS (the WiiM's local certificate is self-signed), supports `http` or `https` from `wiim_scheme`, has 2 s resolve/connect/send/receive timeouts, tracks the last event/error for Diagnostics, and automatically reopens/reconnects after an error, outage or endpoint change.
- **Settings server:** a small HTTP server inside the same host process listens on TCP 8085, serves the embedded settings page, returns a live status snapshot from the worker plus watcher/tile status and diagnostics, exposes version/log tails, runs SSDP discovery for WiiM/Linkplay devices on request, handles the quick volume test endpoint, and serializes atomically-written config changes (preserving unknown keys/comments) before requesting a live reload.
- **Discovery:** `GET /api/discover` sends SSDP `M-SEARCH` requests for UPnP MediaRenderer devices on UDP 239.255.255.250:1900, fetches each responder's `description.xml` over plain HTTP (bounded total time, LAN IPv4 only), keeps entries whose name/model/manufacturer matches WiiM or Linkplay, and returns their IP, name, model and UUID. Discovery is serialized and cached for 4 seconds. It uses separate short-lived sockets from the WiiM HTTPS worker.
- **Connection test:** the settings page's **Test connection** button saves the current form values (same validation as Save & apply), then polls the worker snapshot for up to six seconds until the configured IP reports a live WiiM sync, or reports that it did not answer.
- **Media-tab shortcut:** the host registers a small app tile (`VOLB00001`, title "PS5 Volume Bridge") whose `deeplinkUri` opens `http://127.0.0.1:8085/` in the PS5 browser. It stages the tile files under `/data/ps5vol/tile/VOLB00001/`, bind-mounts them at `/system_ex/app/VOLB00001`, and registers the title through Sony's `libSceAppInstUtil` (the same approach used by ps5upload's web UI tile). The nullfs bind is re-established automatically on later boots. Tile status checks both the marker file and the staged title artifacts, so removing the tile on the home screen is detected and the next payload start registers it again.
- **Ready toast:** the host poll loop sends one PS5 notification (`[PS5 Volume Bridge] Ready - volume controls are active.`) when both conditions are true: the watcher marker matches the live `SceShellUI` PID, and the WiiM worker reports a live synced connection. It does not wait for the tile registration, and it will not claim readiness if the WiiM is still unreachable.
- **No custom HUD:** the bridge does not draw on screen. In the tested eARC/CEC setup the TV shows its own volume bar when the WiiM changes volume. If your TV does not mirror WiiM volume changes, volume still works but there is no overlay.

## Requirements

- A jailbroken PS5 with a working payload loader and kernel patch environment. Tested with **kstuff-lite**, **Payload Manager**, and **elfldr** on firmware 13.60.
- A **WiiM Amp Pro** (or compatible Linkplay/WiiM device) on the same LAN, with a stable IPv4 address and its local HTTPS API reachable from the PS5. Port 80 is not required; the tested firmware answers only on HTTPS port 443.
- The PS5 can reach the WiiM directly on the LAN (no guest-network isolation between them). SSDP multicast (UDP 1900) and HTTP port 49152 on the WiiM are needed for automatic discovery; if multicast is blocked, enter the WiiM IP manually.
- A phone, tablet or PC with a current browser for the settings page (optional: the Media-tab tile opens it on the PS5 itself). The page is plain HTTP on port 8085 with an optional settings PIN.
- Optional: HDMI-CEC/eARC routing from TV to WiiM if you want the TV's native volume overlay. This is independent of the settings/diagnostics features.

## Installation

### One-command install (ps5upload engine)

If you already run the [ps5upload](https://github.com/phantomptr/ps5upload) engine on a computer on the same LAN, the installer downloads the latest release, verifies its checksum, uploads it into Payload Manager as `local/volbridge`, and adds it to the boot autoload list:

```bash
./install.sh --host <PS5_IP>
```

- Requirements on the computer running the script: `python3`, the ps5upload engine reachable at `http://127.0.0.1:19113`, and `curl` plus `sha256sum`/`shasum` when downloading a release (`--file` needs neither `curl` nor the checksum tools). Calls to the local engine bypass any `HTTP_PROXY`/`HTTPS_PROXY` environment settings.
- Options: `--engine <url>` (or `PS5UPLOAD_URL`), `--version <tag>` (for example `v1.6.11`; default latest), `--file <path>` (install a local `volbridge.elf` instead of downloading), `--allow-unverified` (skip release SHA-256 verification; not recommended), `--uninstall [--purge]`, `--host` or `PS5_HOST`.
- Downloading a release now fails closed if `SHA256SUMS` or a SHA-256 tool is missing or the checksum does not match; `--allow-unverified` is required for old/custom releases without checksums.
- The script requires Payload Manager to be running on the PS5. It preserves your existing autoload entries and pauses, appends `local/volbridge` only if missing, and does not enable autoload if you had disabled it (it prints a note instead).
- After it finishes, reboot the PS5 and wait about two minutes for the ready notification, then configure the WiiM on the settings page (use **Discover WiiM on LAN**).

### Uninstall

With the same ps5upload engine running, remove the autoload entry and the stored payload from Payload Manager:

```bash
./install.sh --host <PS5_IP> --uninstall
```

The script removes `local/volbridge` from Payload Manager's autoload list, leaves your other entries and autoload enabled/disabled state intact, and deletes the stored `volbridge.elf` payload. Then:

1. **Reboot the PS5** so the running host, the injected watcher and its tile bind go away. `SceShellUI` keeps an injected watcher until it restarts.
2. The **PS5 Volume Bridge** tile may remain on the home screen; delete it in the PS5 UI, or remove the staged files under `/user/app/VOLB00001` and `/user/appmeta/VOLB00001`.
3. Optional cleanup on the console: delete `/data/ps5vol` (your settings, logs and staged tile files).

To ask the ps5upload engine to remove those console folders as part of uninstall, use `--purge`:

```bash
./install.sh --host <PS5_IP> --uninstall --purge
```

`--purge` calls the engine's console delete route for `/data/ps5vol`, `/user/app/VOLB00001` and `/user/appmeta/VOLB00001`. If a path cannot be removed while the payload or tile mount is still active, the script reports the failure and exits non-zero; reboot and rerun the same command to finish.

### 2.0 refactor plan

`v1.6.11` is the final 1.x baseline. The planned 2.0 modularization and
compatibility constraints are documented in [`ROADMAP_2.0.md`](ROADMAP_2.0.md).

### Manual install

1. **Get `volbridge.elf`.** Build it with `./build.sh` (see [Building](#building)) or use a release asset.
2. **Put it in Payload Manager.** The tested layout is:
   ```text
   /data/pldmgr/payloads/local/volbridge/volbridge.elf
   ```
   You can upload it through Payload Manager's web UI, or use `ps5upload`'s Payload Manager endpoints (`/api/ps5/pldmgr/store`).
3. **Add it to the boot autoload list.** In Payload Manager's autoload list, add:
   ```text
   local/volbridge
   ```
   It must load **after** `local/kstuff`. Placing it at the end of the list is fine. Leave the existing entries and pauses unchanged. Example tail of an autoload list:
   ```text
   repo/ps5upload@...
   repo/elfldr@...
   local/breeze
   local/volbridge
   ```
4. **Configure the WiiM.** Either create `/data/ps5vol/config.ini` now (see [Configuration](#configuration)), or leave it unset and enter the WiiM IP on the settings page after the first boot.
5. **Reboot the PS5.** After reaching the home screen, wait about **two minutes**. The host deliberately waits for `SceShellUI` to settle before attaching the watcher (this avoids injecting into a still-booting system UI).
6. **Open the settings page** from a phone or PC on the same LAN at `http://<PS5-IP>:8085/` (if you did not create `config.ini` manually, set the WiiM IP here and save). You can also launch the **PS5 Volume Bridge** tile in the PS5 Media tab, which opens the same page in the PS5 browser.
   - The tile is registered by the host once the console has settled after boot (about two minutes), then automatically restored on later boots.
7. **Wait for the ready toast.** Once the controller watcher is attached and the WiiM worker has connected, the PS5 shows a notification: **`[PS5 Volume Bridge] Ready - volume controls are active.`** It fires once per payload run. If the WiiM is unreachable or not configured yet, it waits until a connection succeeds (for example after saving the IP on the settings page).

After the first successful run, files live under:

```text
/data/ps5vol/config.ini       your settings
/data/ps5vol/volbridge.log    host + WiiM worker log
/data/ps5vol/shellui.log      watcher log
/data/ps5vol/crash.log        host crash log (if any)
```

### Updating

- **WiiM IP / volume step:** change them on the settings page. They are saved to `config.ini` and applied live without restarting or rebooting.
- **Host-only code changes:** replace `volbridge.elf` in Payload Manager, restart the host payload, or reboot. The watcher can stay loaded.
- **Watcher changes** (`vol_shellui.elf`, compiled into the host): reboot the PS5. `SceShellUI` keeps an injected watcher until it restarts, and a second hook on the same `GamePad.GetData` entry cannot replace it in place. Reboot clears it.

## Configuration

`/data/ps5vol/config.ini` is a simple `key=value` file; lines starting with `#` or `;` are ignored.

```ini
# IPv4 address of the WiiM Amp Pro on your LAN.
wiim_ip=192.168.1.50

# Connection protocol: https (default) or http.
wiim_scheme=https

# WiiM volume points per volume step (1-20).
volume_step=1

# Volume gesture: modifier button/chord and vertical axis.
# control_modifier: 1-4 button ids joined with '+', e.g. r3, l3, l1+r1, options+l2
#   ids: l1 r1 l2 r2 l3 r3 touchpad options create up down left right triangle circle cross square
# control_axis: right_y | left_y | dpad
control_modifier=r3
control_axis=right_y

# Optional settings-page PIN (4-64 visible characters, no spaces).
# When set, /api/* requests need the X-PS5Vol-Pin header. Omit for no PIN.
# settings_pin=1234
# The settings page stores this as a salted settings_pin_hash=... value;
# a manual plaintext settings_pin=... is accepted and migrated.
```

- **`wiim_ip`** (required) — IPv4 address of the WiiM. There is no built-in default. If it is missing or invalid, the host logs an error and re-reads the file every two seconds until a valid address appears.
- **`wiim_scheme`** (optional, default `https`) — `https` or `http`. The tested WiiM Amp Pro answers only over HTTPS; `http` is available for other Linkplay devices that expose plain HTTP on port 80.
- **`volume_step`** (optional, default `1`) — integer from 1 to 20. `step` is accepted as an alias.
- **`control_modifier`** (optional, default `r3`) — 1–4 button ids joined with `+`, held while moving the volume axis. Double-tapping this modifier with the axis centred toggles mute. Legacy single-button aliases `l1_r1`, `l1r1` and `touch_pad` are accepted.
- **`control_axis`** (optional, default `right_y`) — vertical control read while the modifier is held: right stick, left stick, or D-pad up/down. `right`, `left` and `d-pad` aliases are accepted.
- **`settings_pin`** (optional, default unset) — 4–64 visible ASCII characters with no spaces (use at least 6 for better security). When set, `/api/*` requests (including `/api/config`, `/api/volume`, `/api/discover` and `/api/learn`) must send `X-PS5Vol-Pin: <pin>`; GET `/api/logs` stays reachable if `config.ini` cannot be read so diagnostics remain available while repairing it. The HTML page stays readable and shows an unlock prompt. Saving settings on the page can set, change or clear it (`new_pin=...` / `clear_pin=1` on `POST /api/config`). Saves write a salted PBKDF2-HMAC-SHA256 hash as `settings_pin_hash=...` (mode `0600`), never plaintext; a manually written plaintext `settings_pin=...` is still accepted and is migrated at startup or on the next save. The PIN is still sent unencrypted over LAN HTTP; it is not a PS5 login.
- Changes saved through the settings page are written atomically, preserve comments/unknown keys, and apply immediately: the host worker reloads WiiM IP/scheme/step, and the ShellUI watcher reloads controls within about a second.
- If you edit `config.ini` manually while the payload is already running with a valid config, the host needs a restart (or reboot) to apply IP/step changes; control changes are picked up by the watcher automatically. The settings page avoids all of that.
- If the WiiM's LAN address changes, update `wiim_ip` on the settings page — no restart is required. A DHCP reservation for the WiiM is still recommended.

## Building

### Docker (recommended)

Requirements: Docker, network access on the first run.

```bash
./build.sh
```

The script builds a local builder image from [`Dockerfile`](Dockerfile) on first use. The image pins PS5 Payload SDK **v0.50** by SHA-256 and provides clang-18/lld-18, CMake, Ninja, and Python 3.

Outputs:

```text
out/volbridge.elf      host payload (the file you install)
out/vol_shellui.elf    watcher, also embedded inside volbridge.elf
```

Only `out/volbridge.elf` needs to be copied to the PS5.

**Host tests:** `./test.sh` runs the C++ unit tests (`pad_test`, `button_table_test`, `settings_util_test`, `pin_hash_util_test`, `config_util_test`, `discover_util_test`, `discover_http_test`, `home_tile_plan_test`, `json_util_test`), the host compiled `settings_server` HTTP integration test (including startup PIN migration), compile-checks the discovery helper, checks the embedded settings-page JavaScript syntax and behavior with Node, and runs the mock-engine installer tests (`tests/install_test.py`, including release checksum and purge paths). Requirements: `g++`, `python3`, and `node`.

**CI:** [`.github/workflows/build.yml`](.github/workflows/build.yml) runs on pushes, pull requests, tags and manual dispatch. On tags it first checks that `version.hpp` matches the tag (for example tag `v1.6.11` must have `kVersion = "1.6.11"`) and that `CHANGELOG.md` has an entry for the tag. It runs `clang-format --dry-run --Werror` on the project C++ files, `shellcheck` on the shell scripts, runs `./test.sh` (host tests, JS/e2e checks and installer tests), builds the payload in Docker using the same `Dockerfile`/`build.sh`, writes `out/SHA256SUMS`, and uploads `volbridge.elf`, `vol_shellui.elf` and `SHA256SUMS` as workflow artifacts. On `v*` tags, a `release` job after the build publishes/updates a GitHub Release for the tag with `volbridge.elf` and a host-only `SHA256SUMS` (so `install.sh` can verify downloads). The release title and body come from the matching `CHANGELOG.md` section (see [`RELEASE_NOTES_TEMPLATE.md`](RELEASE_NOTES_TEMPLATE.md)). GitHub Actions are pinned by commit SHA with Dependabot updates configured.

### Manual build

You need clang 18/lld 18, CMake ≥ 3.20, Ninja, Python 3, and the [PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk) v0.50 at `PS5_PAYLOAD_SDK`.

```bash
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
export LLVM_CONFIG=/usr/bin/llvm-config-18
export PATH="$PS5_PAYLOAD_SDK/bin:$PATH"

prospero-cmake -S upstream/source -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DPS5_PAYLOAD_SDK="$PS5_PAYLOAD_SDK"
cmake --build build --target volbridge -j"$(nproc)"
```

The result is `build/bin/volbridge.elf`; the embedded watcher is `build/bin/vol_shellui.elf`.

### Source layout

- `upstream/source/fps_monitor/common/button_table.hpp` — shared controller button table and modifier-chord parser used by the watcher, settings server and generated page JavaScript.
- `upstream/source/fps_monitor/shellui/vol_watcher.hpp` — pure R3/stick gesture logic (host-testable).
- `upstream/source/fps_monitor/shellui/main.cpp` — ShellUI bootstrap, `GamePad.GetData` hook, UDP sender.
- `upstream/source/fps_monitor/source/net_bridge.cpp` — config parser/reload, WiiM HTTPS worker with timeouts/reconnect, loopback UDP listener, status snapshot and quick-test event sender.
- `upstream/source/fps_monitor/source/settings_server.cpp` — embedded settings page, optional PIN/host/CSRF checks, press-to-bind capture API, quick volume test, watcher/tile status, discovery/logs endpoints, JSON/form API and config writer on port 8085.
- `upstream/source/fps_monitor/common/settings_util.hpp` — host-testable IP, PIN, form parsing and header/Host/Origin helpers shared by the settings server, watcher, network worker and tests.
- `upstream/source/fps_monitor/common/config_util.hpp` — shared 16 KiB config reader/parser and renderer that preserves comments/unknown keys, used by the settings server, watcher and network worker.
- `upstream/source/fps_monitor/common/pin_hash_util.hpp` — host-testable salted PBKDF2-HMAC-SHA256 PIN hash encoder/verifier.
- `upstream/source/fps_monitor/source/runtime_status.hpp` — watcher online/PID/injection status exposed to the settings page.
- `upstream/source/fps_monitor/source/discover.cpp` / `discover.hpp` / `discover_util.hpp` — SSDP + UPnP description discovery for WiiM/Linkplay devices (bounded/cached sockets plus host-testable parsing helpers).
- `upstream/source/fps_monitor/source/version.hpp` — version string shown in diagnostics and logs.
- `upstream/source/fps_monitor/source/home_tile.cpp` / `home_tile_plan.hpp` — Media-tab tile files, nullfs bind and Sony app registration.
- `upstream/source/fps_monitor/source/volbridge_icon.c` + `assets/volbridge_icon0.png` — embedded tile icon (`tools/make_icon.js` regenerates it).
- `upstream/source/fps_monitor/source/main.cpp` — host lifecycle, watcher injection/watchdog and ready toast.
- `install.sh` — one-command installer/uninstaller using the ps5upload engine and Payload Manager.
- `test.sh` — local host test runner (C++ tests, page JS syntax check, mock installer test).
- `tests/pad_test.cpp` — host unit tests for the controller gesture logic.
- `tests/button_table_test.cpp` — host unit tests for the shared button table and modifier parser.
- `tests/settings_util_test.cpp` / `tests/pin_hash_util_test.cpp` / `tests/config_util_test.cpp` / `tests/discover_util_test.cpp` / `tests/discover_http_test.cpp` — host unit/socket tests for validation/security helpers, PIN hashing/migration, config preservation, discovery parsing and HTTP framing/timeouts.
- `tests/settings_server_test.cpp` + `tests/host_stubs/` — host compiled HTTP integration tests (routing, Host/PIN/CSRF middleware, slowloris deadline, PIN throttle, concurrent saves, volume/PIN/config APIs).
- `tests/home_tile_plan_test.cpp` / `tests/json_util_test.cpp` — host unit tests for tile planning and JSON escaping.
- `tests/check_page_js.js` / `tests/page_behavior_test.js` — Node syntax check and browserless DOM behavior test for the embedded settings page JavaScript.
- `tests/install_test.py` — mock ps5upload-engine tests for install/uninstall/--purge/proxy bypass/release checksum paths.
- `config.example.ini` — annotated example configuration, including optional `settings_pin`.
- `CHANGELOG.md` — user-facing release notes; GitHub Releases use the matching section.
- `RELEASE_NOTES_TEMPLATE.md` — guide and template for future changelog/release-note entries.
- `tools/extract_release_notes.py` — extracts a release title/body from `CHANGELOG.md` for CI.
- `COMPATIBILITY.md` — tested/untested hardware and feature matrix.
- `ROADMAP_2.0.md` — final 1.x baseline notes and the planned 2.0 refactor/module layout.
- `upstream/source/` — the OnionHEN/fps-monitor-panel support libraries kept from upstream (injection, detours, Mono helpers, etc.). Many upstream FPS/overlay files remain in the tree but are not built into `volbridge.elf`.

## Troubleshooting

Start with the logs:

```bash
# from the PS5 shell/FTP view
tail -n 50 /data/ps5vol/volbridge.log
tail -n 50 /data/ps5vol/shellui.log
```

A healthy start looks like:

```text
ps5vol: started pid=... uid=1
ps5vol-net: WiiM at 192.168.1.50, volume_step=1
ps5vol-web: settings page on http://<PS5-IP>:8085/
ps5vol-net: listening on UDP 39032
ps5vol-net: HTTP ready for 192.168.1.50 (volume_step=1)
ps5vol-net: initial state vol=25 mute=0 (... ms)
ps5vol: injecting watcher into SceShellUI pid=...
ps5vol: watcher online pid=...
ps5vol: home tile files staged and bound; calling AppInstallAll
ps5vol: home tile VOLB00001 added via AppInstallAll rc=0
ps5vol: ready notification sent (watcher online, WiiM synced)
```

On later boots the tile line is instead `ps5vol: home tile re-mounted after reboot (no Sony call)`. The tile is only added on the first run after installing/upgrading to a build with the shortcut.

and in `shellui.log`:

```text
ps5vol-ui: GamePad.GetData hooked at 0x...
ps5vol-ui: watcher online pid=... port=39032
```

| Symptom | Things to check |
| --- | --- |
| No volume changes right after boot | Wait ~2 minutes; the host waits for `SceShellUI` to settle. Check both logs. |
| No volume changes at all | Is `wiim_ip` set correctly? Can the PS5 reach the WiiM? Does `volbridge.log` show `initial state` and `watcher online`? |
| `no valid wiim_ip` in log | Open `http://<PS5-IP>:8085/` and save the WiiM IP, or create `/data/ps5vol/config.ini` with `wiim_ip=<address>`. The worker retries every 2 seconds. |
| Settings page does not open | Check the PS5 is online; use `http://<PS5-IP>:8085/` (HTTP, port 8085). Look for `ps5vol-web: settings page` or bind warnings in `volbridge.log`; make sure port 8085 is not blocked or used by another service. |
| Saved settings show "Not reachable yet" | The IP is valid but the PS5 cannot reach the WiiM there. Check the address, VLAN/firewall isolation, and WiiM power. |
| Log shows events, but volume does not change | Check `ps5vol-net` warnings for HTTP/SSL errors; confirm the WiiM API is reachable over HTTPS from the LAN. |
| Mute does not trigger | Double-tap the chosen modifier quickly with the axis centred. A tilted tap is treated as a volume gesture and does not count; a triple tap does not mute. |
| New controls don't take effect | Wait about a second and check `shellui.log` for `controls modifier=... axis=...`. The watcher re-reads the config every second and resets any in-progress gesture when controls change. If nothing was logged, confirm the settings page saved successfully (or that `control_modifier` / `control_axis` are valid). |
| Press-to-bind doesn't see a button | Press and release a button/chord with 1–4 readable buttons within 10 seconds. PS and Mute cannot be captured (system-intercepted). Create may open the capture menu. The capture uses the primary controller and needs the watcher online (Diagnostics shows `Watcher: online`); check `volbridge.log` for `listening for raw buttons on UDP 39033` and `watcher online`. |
| PS5 Volume Bridge tile doesn't appear in Media | Wait until the logs show the tile added or re-mounted (about two minutes after boot). Check for `ps5vol: home tile` warnings; if Sony's installer refused, the log shows the return code. Tile status checks the marker and staged title folders; if you deleted the tile on the PS5, reboot or restart the payload so it registers again. If the staged folders are still present while the tile is gone, also remove `/data/ps5vol/tile/registered` and reboot. |
| Tile opens a blank/refused browser page | Open `http://<PS5-IP>:8085/` from another device first to confirm the settings server is up; the tile uses `http://127.0.0.1:8085/` on the console. |
| No "Ready" notification | It is sent once per payload run, only after both `watcher online` and a synced WiiM connection. Check `volbridge.log` for `ready notification sent`; if the WiiM is unreachable or not configured, fix that first. |
| Discover WiiM finds nothing | Discovery uses SSDP multicast on UDP 1900 and fetches each responder's description over HTTP (usually port 49152). It does not cross VLANs/guest networks. Some networks block multicast; enter the WiiM IP manually if so. Results are cached for about 4 seconds. |
| Settings page says "Settings locked" / API returns 401 | A settings PIN is set. Enter it in the unlock card, or send `X-PS5Vol-Pin: <pin>` with curl. Five wrong supplied PINs from one device trigger HTTP 429 for 15 seconds; wait and try again. To clear a forgotten PIN, edit `/data/ps5vol/config.ini` on the console and remove the `settings_pin_hash` (and any legacy `settings_pin`) line, then restart the payload host or reboot. |
| Settings page says 403 "host not allowed" | Open the page using the PS5's IP address (`http://<PS5-IP>:8085/`), `http://127.0.0.1:8085/` on the console, or `http://localhost:8085/`. Arbitrary DNS hostnames are refused to block DNS-rebinding. |
| Browser POST returns 403 / "cross-origin request refused" | The request's `Origin`/`Referer` did not match the PS5's `Host`, or was marked cross-site. Open the page directly from the PS5 address; curl/scripts that send neither header are allowed. |
| Test connection reports no answer | The test saves the entered IP first. Check for a typo, that the WiiM is on and on the same network, that the PS5 can reach HTTPS port 443 on it, and check the **Show logs** output for `ps5vol-net` warnings. |
| Volume changes but no TV overlay | The TV only shows its overlay if it mirrors WiiM volume changes over CEC/eARC. The PS5 does not draw an overlay. |
| Game reacts to the gesture | R3 and stick input still reach the game. Avoid games that bind R3 heavily, or try a different control design. |
| Watcher won't update | Reboot the PS5 to clear the old `SceShellUI` hook. |
| WiiM IP changed | Update `wiim_ip` on the settings page and save; the worker reconnects automatically. If edited by hand, restart the payload. |

## Limitations

- Tested only on PS5 system software 13.60 and a WiiM Amp Pro on the firmware noted above. Other firmware versions and WiiM/Linkplay models are untested.
- The watcher relies on Mono/ShellUI internals and `GamePad.GetData`, which can change between system software versions.
- The WiiM's local certificate is self-signed, so the host accepts any certificate for the configured IP. This is intended for a trusted local LAN only. Do not expose the WiiM or PS5 to an untrusted network.
- Input pass-through is intentional: the game still sees R3 and right-stick movement. Fully suppressing the gesture would require a more invasive input hook.
- The WiiM local HTTP API is community-documented and unofficial; firmware changes could alter it.
- The settings page on port 8085 uses plain HTTP. The optional settings PIN gates `/api/*`, Host/Origin checks block browser DNS-rebinding and cross-site POSTs, incomplete/slow requests time out after 5 seconds, and wrong PINs are throttled per source IP, but the PIN is sent unencrypted over the LAN (saved configs keep only a salted PBKDF2-HMAC-SHA256 hash, mode `0600`). Anyone on your LAN who can reach the PS5 can still read the page and attempt the PIN. Access it by PS5 IP address or `localhost`; arbitrary hostnames are refused. Do not port-forward it or expose it to untrusted networks.
- Plain-HTTP WiiM support (`wiim_scheme=http`) is implemented but only the HTTPS WiiM Amp Pro path has been verified on hardware; other Linkplay devices remain untested.
- No on-screen HUD is drawn by this project.

## Credits, AI disclosure, and license

This project is built on the work of the PS5 homebrew community. In particular:

- [`rawalakshay/fps-monitor-panel`](https://github.com/rawalakshay/fps-monitor-panel) and OnionHEN / LightningMods for the standalone payload bootstrap, ShellUI injection, `GamePad.GetData` shortcut pattern, detour/injection libraries, and support code.
- [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk) and [elfldr](https://github.com/ps5-payload-dev/elfldr) for the toolchain, ELF/networking helpers and self-signed SSL callback pattern.
- The WiiM / Linkplay community for documenting the local `httpapi.asp` commands.

See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for full component notices and license terms.

**AI disclosure:** this project's code and documentation were developed with the help of an AI coding assistant, and tested on the author's hardware.

**License:** GNU General Public License v3.0 — see [`LICENSE`](LICENSE). Because this is a derivative of GPL-3.0 projects, any redistributed binaries must be accompanied by the corresponding source under the same license.
