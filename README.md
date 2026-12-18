<div align="center">
  <img src="docs/assets/social-preview.png" alt="PS5 Volume Bridge — control your TV volume from a DualSense with 17 built-in output adapters" width="860">
  <h1>PS5 Volume Bridge</h1>
  <p><strong>Control your TV volume from a DualSense on a jailbroken PS5.</strong><br>
  17 built-in output adapters · amps · AV receivers · smart TVs · Cast · Home Assistant · custom HTTP profiles<br>
  No phone, no PC, no cloud account needed while you play.</p>
  <p>
    <a href="https://github.com/HulkHogan420/ps5-volbridge/releases/latest"><img src="https://img.shields.io/github/v/release/HulkHogan420/ps5-volbridge?style=for-the-badge&logo=github&color=4f9cf9" alt="Latest release"></a>
    <a href="https://github.com/HulkHogan420/ps5-volbridge/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/HulkHogan420/ps5-volbridge/build.yml?branch=main&style=for-the-badge&logo=githubactions&logoColor=white" alt="Build status"></a>
    <img src="https://img.shields.io/badge/PS5-13.60%20tested-003791?style=for-the-badge&logo=playstation&logoColor=white" alt="PS5 13.60 tested">
    <img src="https://img.shields.io/badge/license-GPL--3.0-2ecc71?style=for-the-badge" alt="License GPL-3.0">
  </p>
  <p>
    <a href="https://github.com/HulkHogan420/ps5-volbridge/releases/latest/download/PPSA91085.zip"><img src="https://img.shields.io/badge/Download-PPSA91085.zip-4f9cf9?style=for-the-badge" alt="Download PPSA91085.zip"></a>
    <a href="https://github.com/darkxex/ps5-homebrew-catalog/pull/1861"><img src="https://img.shields.io/badge/ProsperoStore-listing%20in%20review-8957e5?style=for-the-badge" alt="ProsperoStore listing in review"></a>
    <img src="https://img.shields.io/badge/RecompStore-submission%20ready-555555?style=for-the-badge" alt="RecompStore submission ready">
  </p>
</div>

`volbridge.elf` runs in the background on a jailbroken PS5, watches controller gestures in the system UI, and sends volume/mute/relative-key commands over your local network to the selected output backend. The **native PS5 app** (`PPSA91085`, `PPSA91085.zip`) puts PS5 Volume Bridge on the home screen: open it to start the bundled helper and open the settings page in the PS5 browser, or use the store of your choice. Built-ins cover **amplifiers and streamers** (WiiM/Linkplay, Yamaha MusicCast, Sonos, BluOS/Bluesound/NAD, generic UPnP/DLNA), **AV receivers** (Denon/Marantz, HEOS, Onkyo/Pioneer/Integra), **smart TVs** (Roku TV, Sony Bravia, Philips JointSpace, Vizio SmartCast, Panasonic VIERA, LG webOS, Samsung Tizen), **Google Cast / Android TV** devices, and **Home Assistant REST** media players — plus user-defined **custom HTTP profiles**. In an eARC/CEC setup the amplifier attenuates the audio and the TV's native volume overlay follows it. A built-in settings page, the native app and the **PS5 Volume Bridge** tile in the Media tab let you manage everything from a phone, PC, or the console itself, including per-output credentials and TV pairing.

> Tested on PS5 system software **13.60** with a **WiiM Amp Pro** on firmware `Linkplay.5.2.834734`; custom HTTP profiles and enriched discovery were also verified on the console. The native launcher was verified on console for installation/launch, existing-bridge detection, browser opening and clean exit. All additional built-in adapters are covered by host mock HTTP/TCP/WebSocket/Cast tests and are waiting for real-hardware reports — see [`COMPATIBILITY.md`](COMPATIBILITY.md).
>
> This is homebrew for a jailbroken console. It is not affiliated with Sony Interactive Entertainment or WiiM / Linkplay. Use at your own risk.

## Why it's nice

| | |
| --- | --- |
| 🎮 **Controller-first** | Hold `R3` + stick to change volume, double-tap `R3` to mute. Rebind any button or chord, choose right stick, left stick or D-pad, and keep playing. |
| 🔊 **17 built-in outputs** | One payload for WiiM/Linkplay, MusicCast, Sonos, BluOS, Denon/Marantz, HEOS, Onkyo/Pioneer, Roku TV, Bravia, Philips, UPnP, Vizio, Panasonic, LG webOS, Samsung Tizen, Google Cast/Android TV, and Home Assistant. |
| 🧩 **Custom HTTP profiles** | Drop a JSON profile in `/data/ps5vol/outputs/` or build one in the settings UI: JSON/regex status parsers, decimal scaling, multi-step commands, static headers, ratio placeholders and relative keypress mode. |
| 🔐 **Credentials & pairing** | Per-output Setup panel for PSKs/tokens/entity IDs and pairing flows for LG webOS, Samsung Tizen and Vizio SmartCast; secrets stay in a `0600` host file and are never returned by the API. |
| 🔎 **Smart discovery** | SSDP/UPnP finds matching devices by built-in output rules and custom profile `discovery` rules, then fills the IP and selects the output in one click. |
| 📱 **No extra app** | Settings page served from the PS5 itself on port 8085, optionally PIN-protected, with no cloud or external assets. |
| 🧱 **Built for PS5** | Native home-screen app (`PPSA91085`), embedded ShellUI watcher, automatic Media-tab tile (`VOLB00001`), one-command installer, and live config reload instead of rebooting. |

## Screenshots

> Screenshots show the real embedded settings page with demo data.

<p align="center">
  <img src="docs/assets/settings-page.png" alt="Settings page showing output selection and matching discovered devices" width="390">
  <img src="docs/assets/output-setup.png" alt="Built-in Output Setup panel for Vizio SmartCast with saved credentials and TV pairing PIN prompt" width="390">
  <br>
  <em>Pick any of the 17 built-in adapters or a custom profile; save credentials and pair supported TVs from <strong>Setup</strong>.</em>
</p>

