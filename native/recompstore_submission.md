# RecompStore submission pack (PPSA91085)

RecompStore requires a signed-in GitHub developer account before it accepts a
GitHub project. Open <https://recompstore.com/developers?signup=1>, sign in as
the repository owner, and paste these values into
<https://recompstore.com/submit>. The release and artifact already exist at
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
| One-line summary | Control TV/amp volume and mute from DualSense gestures on a jailbroken PS5. |
| Web link | `https://github.com/HulkHogan420/ps5-volbridge` |
| Web link 2 | `https://prosperostore.net/app/PPSA91085/` |

**What players need:** A jailbroken PS5 with an ELF loader on port 9021
(etaHEN/elfldr) and ShadowMountPlus; a TV, amplifier/receiver, Cast device or
Home Assistant entity on the same LAN.

**Description:**

PS5 Volume Bridge controls your TV or amplifier volume and mute from a
DualSense on a jailbroken PS5. Hold a chosen modifier (default R3) and push a
stick or the D-pad to change volume; double-tap the modifier to toggle mute.
Controls are rebindable in the settings page with press-to-bind.

It includes 17 built-in output adapters (WiiM/Linkplay, Yamaha MusicCast,
Sonos, BluOS, Denon/Marantz, HEOS, Onkyo/Pioneer/Integra, Roku TV, Sony Bravia,
Philips JointSpace, generic UPnP/DLNA, Vizio SmartCast, Panasonic VIERA, LG
webOS, Samsung Tizen, Google Cast/Android TV and Home Assistant REST), plus
custom JSON HTTP profiles, LAN discovery, per-output credentials/TV pairing,
live settings reload, and an optional settings PIN. The native app starts the
bundled `volbridge.elf` helper through the local ELF loader on port 9021 and
opens the settings page in the PS5 browser; settings and credentials stay on
the console in `/data/ps5vol`.

The launcher is a GPL-3.0 open-source native PS5 title; the helper is the same
open-source payload used by the classic PS5Upload/Payload Manager install. No
game files, Sony code/proprietary data, or remote services are included.

**Credits:** HulkHogan420; built on OnionHEN/fps-monitor-panel injection
libraries, PS5 Payload SDK, ps5-native-app-boilerplate (BlackBearReloaded via
DriftCheck), and ps5upload's Media-tile registration approach. Full notices are
in `THIRD_PARTY_NOTICES.md`.

**Did AI tools help make it?** Yes — code, tooling and documentation were
developed with AI assistance (AI-assisted).

**Screenshots (up to 4, PNG/JPEG/WebP):**
- `docs/assets/settings-page.png`
- `docs/assets/output-setup.png`
- `docs/assets/outputs-manager.png`
- `docs/assets/profile-discovery.png`

**Icon:** `native/sce_sys/icon0.png` (512×512 PNG)

**Optional backdrop:** `docs/assets/social-preview.png`

**Notes for the reviewer:** The launcher was verified on console firmware
13.60 (install/register/launch, existing-bridge detection, browser launch and
clean exit). The app ships the clean-room runtime `sce_module/libc.prx` and the
helper payload `assets/payload/volbridge.elf`; it uses the local ELF loader on
port 9021 and local settings server on port 8085 only. The release also keeps
the classic `volbridge.elf` payload asset for Payload Manager users.
