# Compatibility

This project touches shell internals and Sony's app installer, so the honest
answer is: **one configuration is tested, and everything else is untested until
someone reports it**. This page records what was actually verified on hardware.

Tested with **v1.2.0 / v1.3.0**, the **v1.4.0 / v1.5.0** host/API, the **v1.6.0 through v1.6.11** host/API, the **v2.0.0** modular refactor, and the **v2.1.0** multi-output/custom-profile host/API on the console with a WiiM Amp Pro; **v2.2.0** adds the wide-net adapters/pairing/profile upgrades covered by host mock-server and protocol tests unless noted otherwise. The watcher shares the controller button table and UDP protocol across these versions and was reloaded after a SceShellUI restart during testing; the v1.6.3–v2.0.0 lock-free/lazy-timestamp hook fast path, capture-gated raw streaming, forced capture-start snapshot, raw session-ID tagging, fallback reset, socket send recovery, transient `EAGAIN` pending retry, and extracted pending/control helpers are host-tested; reboot or reload SceShellUI on console to exercise the latest embedded watcher build. **v2.0.0 implemented the modular layout in [`ROADMAP_2.0.md`](ROADMAP_2.0.md); v1.6.11 remains the final 1.x baseline; v2.1.0 adds built-in and user-defined outputs; v2.2.0 adds wide-net built-in adapters, pairing/credentials and profile upgrades; v2.2.1 is a host-only web UI/docs fix with no protocol or config changes; v2.3.0 adds the native PS5 launcher/title `PPSA91085` and the audit hardening pass.**

## Verified configuration