<p align="center">
  <img src="docs/assets/discovery-demo.gif" alt="Animated demo: discover matching amps, TVs and speakers, then select a Sonos output" width="420">
  <br>
  <em>Discover matching devices and switch outputs in one click.</em>
</p>

<p align="center">
  <img src="docs/assets/outputs-manager.png" alt="Outputs manager and custom HTTP profile editor" width="390">
  <img src="docs/assets/profile-discovery.png" alt="Custom HTTP profile discovery matching section and save controls" width="390">
  <br>
  <em>Build, test and save custom HTTP profiles without rebuilding the payload.</em>
</p>

## Outputs at a glance

| Output ID | What it talks to | Notes |
| --- | --- | --- |
| `wiim` (default) | WiiM / Linkplay `httpapi.asp` over HTTPS or HTTP | Existing config and behavior unchanged; `wiim_scheme` applies here. |
| `musiccast` | Yamaha MusicCast YXC local API | HTTP/JSON; maps the device volume range to 0–100. |
| `sonos` | Sonos local UPnP RenderingControl SOAP | TCP port 1400; controls the player at the configured IP. |
| `bluos` | Bluesound / NAD BluOS HTTP API | Port 11000 XML status + `/Volume` commands. |
| `denon` | Denon / Marantz AVRs over TCP port 23 | AVR ASCII control protocol; absolute volume + mute. |
| `heos` | Denon / Marantz HEOS speakers and amps | HEOS CLI over TCP port 1255; optional `pid` credential. |
| `onkyo` | Onkyo / Pioneer / Integra eISCP receivers | TCP port 60128 binary-framed protocol. |
| `roku_tv` | Roku TV ECP HTTP | Port 8060; relative volume keys + `query/audio-device` (Roku OS 16.1+). Enable “Control by mobile apps”. |
| `bravia` | Sony Bravia REST JSON-RPC | HTTP `/sony/audio`; set `psk` in Setup if IP control uses a pre-shared key. |
| `philips_js` | Philips TV JointSpace JSON API | Tries HTTP 1925 and HTTPS 1926; optional `username`/`password` credentials. |
| `upnp` | Generic UPnP/DLNA RenderingControl SOAP | Probes the device description for the RenderingControl control URL. |
| `vizio` | Vizio SmartCast HTTPS API | HTTPS port 7345/9000; pair from Setup to store `auth_token`; relative volume keys. |
| `panasonic` | Panasonic VIERA classic NRC/DMR SOAP | HTTP port 55000; classic non-encrypted models. |
| `lg_webos` | LG webOS TV SSAP WebSocket | Pair from Setup to store `client_key`; `ws://:3000` or `wss://:3001`. |
| `samsung` | Samsung Tizen TV WebSocket remote | Pair from Setup to store `token`; `ws://:8001` or `wss://:8002`; relative keys. |
| `cast` | Google Cast receiver volume (Chromecast / Google TV / Android TV) | TLS port 8009 + Cast protobuf; set the device’s volume control to Cast/HDMI-CEC as needed. |
| `homeassistant` | Home Assistant REST media_player entity | Set `entity_id` and a long-lived `token` in Setup; bridges other HA-supported devices. |
| `custom:<id>` | Any simple HTTP(S) status/control API | Declarative JSON profile in `/data/ps5vol/outputs/<id>.json`; supports JSON/regex status, float `scale`, `mode: "relative"` keypress commands and `{target_ratio}` placeholders. See [`profiles/README.md`](profiles/README.md). |

Set the active output with `output=...` in `config.ini` or on the settings page. Built-in outputs that need a token, PSK, username/password or pairing show a **Setup** button in the Outputs card; credentials are stored only on the PS5 in `/data/ps5vol/output-credentials.json` (mode `0600`) and the API never returns the stored values. See [`profiles/README.md`](profiles/README.md) and `profiles/examples/` for Kodi, VLC, Home Assistant and Roku TV profile examples.

## Quick start

### With the native PS5 app

