# Compatibility

This project touches shell internals and Sony's app installer, so the honest
answer is: **one configuration is tested, and everything else is untested until
someone reports it**. This page records what was actually verified on hardware.

Tested with **v1.2.0 / v1.3.0**, the **v1.4.0 / v1.5.0** host/API, the **v1.6.0 through v1.6.11** host/API, and the **v2.0.0** modular refactor unless noted otherwise. The watcher shares the controller button table and UDP protocol across these versions and was reloaded after a SceShellUI restart during testing; the v1.6.3–v2.0.0 lock-free/lazy-timestamp hook fast path, capture-gated raw streaming, forced capture-start snapshot, raw session-ID tagging, fallback reset, socket send recovery, transient `EAGAIN` pending retry, and extracted pending/control helpers are host-tested; reboot or reload SceShellUI on console to exercise the latest embedded watcher build. **v2.0.0 implements the modular layout in [`ROADMAP_2.0.md`](ROADMAP_2.0.md); v1.6.11 remains the final 1.x baseline.**

## Verified configuration

| Part | Details | Status |
| --- | --- | --- |
| Console | PS5 on system software **13.60** (`r229358/releases/13.60`) | Tested |
| Jailbreak / loader | kstuff-lite, Payload Manager, elfldr (ps5upload's helper used during development) | Tested |
| Audio device | **WiiM Amp Pro**, firmware `Linkplay.5.2.834734` (`project=WiiM_AMP`), HTTPS-only local API on port 443 with a self-signed certificate | Tested |
| Discovery | SSDP MediaRenderer + UPnP description; reports name, model, manufacturer and UUID | Tested on the same LAN |
| TV / audio path | Hisense TV + eARC/CEC to the WiiM; the TV's native volume overlay follows the WiiM's volume changes | Tested |
| Controller | Standard DualSense (wireless) — buttons, sticks, press-to-bind capture, double-tap mute | Tested |
| Settings page | HTTP API and embedded JavaScript exercised from a LAN client (`curl`, Node syntax/behavior tests, and host-compiled HTTP integration tests); optional PIN gate (`X-PS5Vol-Pin`, 401s, set/change/clear, 15 s per-IP lockout after 5 wrong PINs), salted PBKDF2-HMAC-SHA256 PIN storage with legacy plaintext migration and verified-PIN cache (v1.6.10–v1.6.11), Host allow-list (403 for arbitrary hostnames), same-origin `Origin`/`Referer`/`Sec-Fetch-Site` POST checks, duplicate header/NUL rejection, 5 s total request deadline (HTTP 408 verified on console), security headers, serialized config saves preserving comments/unknown keys across >3 KiB configs (verified on console), unified 16 KiB config parser, listener poll/recreate after idle/error (v1.6.2 verified after idle renewal), in-flight polling guards/visibility pause, cached HTML/status/config snapshot and stale-response/capture-session guards (v1.6.3–v1.6.4), watcher/tile/last-event/last-error diagnostics, D-pad conflict validation, `wiim_scheme` selector and quick volume test endpoint; uses standard `fetch`/`URLSearchParams` and should work in any current browser | Server/API tested; browser-by-browser matrix untested |
| Network recovery | Changed `wiim_ip` to an unreachable test address and back without restarting the payload; the worker reconnected and resynced (v1.5.0 reconnect fix). Switched `wiim_scheme` to `http` (expected failure, error recorded) and back to `https` with automatic resync in v1.6.0; reloaded a >3 KiB config with managed keys after padding comments in v1.6.1. Config save kept mode `0600` and the running watcher still picked up control changes after `/data/ps5vol` was set to `0755` | Tested |
| Installer | `install.sh` install (release download with SHA-256 check and `--file`) and `--uninstall` tested against ps5upload engine + Payload Manager; autoload and stored payload restored afterwards; mock-engine tests cover proxy bypass, idempotency, disabled-autoload preservation, release downloads, fail-closed/mismatch/missing checksum paths (`--allow-unverified`) and --uninstall --purge success/retry reporting (v1.6.10) | Tested (purge delete route mock-tested) |
| Build | Ubuntu 24.04 Docker builder image, PS5 Payload SDK v0.50, clang/lld 18; 2.0 modular `common`/`host`/`watcher`/`web` layout with generated embedded web assets; host tests for pad logic, pending sends, shared button table, settings/config/PIN-hash/discovery helpers, discovery HTTP socket framing/timeouts, tile planning and JSON escaping; host-compiled settings-server HTTP integration suite with injectable `SettingsBackend` (including startup PIN migration); Node JS syntax/behavior tests against `web/` assets; clang-format check; shellcheck; mock installer tests | Tested |

## What should work on other hardware (but is untested)

| Area | Expectation | Why it is untested / caveats |
| --- | --- | --- |
| WiiM Amp, WiiM Amp Ultra, WiiM Ultra, WiiM Pro, WiiM Mini | Should work if the device answers the same `httpapi.asp` commands over **HTTPS** with a self-signed certificate, or over plain **HTTP** when `wiim_scheme=http` is selected | Only the Amp Pro was available. Plain HTTP (`wiim_scheme=http`) is implemented but untested on a real non-HTTPS device; devices with a different API still will not work. |
| Other Linkplay-based amplifiers (Audio Pro, Arylic, etc.) | May work if they expose the same local API | Discovery matches `Linkplay`/`WiiM` in the UPnP description; the HTTP commands are shared on many Linkplay devices but not guaranteed. |
| DualSense Edge | Standard buttons/sticks should work | Edge back paddles and Fn buttons are not exposed through `GamePad.GetData`; they cannot be bound. |
| DualShock 4, third-party controllers | Standard buttons/sticks may work through the same `GamePad.GetData` API | Not tested; capture only listens to controller index 0. |
| PS5 firmware 13.xx other than 13.60 | May work | The watcher relies on `GamePad.GetData` in `SceShellUI`, and the tile uses `sceAppInstUtilAppInstallAll` when `InstallTitleDir` is absent. Both can differ by firmware. |
| PS5 firmware 11.xx–12.xx | Unknown | Requires a compatible kstuff/loader; ShellUI hook and app-installer behavior may differ. |
| PS5 Pro | Unknown | Not tested. |

## Not supported

| Request | Current status |
| --- | --- |
| PS4 | Not supported (different system UI and pad path). |
| Sonos, AV receivers, TVs controlled directly | Not supported. The backend is the WiiM/Linkplay HTTP API. |
| Home Assistant / generic webhook | Not built in. |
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