| Part | Details | Status |
| --- | --- | --- |
| Console | PS5 on system software **13.60** (`r229358/releases/13.60`) | Tested |
| Jailbreak / loader | kstuff-lite, Payload Manager, elfldr (ps5upload's helper used during development) | Tested |
| Audio device | **WiiM Amp Pro**, firmware `Linkplay.5.2.834734` (`project=WiiM_AMP`), HTTPS-only local API on port 443 with a self-signed certificate | Tested |
| Discovery | SSDP MediaRenderer + UPnP description; enriches name, model, manufacturer, UUID, model/serial/device-type and matches built-in outputs (WiiM/Linkplay, MusicCast, Sonos) plus custom profile `discovery` rules. Verified on console that the WiiM matches `wiim` and a temporary custom profile rule, and that profile save/delete refreshes matches | Tested on the same LAN |
| Built-in outputs | `wiim` (WiiM/Linkplay HTTP(S) API) verified on console; `musiccast`, `sonos`, `bluos`, `denon`, `heos`, `onkyo`, `roku_tv`, `bravia`, `philips_js`, `upnp`, `vizio`, `panasonic`, `lg_webos`, `samsung`, `cast` (Cast v2 receiver volume) and `homeassistant` REST are covered by host mock HTTP/TCP/WebSocket/protobuf tests | WiiM tested on console; other built-ins host-tested only (real-hardware reports welcome) |
| Pairing & credentials | Built-in Setup UI/API saves per-output credentials in `/data/ps5vol/output-credentials.json` (mode `0600`, values never returned by API); automated pairing implemented for LG webOS (`client_key`), Samsung Tizen (`token`) and Vizio SmartCast (`auth_token`); PSK/username/password/entity fields for Bravia, Philips and Home Assistant | Host/API tested; pairing against real TVs untested |
| Custom HTTP profiles | `/data/ps5vol/outputs/*.json` profiles with JSON/regex status parsers, multi-step templates, headers, scaling, validation/atomic `0600` store and `custom:<id>` activation. Verified on console with a real WiiM HTTPS profile (CRUD, probe, activate, active-delete guard, restore) | Tested on console and host mock HTTP server |
| TV / audio path | Hisense TV + eARC/CEC to the WiiM; the TV's native volume overlay follows the WiiM's volume changes | Tested |
| Controller | Standard DualSense (wireless) — buttons, sticks, press-to-bind capture, double-tap mute | Tested |
| Settings page | HTTP API and embedded JavaScript exercised from a LAN client (`curl`, Node syntax/behavior tests, and host-compiled HTTP integration tests); optional PIN gate (`X-PS5Vol-Pin`, 401s, set/change/clear, 15 s per-IP lockout after 5 wrong PINs), salted PBKDF2-HMAC-SHA256 PIN storage with legacy plaintext migration and verified-PIN cache (v1.6.10–v1.6.11), Host allow-list (403 for arbitrary hostnames), same-origin `Origin`/`Referer`/`Sec-Fetch-Site` POST/DELETE checks, duplicate header/NUL rejection, 5 s total request deadline (HTTP 408 verified on console), security headers, serialized config saves preserving comments/unknown keys across >3 KiB configs (verified on console), unified 16 KiB config parser, listener poll/recreate after idle/error (v1.6.2 verified after idle renewal), in-flight polling guards/visibility pause, cached HTML/status/config snapshot and stale-response/capture-session guards (v1.6.3–v1.6.4), watcher/tile/last-event/last-error diagnostics, D-pad conflict validation, `wiim_scheme` selector, quick volume test endpoint, output selector, custom HTTP profile editor and discovery match fields (`v2.1.0`; API CRUD/probe verified on console, editor JS behavior host-tested); uses standard `fetch`/`URLSearchParams` and should work in any current browser | Server/API tested; browser-by-browser matrix untested |
| Network recovery | Changed `wiim_ip` to an unreachable test address and back without restarting the payload; the worker reconnected and resynced (v1.5.0 reconnect fix). Switched `wiim_scheme` to `http` (expected failure, error recorded) and back to `https` with automatic resync in v1.6.0; reloaded a >3 KiB config with managed keys after padding comments in v1.6.1. Config save kept mode `0600` and the running watcher still picked up control changes after `/data/ps5vol` was set to `0755` | Tested |
| Installer | `install.sh` install (release download with SHA-256 check and `--file`) and `--uninstall` tested against ps5upload engine + Payload Manager; autoload and stored payload restored afterwards; mock-engine tests cover proxy bypass, idempotency, disabled-autoload preservation, release downloads, fail-closed/mismatch/missing checksum paths (`--allow-unverified`) and --uninstall --purge success/retry reporting (v1.6.10) | Tested (purge delete route mock-tested) |
| Native PS5 app | Title `PPSA91085` (`native/`, `eboot.bin` + `sce_sys/param.json` + clean-room `sce_module/libc.prx`) packaged as `PPSA91085.zip`; launcher detects an already-running settings server on port 8085, opens the PS5 browser, closes cleanly, and ships the bundled `volbridge.elf` for loader-port-9021 launch. Installed from `/data/homebrew/PPSA91085`, registered and launched via ps5upload; update by replacing/extracting the app folder verified | Launcher install/launch/existing-bridge/browser/close tested on console; cold-start bundled-helper send to port 9021 and store review pending |
| Build | Ubuntu 24.04 Docker builder image, PS5 Payload SDK v0.50, clang/lld 18; 2.0 modular `common`/`host`/`watcher`/`web` layout with generated embedded web assets; native `PPSA91085.zip` build with clean-room runtime; host tests for pad logic, pending sends, shared button table, settings/config/PIN-hash/discovery helpers, discovery/profile match rules, discovery HTTP socket framing/timeouts, tile planning and JSON escaping, profile parsing/store, output registry, custom-profile HTTP, MusicCast/Sonos mock HTTP, settings-server output API with injectable `SettingsBackend`; Node JS syntax/behavior tests against `web/` assets; clang-format check; shellcheck; mock installer tests | Tested |

## What should work on other hardware (but is untested)

| Area | Expectation | Why it is untested / caveats |
| --- | --- | --- |
| WiiM Amp, WiiM Amp Ultra, WiiM Ultra, WiiM Pro, WiiM Mini | Should work if the device answers the same `httpapi.asp` commands over **HTTPS** with a self-signed certificate, or over plain **HTTP** when `wiim_scheme=http` is selected | Only the Amp Pro was available. Plain HTTP (`wiim_scheme=http`) is implemented but untested on a real non-HTTPS device; devices with a different API still will not work. |
| Other Linkplay-based amplifiers (Audio Pro, Arylic, etc.) | May work if they expose the same local API | The `wiim` built-in is generalized as WiiM/Linkplay and discovery matches `Linkplay`/`WiiM` in the UPnP description; the HTTP commands are shared on many Linkplay devices but not guaranteed. |
| Yamaha MusicCast | The `musiccast` built-in targets the local YXC HTTP API on port 80 and maps the device volume range from `/system/getFeatures` to 0–100 | Covered by host mock-server tests only; not tested on a real MusicCast device. YXC firmware differences may need follow-up fixes. |
| Sonos | The `sonos` built-in targets local UPnP RenderingControl SOAP on port 1400 (`GetVolume`, `SetVolume`, `GetMute`, `SetMute`) | Covered by host mock-server tests only; not tested on real Sonos hardware. Group/room topology is not managed; it controls the player at the configured IP. |
| Custom HTTP amps | Any device with simple HTTP(S) status and volume/mute endpoints can be described by a JSON profile in `/data/ps5vol/outputs/` | Schema is strict (bounded templates/headers, fixed HTTP methods, JSON or POSIX regex status parsing); complex protocols need a compiled adapter. Verified against a real WiiM with a custom HTTPS profile and host mock HTTP servers. |
| DualSense Edge | Standard buttons/sticks should work | Edge back paddles and Fn buttons are not exposed through `GamePad.GetData`; they cannot be bound. |
| DualShock 4, third-party controllers | Standard buttons/sticks may work through the same `GamePad.GetData` API | Not tested; capture only listens to controller index 0. |
| PS5 firmware 13.60 native app | Launcher tested on console; bundled helper launch on a cold boot with the existing payload stopped/rebooted still needs a hardware report | The app sends `volbridge.elf` to the local ELF loader on port 9021 and waits for port 8085; both paths were validated against the running bridge and are shared with other store apps (Signal Companion/Prospero Disk patterns). |
| PS5 firmware 13.xx other than 13.60 | May work | The watcher relies on `GamePad.GetData` in `SceShellUI`, and the tile uses `sceAppInstUtilAppInstallAll` when `InstallTitleDir` is absent. Both can differ by firmware. |
| PS5 firmware 11.xx–12.xx | Unknown | Requires a compatible kstuff/loader; ShellUI hook and app-installer behavior may differ. |
| PS5 Pro | Unknown | Not tested. |

## Not supported

| Request | Current status |
| --- | --- |
| PS4 | Not supported (different system UI and pad path). |
| TVs controlled directly | Not supported. TVs follow the amp over eARC/CEC; there is no HDMI-CEC or TV IP control backend. |
| Arbitrary native plugins / dynamic `.so` outputs | Not supported. Extension is either declarative HTTP profiles or compiled built-in adapters. |
| Home Assistant / generic webhook | Not built in as a discovery/service integration; a custom HTTP profile can call a local webhook/device endpoint if its API fits the template schema. |
| Native TV volume overlay on every TV | Not guaranteed. The WiiM always changes volume; whether the TV shows its own volume bar depends on the TV mirroring WiiM/CEC volume state. There is no custom PS5 HUD in this project. |
| Suppressing the controller gesture from games | Not implemented. The watcher is read-only; games still receive the modifier/axis input. |
| Windows/macOS native build scripts | Only the Docker build is provided; WSL2/Docker Desktop should work but is untested. |

## Reporting a working configuration

If you try another PS5 firmware, WiiM model, or controller, useful details are:

- PS5 model and exact system software version
- Jailbreak / loader used (for example kstuff-lite + Payload Manager + elfldr)
- WiiM or Linkplay model and firmware version
- TV/audio connection (eARC/CEC, optical, etc.)
- Controller model
- Relevant lines from the settings page **Diagnostics** card (redact IPs/SSIDs first)

Open an issue on the GitHub repository with those details so this table can be
updated.