1. Download [`PPSA91085.zip`](https://github.com/HulkHogan420/ps5-volbridge/releases/latest/download/PPSA91085.zip), unzip it, and copy `PPSA91085/` to `/data/homebrew/` (or another ShadowMountPlus homebrew folder). Once the store listings go live, it can also be installed from **ProsperoStore** or **RecompStore**.
2. Make sure an **ELF loader on port 9021** is available (etaHEN/elfldr, as required by both stores) and ShadowMountPlus is running.
3. Open **PS5 Volume Bridge** from the home screen. It starts the bundled `volbridge.elf` helper when needed and opens the settings page in the PS5 browser.
4. Pick the output and set the device IP — or click **Discover devices on LAN** — then click **Save & apply**.

### With a payload manager (classic install)

1. Download [`volbridge.elf` and `SHA256SUMS`](https://github.com/HulkHogan420/ps5-volbridge/releases/latest) from the latest release.
2. Install through ps5upload's Payload Manager:
   ```bash
   ./install.sh --host <PS5_IP>
   ```
3. Reboot the PS5 and wait about two minutes for the ready notification.
4. Open the **PS5 Volume Bridge** tile in the Media tab (or `http://<PS5-IP>:8085/`), pick the output and set the device IP — or click **Discover devices on LAN**.

Full install, manual install, uninstall and `--purge` instructions are in [Installation](#installation).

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

- whether the selected output is reachable, its current volume (0–100) and mute state, and how recently it synced;
- **Output device** selector (built-in WiiM/Linkplay, Yamaha MusicCast, Sonos, BluOS, Denon/Marantz, HEOS, Onkyo/Pioneer, Roku TV, Sony Bravia, Philips, generic UPnP, Vizio, Panasonic, LG webOS, Samsung Tizen, Google Cast/Android TV, Home Assistant, or a user-defined custom HTTP profile), plus an **Outputs** section to create, test, edit and delete custom HTTP profiles, save per-output credentials/PSKs and run TV pairing without rebuilding the payload;
- **Amplifier / device IP address** and **WiiM connection protocol** (`HTTPS` default, or `HTTP` for some other Linkplay devices, for the built-in WiiM output), with **Discover devices on LAN** (SSDP/UPnP discovery that lists devices matching built-in rules or custom-profile `discovery` rules with name, model, IP and matched outputs; click a result to fill the IP and select the matching output) and **Test connection** (saves the current settings, then reports whether the selected output answers);
- **volume step (1–20)**;
- **Volume modifier** press-to-bind: click the field, press a button or chord on the DualSense, release to confirm; the page shows what is currently held and then the captured combination;
- **Volume axis** dropdown;
- a quick reminder of the controller gestures;
- **Vol − / Vol + / Mute** quick test buttons that send the same volume/mute commands as the controller;
- **Change settings PIN (optional)**, **Remove PIN protection**, and the current PIN protection state;
- **Diagnostics**: installed version, watcher online/offline state (PID and injection failure count/stopped flag), Media-tile status and last tile error, last controller event, last output worker error, **Show logs** / **Refresh logs** for the host log, watcher log and crash log (last 8 KiB of each). Logs contain local IP addresses; redact them before sharing publicly.

For press-to-bind, the ShellUI watcher streams raw primary-controller button snapshots to the host over loopback, so the settings page can capture any readable button or chord without extra software. Capturing a binding does not apply it until you click **Save & apply**. Capture stops with a message after 10 seconds, and the page warns instead of listening when the watcher is offline.

Saving validates the values, atomically writes `/data/ps5vol/config.ini` (preserving comments, blank lines and unknown keys/values; saved with mode `0600`), and applies them live (no reboot or payload restart):

- the output worker picks up a new IP, output or step within a fraction of a second; a changed IP reconnects automatically;
- the ShellUI watcher re-reads the control settings about once a second and switches gestures immediately without reloading the hook.

If the configured output is not reachable at a new address, the status card shows "Not reachable yet" while the worker keeps retrying.

The page is served from the PS5 itself, has no external resources, and works offline on your LAN.

### Settings PIN and request security

- **Optional settings PIN.** Set a PIN on the page or with `settings_pin=...` in `config.ini` (4–64 visible ASCII characters, no spaces). When a PIN is set, every `/api/*` request needs it in the `X-PS5Vol-Pin` header (GET `/api/logs` stays reachable if `config.ini` cannot be read, so diagnostics can still be viewed while repairing it); the HTML page itself stays readable so it can show an unlock card. The PIN is sent in plain HTTP headers on your LAN; saves from the page store only a salted PBKDF2-HMAC-SHA256 hash (`settings_pin_hash=...`) in `config.ini` (mode `0600`), and legacy plaintext `settings_pin=...` entries are read and migrated automatically. It is not a PS5 login. Leave it unset to keep the old open behaviour. Clear it on the page with **Remove PIN protection** + **Save & apply** (or `clear_pin=1` via curl with the current PIN header). The API never returns the PIN, only `pin_set` in `/api/config`. After 5 wrong supplied PINs from one source IP, `/api/*` returns HTTP 429 for 15 seconds; background page polls without a PIN do not count towards that limit.
- **Host check and CSRF check.** Requests must use an allowed `Host` header: an IPv4 literal (for example `http://<PS5-IP>:8085/`) or `localhost`. Arbitrary DNS hostnames are refused with HTTP 403, which blocks browser DNS-rebinding attempts; use the PS5's IP address or the Media-tab tile, not a custom hostname. A `POST` whose `Origin` or `Referer` header is present must also match `http://<Host>`, and `Sec-Fetch-Site: cross-site` is refused. Clients that send no `Origin`/`Referer` (for example `curl`) remain allowed. Responses include `X-Frame-Options: DENY`, `Referrer-Policy: no-referrer` and a restrictive Content-Security-Policy. Each request has a 5-second total deadline (returns HTTP 408) so slow/incomplete connections cannot hold the four client slots. Keep the PS5 on a trusted network and do not expose port 8085 to the internet.

## How it works

```mermaid
flowchart LR
  DS["🎮 DualSense"] --> W["SceShellUI watcher<br/>vol_shellui.elf"]
  W -->|"UDP loopback<br/>events + raw capture"| H["Host<br/>volbridge.elf"]
  H --> O{"Output registry"}
  O --> AMP["Amps & receivers<br/>WiiM/Linkplay · MusicCast · Sonos · BluOS<br/>Denon/Marantz · HEOS · Onkyo/Pioneer · UPnP"]
  O --> TVDEV["TVs & boxes<br/>Roku TV · Bravia · Philips · Vizio · Panasonic<br/>LG webOS · Samsung Tizen · Google Cast"]
  O --> CP["Custom HTTP profiles<br/>/data/ps5vol/outputs/*.json"]
  O --> HA["Home Assistant REST"]
  AMP -->|"eARC / CEC"| TV["📺 TV volume overlay"]
  TVDEV --> TV
  CP --> TV
  HA --> TV
  H <--> WEB["Settings page<br/>http://PS5-IP:8085/"]
  H --> TILE["Media tab tile<br/>VOLB00001"]
```

```text
DualSense
   │  modifier + volume axis, double-tap modifier
   ▼
SceShellUI watcher (vol_shellui.elf, injected by the host)
   │  UDP 127.0.0.1:39032  ('U' = positive axis Y / down, 'D' = negative axis Y / up, 'M' = mute)
   ▼
volbridge.elf host  ──HTTP(S)──►  selected output backend (WiiM/Linkplay, MusicCast, Sonos, custom profile)
   │                                     │
   │                                     └── eARC/CEC ──► TV shows its native volume overlay
   └── keeps the watcher attached across ShellUI restarts and rest mode
```

- **Watcher:** hooks `GamePad.GetData` inside `SceShellUI` (the same read-only shortcut technique used by shell overlays), reads `control_modifier` / `control_axis` from the config about once a second, tracks the configured gesture, and sends one-byte UDP events to the host. Controls are read from a lock-free snapshot, idle frames skip clock reads, and press-to-bind raw snapshots stream only while the settings page arms a capture. It draws nothing and does not consume or alter game input.
- **Host:** reads `/data/ps5vol/config.ini`, listens for watcher events on loopback, syncs the selected output's current volume/mute state every second and sends the backend-specific volume/mute commands. Built-in WiiM/Linkplay uses `setPlayerCmd:vol:<n>` / `setPlayerCmd:mute:<n>`; custom profiles run their declarative HTTP templates. The shared `libSceHttp` transport accepts self-signed HTTPS certificates, supports `http` or `https` for the WiiM output via `wiim_scheme`, uses 2 s resolve/connect/send/receive timeouts, tracks the last event/error for Diagnostics, and automatically reopens/reconnects after an error, outage or endpoint change.
- **Settings server:** a small HTTP server inside the same host process listens on TCP 8085, serves the embedded settings page, returns a live status snapshot from the worker plus watcher/tile status and diagnostics, exposes version/log tails, runs SSDP discovery on request, handles the quick volume test endpoint, and serializes atomically-written config changes (preserving unknown keys/comments) before requesting a live reload.
- **Discovery:** `GET /api/discover` sends SSDP `M-SEARCH` requests for UPnP MediaRenderer devices on UDP 239.255.255.250:1900, fetches each responder's `description.xml` over plain HTTP (bounded total time, LAN IPv4 only), and matches devices against built-in output rules (WiiM/Linkplay, Yamaha MusicCast, Sonos) plus custom profile `discovery` rules (case-insensitive substrings, AND across configured manufacturer/model/name categories, OR within each list). Each result includes IP, name, model, manufacturer, UUID, model/serial/device-type metadata and a `matches` array with matching output IDs/names; unmatched devices are omitted. Discovery is serialized, cached for 4 seconds, and invalidated when output profiles reload. It uses separate short-lived sockets from the worker's HTTP(S) path.
- **Outputs API:** `GET /api/outputs` lists built-in and custom outputs plus the active ID (with `credential_keys`, `supports_pairing` and `auth_set`); `GET /api/outputs/{id}` returns a custom profile's descriptor/raw JSON (built-ins return `raw: null`); `POST /api/outputs/test` probes a custom profile against an IP (status sync only, no changes); `POST /api/outputs/{id}` validates and atomically saves a custom profile JSON body and reloads the registry; `DELETE /api/outputs/{id}` deletes an inactive custom profile. Built-in credentials use `POST /api/outputs/{id}/auth` (merge fields; empty string removes) and `DELETE /api/outputs/{id}/auth`; TV pairing uses `POST /api/outputs/{id}/pair` with `{ip, pin}` (omitting/empty `pin` can return `{need_pin:true}` for TVs that show a PIN, then retry with the PIN). `{id}` accepts any registered built-in ID, `custom:<profile-id>` or a bare profile ID for custom outputs. Deletion returns HTTP 409 while that output is active. Credential values are stored in `/data/ps5vol/output-credentials.json` (mode `0600`) and are never returned by the API. All routes follow the same PIN and same-origin checks as the rest of `/api/*`.
- **Connection test:** the settings page's **Test connection** button saves the current form values (same validation as Save & apply), then polls the worker snapshot for up to six seconds until the configured IP reports a live output sync (also matching the WiiM HTTP/HTTPS scheme for the built-in WiiM output), or reports that it did not answer.
- **Media-tab shortcut:** the host registers a small app tile (`VOLB00001`, title "PS5 Volume Bridge") whose `deeplinkUri` opens `http://127.0.0.1:8085/` in the PS5 browser. It stages the tile files under `/data/ps5vol/tile/VOLB00001/`, bind-mounts them at `/system_ex/app/VOLB00001`, and registers the title through Sony's `libSceAppInstUtil` (the same approach used by ps5upload's web UI tile). The nullfs bind is re-established automatically on later boots. Tile status checks both the marker file and the staged title artifacts, so removing the tile on the home screen is detected and the next payload start registers it again.
- **Ready toast:** the host poll loop sends one PS5 notification (`[PS5 Volume Bridge] Ready - volume controls are active.`) when both conditions are true: the watcher marker matches the live `SceShellUI` PID, and the active output worker reports a live synced connection. It does not wait for the tile registration, and it will not claim readiness if the selected output is still unreachable.
- **No custom HUD:** the bridge does not draw on screen. In the tested eARC/CEC setup the TV shows its own volume bar when the amplifier changes volume. If your TV does not mirror amplifier volume changes, volume still works but there is no overlay.

## Requirements

- A jailbroken PS5 with a working payload loader and kernel patch environment. Tested with **kstuff-lite**, **Payload Manager**, and **elfldr** on firmware 13.60.
- A **WiiM Amp Pro** (or compatible Linkplay/WiiM device) on the same LAN, with a stable IPv4 address and its local HTTPS API reachable from the PS5. Port 80 is not required; the tested firmware answers only on HTTPS port 443. Optional alternatives are a Yamaha MusicCast device with the local YXC API (HTTP port 80), a Sonos player with local UPnP on TCP port 1400, or any device covered by a custom HTTP profile.
- The PS5 can reach the selected output directly on the LAN (no guest-network isolation between them). SSDP multicast (UDP 1900) and the device's UPnP description port (usually 49152 or 1400) are needed for automatic discovery; if multicast is blocked, enter the device IP manually.
- A phone, tablet or PC with a current browser for the settings page (optional: the Media-tab tile opens it on the PS5 itself). The page is plain HTTP on port 8085 with an optional settings PIN.
- Optional: HDMI-CEC/eARC routing from TV to WiiM if you want the TV's native volume overlay. This is independent of the settings/diagnostics features.

## Installation

### Native PS5 app / stores

The native title `PPSA91085` is the recommended clean install for new users. It is a small launcher that carries `volbridge.elf` inside the app folder, sends it to the local ELF loader on `127.0.0.1:9021` if the bridge is not running, waits for the settings server on port `8085`, then opens `http://127.0.0.1:8085/` in the PS5 browser. The app itself stores nothing; settings, logs, profiles and credentials stay in `/data/ps5vol`, outside the replaceable app folder, so updates preserve them.

- **ProsperoStore:** the `PPSA91085` listing is submitted to the community catalog and is in review at [darkxex/ps5-homebrew-catalog#1861](https://github.com/darkxex/ps5-homebrew-catalog/pull/1861). It appears in the store once a maintainer merges the record; until then use the release zip below.
- **RecompStore:** the submission is prepared in [`native/recompstore_submission.md`](native/recompstore_submission.md) and is sent from the repository owner's developer account. Until the page is live, use the release zip below.
- **Manual store-style install:** download `PPSA91085.zip` from the release, unzip it so the folder is `/data/homebrew/PPSA91085/` with `eboot.bin` and `sce_sys/` inside, and let ShadowMountPlus scan it. If the console reports `CE-107750-0`, set the folder and its files to `0777`.
- **Requirements:** a jailbroken PS5 with an ELF loader on port `9021` (etaHEN or elfldr), ShadowMountPlus, and internet access on the console only if you use a store. Open the app once after each console reboot; the helper stays active until the next reboot.
- **Updating:** update through the store, or replace `PPSA91085/` with the folder from the new release. `contentVersion` is raised in `native/sce_sys/param.json` and `param.json` keeps the same title ID, concept and content IDs so stores see updates.
- **Why it is safe:** the app is open source GPL-3.0, ships its own clean-room runtime module, contains no copyrighted console data, and only talks to loopback (`127.0.0.1:9021` and `127.0.0.1:8085`). The payload helper it starts is the same `volbridge.elf` documented below.

The store catalogs and review policy require native PS5 titles (title ID, `eboot.bin`, `sce_sys/param.json`, `.zip` release asset), so `PPSA91085.zip` is built alongside the payload release assets. See [`native/README.md`](native/README.md) for the launcher source layout, title ID, build, and submission details.

### One-command install (ps5upload engine)

If you already run the [ps5upload](https://github.com/phantomptr/ps5upload) engine on a computer on the same LAN, the installer downloads the latest release, verifies its checksum, uploads it into Payload Manager as `local/volbridge`, and adds it to the boot autoload list:

```bash
./install.sh --host <PS5_IP>
```

- Requirements on the computer running the script: `python3`, the ps5upload engine reachable at `http://127.0.0.1:19113`, and `curl` plus `sha256sum`/`shasum` when downloading a release (`--file` needs neither `curl` nor the checksum tools). Calls to the local engine bypass any `HTTP_PROXY`/`HTTPS_PROXY` environment settings.
- Options: `--engine <url>` (or `PS5UPLOAD_URL`), `--version <tag>` (for example `v2.3.0`; default latest), `--file <path>` (install a local `volbridge.elf` instead of downloading), `--allow-unverified` (skip release SHA-256 verification; not recommended), `--uninstall [--purge]`, `--host` or `PS5_HOST`.
- Downloading a release now fails closed if `SHA256SUMS` or a SHA-256 tool is missing or the checksum does not match; `--allow-unverified` is required for old/custom releases without checksums.
- The script requires Payload Manager to be running on the PS5. It preserves your existing autoload entries and pauses, appends `local/volbridge` only if missing, and does not enable autoload if you had disabled it (it prints a note instead).
- After it finishes, reboot the PS5 and wait about two minutes for the ready notification, then configure the selected output on the settings page (use **Discover devices on LAN**).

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

### Multi-output architecture

`v2.0.0` completed the modular refactor described in
[`ROADMAP_2.0.md`](ROADMAP_2.0.md): shared pure helpers in `common/`, host
services in `host/`, watcher code in `watcher/`, and build-embedded web assets
in `web/`. `v2.1.0` added the output abstraction (`host/outputs/`), built-in
WiiM/Linkplay, MusicCast and Sonos adapters, declarative custom HTTP profiles,
the outputs API/UI and rule-based discovery. `v2.2.0` adds 17 built-in
adapters, credential/pairing UI and API, shared TCP/WebSocket/TLS/Cast
transports and wider profile support while remaining compatible with `v1.x`
config files, API routes, UDP protocol, tile title ID, installer, and release
assets.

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
4. **Configure the output.** Either create `/data/ps5vol/config.ini` now (see [Configuration](#configuration)), or leave it unset and select/enter the output and device IP on the settings page after the first boot.
5. **Reboot the PS5.** After reaching the home screen, wait about **two minutes**. The host deliberately waits for `SceShellUI` to settle before attaching the watcher (this avoids injecting into a still-booting system UI).
6. **Open the settings page** from a phone or PC on the same LAN at `http://<PS5-IP>:8085/` (if you did not create `config.ini` manually, choose the output and set the device IP here and save). You can also launch the **PS5 Volume Bridge** tile in the PS5 Media tab, which opens the same page in the PS5 browser.
   - The tile is registered by the host once the console has settled after boot (about two minutes), then automatically restored on later boots.
7. **Wait for the ready toast.** Once the controller watcher is attached and the selected output worker has connected, the PS5 shows a notification: **`[PS5 Volume Bridge] Ready - volume controls are active.`** It fires once per payload run. If the output is unreachable or not configured yet, it waits until a connection succeeds (for example after saving the IP on the settings page).

After the first successful run, files live under:

```text
/data/ps5vol/config.ini       your settings
/data/ps5vol/volbridge.log    host + output worker log
/data/ps5vol/shellui.log      watcher log
/data/ps5vol/crash.log        host crash log (if any)
```

### Updating

- **Output / device IP / volume step:** change them on the settings page. They are saved to `config.ini` and applied live without restarting or rebooting.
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

# Optional active output backend: wiim (default), musiccast, sonos, or
# custom:<profile-id> for a profile in /data/ps5vol/outputs/.
# output=wiim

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

- **`wiim_ip`** (required) — IPv4 address of the amplifier/device for the selected output (the historical key name is kept for compatibility). There is no built-in default. If it is missing or invalid, the host logs an error and re-reads the file every two seconds until a valid address appears.
- **`wiim_scheme`** (optional, default `https`) — `https` or `http`, used only by the built-in `wiim` output. The tested WiiM Amp Pro answers only over HTTPS; `http` is available for other Linkplay devices that expose plain HTTP on port 80. Custom profiles use their profile's `base.scheme`; MusicCast/Sonos use their own defaults.
- **`output`** (optional, default `wiim`) — active output backend. Built-ins are `wiim`, `musiccast`, `sonos`, `bluos`, `denon`, `heos`, `onkyo`, `roku_tv`, `bravia`, `philips_js`, `upnp`, `vizio`, `panasonic`, `lg_webos`, `samsung`, `cast` and `homeassistant` (see [Outputs at a glance](#outputs-at-a-glance)); use `custom:<profile-id>` for a JSON profile in `/data/ps5vol/outputs/<profile-id>.json`. Custom profiles are managed from the settings page; see [`profiles/README.md`](profiles/README.md). Custom outputs use their profile's `base.scheme`; `wiim_scheme` applies only to the built-in WiiM output. Other built-ins use their own default schemes/ports. Per-output credentials and pairing tokens are stored separately in `/data/ps5vol/output-credentials.json` (mode `0600`) via the settings page's **Setup** panel.
- **`volume_step`** (optional, default `1`) — integer from 1 to 20. `step` is accepted as an alias.
- **`control_modifier`** (optional, default `r3`) — 1–4 button ids joined with `+`, held while moving the volume axis. Double-tapping this modifier with the axis centred toggles mute. Legacy single-button aliases `l1_r1`, `l1r1` and `touch_pad` are accepted.
- **`control_axis`** (optional, default `right_y`) — vertical control read while the modifier is held: right stick, left stick, or D-pad up/down. `right`, `left` and `d-pad` aliases are accepted.
- **`settings_pin`** (optional, default unset) — 4–64 visible ASCII characters with no spaces (use at least 6 for better security). When set, `/api/*` requests (including `/api/config`, `/api/volume`, `/api/discover` and `/api/learn`) must send `X-PS5Vol-Pin: <pin>`; GET `/api/logs` stays reachable if `config.ini` cannot be read so diagnostics remain available while repairing it. The HTML page stays readable and shows an unlock prompt. Saving settings on the page can set, change or clear it (`new_pin=...` / `clear_pin=1` on `POST /api/config`). Saves write a salted PBKDF2-HMAC-SHA256 hash as `settings_pin_hash=...` (mode `0600`), never plaintext; a manually written plaintext `settings_pin=...` is still accepted and is migrated at startup or on the next save. The PIN is still sent unencrypted over LAN HTTP; it is not a PS5 login.
- Changes saved through the settings page are written atomically, preserve comments/unknown keys, and apply immediately: the host worker reloads the selected output, IP/scheme/step, and stored profile changes, and the ShellUI watcher reloads controls within about a second.
- If you edit `config.ini` manually while the payload is already running with a valid config, the host needs a restart (or reboot) to apply IP/step/output changes; control changes are picked up by the watcher automatically. The settings page avoids all of that.
- If the amplifier's LAN address changes, update `wiim_ip` on the settings page — no restart is required. A DHCP reservation for the amplifier is still recommended.

## Building

### Docker (recommended)

Requirements: Docker, network access on the first run.

```bash
./build.sh
```

The script builds a local builder image from [`Dockerfile`](Dockerfile) on first use. The image pins PS5 Payload SDK **v0.50** by SHA-256 and provides clang-18/lld-18, CMake, Ninja, and Python 3.

Outputs:

```text
out/volbridge.elf      host payload (classic install)
out/vol_shellui.elf    watcher, also embedded inside volbridge.elf
out/PPSA91085.zip      native PS5 app folder for ProsperoStore/RecompStore/manual install
```

For the classic payload install, copy `out/volbridge.elf` to the PS5. For a store-style install, use `out/PPSA91085.zip` (it contains the app folder, including the bundled `volbridge.elf`).

**Host tests:** `./test.sh` generates the embedded web header and runs the C++ unit tests (`pad_test`, `button_table_test`, `settings_util_test`, `pin_hash_util_test`, `config_util_test`, `discover_util_test`, `home_tile_plan_test`, `json_util_test`, `pending_send_test`, `output_registry_test`, `profile_parser_test`, `output_credentials_test`), socket-level discovery HTTP tests, custom-profile and profile-upgrade HTTP tests, built-in MusicCast/Sonos HTTP tests, mock HTTP/TCP/WebSocket/Cast tests for BluOS, Denon, HEOS, Onkyo, Roku TV, Bravia, Philips, UPnP, Vizio, Panasonic, LG webOS, Samsung Tizen and Home Assistant, the host compiled `settings_server` HTTP integration test (including startup PIN migration, output API CRUD and credentials/pairing), compile-checks watcher controls and discovery helpers, checks the real `web/` JavaScript/CSS assets with Node, and runs the mock-engine installer tests (`tests/integration/install_test.py`, including release checksum and purge paths). Requirements: `g++`, `python3`, and `node`.

**CI:** [`.github/workflows/build.yml`](.github/workflows/build.yml) runs on pushes, pull requests, tags and manual dispatch. On tags it first checks that `host/version.hpp` matches the tag (for example tag `v2.2.1` must have `kVersion = "2.2.1"`) and that `CHANGELOG.md` has an entry for the tag. It runs `clang-format --dry-run --Werror` on all first-party C++ files, `shellcheck` on the shell scripts, runs `./test.sh` (host tests, JS/e2e checks and installer tests), builds the payload in Docker using the same `Dockerfile`/`build.sh`, writes `out/SHA256SUMS`, and uploads `volbridge.elf`, `vol_shellui.elf` and `SHA256SUMS` as workflow artifacts. On `v*` tags, a `release` job after the build publishes/updates a GitHub Release for the tag with `volbridge.elf` and a host-only `SHA256SUMS` (so `install.sh` can verify downloads). The release title and body come from the matching `CHANGELOG.md` section (see [`RELEASE_NOTES_TEMPLATE.md`](RELEASE_NOTES_TEMPLATE.md)). GitHub Actions are pinned by commit SHA with Dependabot updates configured.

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

- `native/` — native PS5 title `PPSA91085`: launcher source (`src/main.cpp`), `sce_sys/param.json` + icon, clean-room runtime build tooling and `tools/build.sh` that produces `PPSA91085.zip`. Resolves the ELF loader (port 9021), launches the bundled helper and opens the settings page.
- `common/` — shared pure helpers/headers: `button_table.hpp`, `settings_util.hpp`, `config_util.hpp`, `pin_hash_util.hpp`, `raw_capture_util.hpp`, `loopback_protocol.hpp`, `json_util.hpp`, `discovery_util.hpp`.
- `host/` — host payload modules: `main.cpp` (lifecycle/injection/ready toast), `runtime_status.*`, `config_store.*`, `output_credentials.*`, `wiim_client.*`, `ps5_net.*`, `net_bridge.*`, `discover.*`, `home_tile.*`, `settings_server.*` + `default_backend.cpp`, `version.hpp`, embedded icon/ELF sources; `host/outputs/` holds the output backend interface, registry, shared HTTP/TCP/WebSocket/TLS/Cast helpers, 17 built-in adapters and the custom HTTP profile engine.
- `profiles/` — custom output profile schema documentation and `profiles/examples/` JSON profiles.
- `watcher/` — ShellUI hook (`main.cpp`), `controls.*` config polling cache, `pending_send.hpp` bounded pending UDP queues, `vol_watcher.hpp` pure R3/stick gesture logic.
- `web/` — `index.html`, `app.css`, `app.js` source assets; `tools/embed_assets.py` generates the embedded C++ page header at build/test time.
- `assets/volbridge_icon0.png` — tile icon (`tools/make_icon.js` regenerates it).
- `docs/assets/` — README screenshots, animated discovery demo, and social preview image (demo data; no real device addresses).
- `install.sh` — one-command installer/uninstaller using the ps5upload engine and Payload Manager.
- `test.sh` — local host test runner (unit/socket/HTTP integration tests, web asset checks, mock installer test).
- `tests/unit/` — pure header/module tests including gesture logic, button table, settings/config/PIN/discovery helpers, tile planning, JSON escaping and pending-send queues.
- `tests/integration/` — host compiled HTTP server integration tests, discovery socket tests, host stubs, web asset JS tests and mock-engine installer tests.
- `tools/extract_release_notes.py` — extracts release title/body from `CHANGELOG.md` for CI.
- `tools/embed_assets.py` — combines `web/index.html`, `web/app.css` and `web/app.js` into a generated header.
- `config.example.ini` — annotated example configuration, including optional `settings_pin`.
- `CHANGELOG.md` — user-facing release notes; GitHub Releases use the matching section.
- `RELEASE_NOTES_TEMPLATE.md` — guide and template for future changelog/release-note entries.
- `COMPATIBILITY.md` — tested/untested hardware and feature matrix.
- `ROADMAP_2.0.md` — completed 2.0 refactor/module layout and compatibility notes.
- `upstream/source/` — the OnionHEN/fps-monitor-panel support libraries kept from upstream (injection, detours, Mono helpers, etc.); unused overlay/FPS source files were removed in 2.0.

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
ps5vol-net: selected output at 192.168.1.50, volume_step=1
ps5vol-web: settings page on http://<PS5-IP>:8085/
ps5vol-net: listening on UDP 39032
ps5vol-net: HTTP ready for 192.168.1.50 (volume_step=1)
ps5vol-net: initial state vol=25 mute=0 (... ms)
ps5vol: injecting watcher into SceShellUI pid=...
ps5vol: watcher online pid=...
ps5vol: home tile files staged and bound; calling AppInstallAll
ps5vol: home tile VOLB00001 added via AppInstallAll rc=0
ps5vol: ready notification sent (watcher online, output synced)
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
| No volume changes at all | Is `wiim_ip` set correctly for the selected output? Can the PS5 reach the amplifier? Does `volbridge.log` show `initial state` and `watcher online`? Check the selected output and its port/scheme on the settings page. |
| `no valid wiim_ip` in log | Open `http://<PS5-IP>:8085/` and save the device IP, or create `/data/ps5vol/config.ini` with `wiim_ip=<address>`. The worker retries every 2 seconds. |
| Settings page does not open | Check the PS5 is online; use `http://<PS5-IP>:8085/` (HTTP, port 8085). Look for `ps5vol-web: settings page` or bind warnings in `volbridge.log`; make sure port 8085 is not blocked or used by another service. If you installed the native app (`PPSA91085`), make sure an ELF loader is listening on port 9021 and open the app again; its diagnostic log is `/download0/ps5vol-app.log` and launcher lines also appear in the kernel log as `ps5vol-app:`. |
| Saved settings show "Not reachable yet" | The IP is valid but the PS5 cannot reach the WiiM there. Check the address, VLAN/firewall isolation, and WiiM power. |
| Log shows events, but volume does not change | Check `ps5vol-net` warnings for HTTP/SSL errors; confirm the WiiM API is reachable over HTTPS from the LAN. |
| Mute does not trigger | Double-tap the chosen modifier quickly with the axis centred. A tilted tap is treated as a volume gesture and does not count; a triple tap does not mute. |
| New controls don't take effect | Wait about a second and check `shellui.log` for `controls modifier=... axis=...`. The watcher re-reads the config every second and resets any in-progress gesture when controls change. If nothing was logged, confirm the settings page saved successfully (or that `control_modifier` / `control_axis` are valid). |
| Press-to-bind doesn't see a button | Press and release a button/chord with 1–4 readable buttons within 10 seconds. PS and Mute cannot be captured (system-intercepted). Create may open the capture menu. The capture uses the primary controller and needs the watcher online (Diagnostics shows `Watcher: online`); check `volbridge.log` for `listening for raw buttons on UDP 39033` and `watcher online`. |
| PS5 Volume Bridge tile doesn't appear in Media | Wait until the logs show the tile added or re-mounted (about two minutes after boot). Check for `ps5vol: home tile` warnings; if Sony's installer refused, the log shows the return code. Tile status checks the marker and staged title folders; if you deleted the tile on the PS5, reboot or restart the payload so it registers again. If the staged folders are still present while the tile is gone, also remove `/data/ps5vol/tile/registered` and reboot. |
| Tile opens a blank/refused browser page | Open `http://<PS5-IP>:8085/` from another device first to confirm the settings server is up; the tile uses `http://127.0.0.1:8085/` on the console. |
| No "Ready" notification | It is sent once per payload run, only after both `watcher online` and a synced output connection. Check `volbridge.log` for `ready notification sent`; if the selected output is unreachable or not configured, fix that first. |
| Discover devices finds nothing | Discovery uses SSDP multicast on UDP 1900 and fetches each responder's description over HTTP (usually port 49152, or 1400/description for some devices). It does not cross VLANs/guest networks. Some networks block multicast; enter the IP manually if so. Only devices matching a built-in adapter or a custom profile `discovery` rule are listed. Results are cached for about 4 seconds and refresh after profile saves. |
| Settings page says "Settings locked" / API returns 401 | A settings PIN is set. Enter it in the unlock card, or send `X-PS5Vol-Pin: <pin>` with curl. Five wrong supplied PINs from one device trigger HTTP 429 for 15 seconds; wait and try again. To clear a forgotten PIN, edit `/data/ps5vol/config.ini` on the console and remove the `settings_pin_hash` (and any legacy `settings_pin`) line, then restart the payload host or reboot. |
| Settings page says 403 "host not allowed" | Open the page using the PS5's IP address (`http://<PS5-IP>:8085/`), `http://127.0.0.1:8085/` on the console, or `http://localhost:8085/`. Arbitrary DNS hostnames are refused to block DNS-rebinding. |
| Browser POST returns 403 / "cross-origin request refused" | The request's `Origin`/`Referer` did not match the PS5's `Host`, or was marked cross-site. Open the page directly from the PS5 address; curl/scripts that send neither header are allowed. |
| Test connection reports no answer | The test saves the entered IP first. Check for a typo, that the selected output device is on and on the same network, that the PS5 can reach its local API/port, and check the **Show logs** output for `ps5vol-net` warnings. |
| Volume changes but no TV overlay | The TV only shows its overlay if it mirrors WiiM volume changes over CEC/eARC. The PS5 does not draw an overlay. |
| Game reacts to the gesture | R3 and stick input still reach the game. Avoid games that bind R3 heavily, or try a different control design. |
| Watcher won't update | Reboot the PS5 to clear the old `SceShellUI` hook. |
| Device IP changed | Update `wiim_ip` on the settings page and save; the worker reconnects automatically. If edited by hand, restart the payload. |

## Limitations

- Tested only on PS5 system software 13.60 and a WiiM Amp Pro on the firmware noted above. Other firmware versions and WiiM/Linkplay models are untested. The additional built-in adapters (MusicCast, Sonos, BluOS, Denon/Marantz, HEOS, Onkyo/Pioneer, Roku TV, Bravia, Philips, UPnP, Vizio, Panasonic, LG webOS, Samsung Tizen, Google Cast, Home Assistant) are covered by host mock-server/protocol tests but have not yet been verified on real hardware. In particular, PS5 `wss://` and Cast TLS paths use the raw `SceSsl` transport and need console/hardware reports; Roku TV relative keys require “Control by mobile apps”, and Cast volume requires the device’s volume control to be set to Cast/HDMI-CEC as appropriate.
- The watcher relies on Mono/ShellUI internals and `GamePad.GetData`, which can change between system software versions.
- Local HTTPS devices (WiiM and custom HTTPS profiles) use self-signed certificates, so the host accepts any certificate for the configured IP. This is intended for a trusted local LAN only. Do not expose the PS5 or your audio devices to an untrusted network.
- Input pass-through is intentional: the game still sees R3 and right-stick movement. Fully suppressing the gesture would require a more invasive input hook.
- The WiiM local HTTP API is community-documented and unofficial; firmware changes could alter it.
- The settings page on port 8085 uses plain HTTP. The optional settings PIN gates `/api/*`, Host/Origin checks block browser DNS-rebinding and cross-site POSTs, incomplete/slow requests time out after 5 seconds, and wrong PINs are throttled per source IP, but the PIN is sent unencrypted over the LAN (saved configs keep only a salted PBKDF2-HMAC-SHA256 hash, mode `0600`). Anyone on your LAN who can reach the PS5 can still read the page and attempt the PIN. Access it by PS5 IP address or `localhost`; arbitrary hostnames are refused. Do not port-forward it or expose it to untrusted networks.
- Plain-HTTP WiiM support (`wiim_scheme=http`) is implemented but only the HTTPS WiiM Amp Pro path has been verified on hardware; other Linkplay devices remain untested.
- No on-screen HUD is drawn by this project.

## Credits, AI disclosure, and license

This project is built on the work of the PS5 homebrew community. In particular:

- [`rawalakshay/fps-monitor-panel`](https://github.com/rawalakshay/fps-monitor-panel) and OnionHEN / LightningMods for the standalone payload bootstrap, ShellUI injection, `GamePad.GetData` shortcut pattern, detour/injection libraries, and support code.
- [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk) and [elfldr](https://github.com/ps5-payload-dev/elfldr) for the toolchain, ELF/networking helpers and self-signed SSL callback pattern.
- [ps5-native-app-boilerplate](https://github.com/BlackBearReloaded/ps5-native-app-boilerplate) by BlackBearReloaded (via [DriftCheck](https://github.com/felipemelchior/driftcheck5) for the small clean-room native build scaffolding) for the native PS5 title packaging, FSELF conversion and clean-room runtime module.
- [ProsperoStore](https://prosperostore.net/) and [RecompStore](https://recompstore.com/) for the community PS5 homebrew stores.
- The WiiM / Linkplay community for documenting the local `httpapi.asp` commands.

See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for full component notices and license terms.

**AI disclosure:** this project's code and documentation were developed with the help of an AI coding assistant, and tested on the author's hardware.

**License:** GNU General Public License v3.0 — see [`LICENSE`](LICENSE). Because this is a derivative of GPL-3.0 projects, any redistributed binaries must be accompanied by the corresponding source under the same license.
