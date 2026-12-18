# RecompStore submission pack (PPSA91085)

RecompStore requires a signed-in GitHub developer account before it accepts a
GitHub project. Open <https://recompstore.com/developers?signup=1> (it sends you
to `recomplauncher.com/dev?signup=1`), sign in as the repository owner, then fill
in <https://recompstore.com/submit>. The release and artifact already exist at
`https://github.com/HulkHogan420/ps5-volbridge/releases/tag/v2.3.0`.

| Field | Value |
| --- | --- |
| Where it runs | PS5 |
| What is it | Tool |
| Name | PS5 Volume Bridge |
| Made by | HulkHogan420 |
| Email | `<your contact email>` |
| GitHub repository | `https://github.com/HulkHogan420/ps5-volbridge` |
| Release file | `PPSA91085.zip` |
| Version | `2.3.0` |
| Title ID | `PPSA91085` |
| Web link | `https://github.com/HulkHogan420/ps5-volbridge` |
| Web link 2 | `https://github.com/darkxex/ps5-homebrew-catalog/pull/1861` |

## One-line summary (160 max)

Control your TV or amp volume and mute from DualSense gestures while you play:
17 built-in outputs, Cast, Home Assistant and custom HTTP profiles.

## Description (6000 max)

PS5 Volume Bridge controls your TV's or amplifier's volume and mute from a
DualSense, without leaving the game and without a phone or PC.

Hold a modifier button (R3 by default) and push a stick or the D-pad;
double-tap the modifier to mute. Every gesture is rebindable on the settings
page with press-to-bind. You can use the right stick, left stick or D-pad, and
set how much each step changes the volume. Volume up and down also unmute, like
a TV remote.

**Outputs**

- 17 built-in adapters: WiiM/Linkplay, Yamaha MusicCast, Sonos,
  BluOS/Bluesound/NAD, generic UPnP/DLNA, Denon/Marantz, HEOS,
  Onkyo/Pioneer/Integra, Roku TV, Sony Bravia, Philips JointSpace, Vizio
  SmartCast, Panasonic VIERA, LG webOS, Samsung Tizen, Google Cast/Android TV,
  and Home Assistant REST.
- Custom JSON HTTP profiles for anything else, with match rules for discovery.
- LAN discovery, per-output credentials (tokens, PSK, username/password, TV
  pairing PINs) and live reload, so a change applies without rebooting.

**How it works**

- The native app is a launcher. It sends the bundled `volbridge.elf` helper to
  the console's local ELF loader (`127.0.0.1:9021`) when the bridge is not
  already running, waits for the settings server, then opens
  `http://127.0.0.1:8085/` in the PS5 browser. Opening the app again just opens
  the settings page.
- The helper runs in the background and reads controller input in the system
  UI, so it keeps working while a game has focus.

**What you need**

- A jailbroken PS5 with an ELF loader on port 9021 (etaHEN or elfldr) and
  ShadowMountPlus for the home-screen tile.
- A TV, amplifier/receiver, Cast device, WiiM/Sonos/MusicCast player, or Home
  Assistant entity on the same LAN.
- Open the app once after each console reboot; the helper stays active until
  the next reboot.

**What is tested**

- Tested on PS5 system software 13.60 with a WiiM Amp Pro (Linkplay firmware),
  including custom profiles and discovery.
- The other built-in adapters are covered by mock HTTP/TCP/WebSocket/Cast tests
  and protocol checks and are waiting for real-hardware reports. If one
  misbehaves, `/data/ps5vol/volbridge.log` and a GitHub report are the fastest
  route to a fix.

**Privacy and limits**

- No cloud account, no telemetry, no remote service. Commands go from the
  console straight to your device on the LAN.
- Settings, profiles, logs and credentials live on the console in
  `/data/ps5vol`; credentials are stored in a `0600` file and the API never
  returns them. The settings page can be protected with a PIN.
- It controls volume and mute. It does not emulate an IR remote or intercept
  HDMI-CEC.

**License**

GPL-3.0, source at `https://github.com/HulkHogan420/ps5-volbridge`. The launcher
and the helper are the same open-source project; the release also keeps the
classic `volbridge.elf` payload for Payload Manager users.

## What players need (160 max)

A jailbroken PS5 with an ELF loader on port 9021 (etaHEN/elfldr) and
ShadowMountPlus, plus a TV, amp, receiver, Cast device or Home Assistant on the
same LAN.

## Credits (1000 max)

HulkHogan420 — design, host services, watcher, adapters and packaging. Built on
the injection/ShellUI code from rawalakshay/fps-monitor-panel and OnionHEN /
LightningMods (GPL-3.0), the PS5 Payload SDK and elfldr, the native title
scaffolding from ps5-native-app-boilerplate by BlackBearReloaded (via
DriftCheck by Felipe Melchior), and ps5upload's Media-tile registration
approach. Full notices are in `THIRD_PARTY_NOTICES.md`.

## AI note (200 max, if asked)

Code, tooling, documentation and store metadata were developed with AI
assistance (AI-assisted).

## Notes for the reviewer (2000 max)

The native launcher was verified on console firmware 13.60 for
install/register/launch, existing-bridge detection, opening the settings page in
the PS5 browser and clean exit. The cold-boot path where the app itself sends
the bundled helper to the loader on port 9021 is the same flow other listed
tools use but still needs a hardware report.

The app intentionally leaves the sandbox through the local ELF loader and ships
the helper payload `assets/payload/volbridge.elf` plus its clean-room runtime
module `sce_module/libc.prx`. It talks only to loopback (`127.0.0.1:9021` and
`127.0.0.1:8085`) and the local network. No game files, Sony code or
proprietary data are bundled. The release also keeps `volbridge.elf` for
Payload Manager users.

## Pictures (optional for PS5)

- Icon: `native/sce_sys/icon0.png` (512×512 PNG)
- Screenshots: `docs/assets/settings-page.png`, `docs/assets/output-setup.png`,
  `docs/assets/outputs-manager.png`, `docs/assets/profile-discovery.png`
- Optional backdrop: `docs/assets/social-preview.png`

## Before you send

1. Sign in first (GitHub developer account); the form refuses a GitHub project
   from a signed-out visitor.
2. Pick **PS5** as the platform. PS5 keeps the whole form on one page and hides
   the recomp-only fields (game pairing, RecompLauncher SDK questions,
   achievements); leave them alone. Required: Name, Made by, Email, GitHub
   repository, Description and the rights box.
3. `PPSA91085` is not in RecompStore's title-ID list, so the clash check passes.
   The release asset name never changes between versions, so an exact
   `PPSA91085.zip` is enough (no `*` needed).
4. Pictures are optional for PS5 but worth adding: the icon and up to four
   screenshots as files, 8 MB each.
5. Tick the rights box and answer the AI question with **Yes** if it is shown
   (it is a PC-only field today).
6. Optional but faster: upload `PPSA91085.zip` to VirusTotal and paste the
   report link. A new native binary with a bundled helper often gets a flag or
   two; 3+ flags put the listing on hold until they clear it.
7. After it is live, keep the release asset name and `titleId` stable, and
   raise `contentVersion` in `native/sce_sys/param.json` on each release so the
   store sees updates.
