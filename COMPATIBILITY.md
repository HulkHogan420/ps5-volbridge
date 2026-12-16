# Compatibility

This project touches shell internals and Sony's app installer, so the honest
answer is: **one configuration is tested, and everything else is untested until
someone reports it**. This page records what was actually verified on hardware.

Tested with **v1.2.0 / v1.3.0** and the **v1.4.0** host/API unless noted otherwise. The v1.4.0 watcher change shares the controller button table but keeps the same UDP protocol; the running v1.3.0 watcher stayed loaded during host/API testing, so the embedded v1.4.0 watcher itself awaits a reboot on hardware.

## Verified configuration

| Part | Details | Status |
| --- | --- | --- |
| Console | PS5 on system software **13.60** (`r229358/releases/13.60`) | Tested |
| Jailbreak / loader | kstuff-lite, Payload Manager, elfldr (ps5upload's helper used during development) | Tested |
| Audio device | **WiiM Amp Pro**, firmware `Linkplay.5.2.834734` (`project=WiiM_AMP`), HTTPS-only local API on port 443 with a self-signed certificate | Tested |
| Discovery | SSDP MediaRenderer + UPnP description; reports name, model, manufacturer and UUID | Tested on the same LAN |
| TV / audio path | Hisense TV + eARC/CEC to the WiiM; the TV's native volume overlay follows the WiiM's volume changes | Tested |
| Controller | Standard DualSense (wireless) — buttons, sticks, press-to-bind capture, double-tap mute | Tested |
| Settings page | HTTP API and embedded JavaScript exercised from a LAN client (`curl` + syntax checks); v1.4.0 optional PIN gate (`X-PS5Vol-Pin`, 401s, set/change/clear) and same-origin `Origin`/`Referer` POST checks (403 cross-origin, curl without headers allowed); uses standard `fetch`/`URLSearchParams` and should work in any current browser | Server/API tested; browser-by-browser matrix untested |
| Installer | `install.sh` install (release download with SHA-256 check and `--file`) and `--uninstall` tested against ps5upload engine + Payload Manager; autoload and stored payload restored afterwards | Tested |
| Build | Ubuntu 24.04 Docker builder image, PS5 Payload SDK v0.50, clang/lld 18; host tests for pad logic and shared button table | Tested |

## What should work on other hardware (but is untested)

| Area | Expectation | Why it is untested / caveats |
| --- | --- | --- |
| WiiM Amp, WiiM Amp Ultra, WiiM Ultra, WiiM Pro, WiiM Mini | Should work if the device answers the same `httpapi.asp` commands over **HTTPS** with a self-signed certificate | Only the Amp Pro was available. Devices/firmware that only expose plain HTTP or a different API will not work with the current hard-coded `https://` URL. |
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
