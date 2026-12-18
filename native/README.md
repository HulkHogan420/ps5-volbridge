# PS5 Volume Bridge native app (`PPSA91085`)

This folder builds the native PS5 home-screen title used by ProsperoStore,
RecompStore and manual `/data/homebrew/PPSA91085/` installs. The existing
`volbridge.elf` payload and `install.sh` flow remain valid for users who prefer
Payload Manager.

## What the app does

`PPSA91085` is a small native launcher, not a second copy of the bridge logic.
On launch it:

1. Checks whether the bridge settings server already answers on
   `127.0.0.1:8085`.
2. If not, reads the bundled `assets/payload/volbridge.elf` and sends it to the
   local ELF loader on `127.0.0.1:9021` (etaHEN/elfldr).
3. Waits for the settings server on port `8085` (up to 12 seconds).
4. Opens `http://127.0.0.1:8085/` in the PS5 browser, then closes the title.

Settings, logs, profiles and credentials stay in `/data/ps5vol`, outside the
app folder, so a store update or replacing `PPSA91085/` keeps all user data.
Launcher diagnostics go to `/download0/ps5vol-app.log` and to the kernel log
with the `ps5vol-app:` prefix.

## Requirements

- A jailbroken PS5 with an ELF loader on port `9021` (for example etaHEN or
  elfldr).
- ShadowMountPlus to show `/data/homebrew/PPSA91085/` on the home screen.
- For store installs, the store's normal prerequisites.
- Open the app once after each console reboot; it starts the background helper,
  which then stays active until the next reboot.

## Package layout

The release asset `PPSA91085.zip` has this top-level folder:

```text
PPSA91085/
  eboot.bin                    native PS5 title
  sce_sys/param.json           title PPSA91085, contentVersion 02.003.000
  sce_sys/icon0.png            512x512 PNG
  sce_module/libc.prx          clean-room runtime module (GPL-3.0-or-later)
  assets/payload/volbridge.elf bundled host payload
```

- `titleId`: `PPSA91085`
- `conceptId`: `91085`
- `contentId`: `UP9000-PPSA91085_00-VOLBRIDGESTORE00`
- `contentVersion`: `02.003.000` (raise it on every release; this maps
  `vMAJOR.MINOR.PATCH` to `0MAJOR.0MINOR.0PATCH`, so `v2.3.0` is `02.003.000`)

## Building

The root `./build.sh` builds the payloads and then invokes
`native/tools/build.sh` inside the same Docker container. It copies the built
payload into `native/assets/payload/volbridge.elf` and writes
`out/PPSA91085.zip`.

The native build uses the PS5 Payload SDK from `PS5_PAYLOAD_SDK` (pinned to
v0.50 in the root Dockerfile), the repository's clean-room native runtime
scaffolding under `tooling/native/` (GPL-3.0-or-later, from
`ps5-native-app-boilerplate` by BlackBearReloaded via
`DriftCheck` by Felipe Melchior), and a pinned zlib build downloaded into the
ignored `native/.deps/` cache on first use.

Manual host commands (inside a Linux/WSL environment with the SDK, Clang 18,
Ninja and Python 3):

```bash
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
export PATH="$PS5_PAYLOAD_SDK/bin:$PATH"
export USE_CCACHE=0
mkdir -p assets/payload
cp ../out/volbridge.elf assets/payload/volbridge.elf
bash tools/build.sh Folder
```

Outputs:

```text
native/dist/PPSA91085/        complete title folder
native/dist/PPSA91085.zip     release asset (all entries stored mode 0777)
```

## Store submission notes

- **ProsperoStore catalog:** submit `apps/PPSA91085.json` against
  `darkxex/ps5-homebrew-catalog` with `kind: tool`, `category: utilities`,
  license `GPL-3.0`, `source_repo` `https://github.com/HulkHogan420/ps5-volbridge`,
  the release-tagged `PPSA91085.zip` URL and its SHA-256, and the icon at
  `https://raw.githubusercontent.com/HulkHogan420/ps5-volbridge/<tag>/native/sce_sys/icon0.png`.
- **RecompStore:** submit the same GitHub release through the RecompStore
  developer/submit flow; use the existing `PPSA91085.zip` artifact and title ID.
- **Release notes:** the app can leave the sandbox through the local loader and
  ships a helper payload (`assets/payload/volbridge.elf`) and runtime module
  (`sce_module/libc.prx`); this is expected and should be disclosed in the
  submission notes. No game files, Sony code or proprietary material are
  bundled.
- **Updates:** publish a new release tag, raise `contentVersion` in
  `native/sce_sys/param.json`, build from the tagged commit, and attach a new
  `PPSA91085.zip` (never replace an existing release asset).
- **RecompStore fields:** see [`recompstore_submission.md`](recompstore_submission.md)
  for the ready-to-paste form values, description, credit lines and screenshot
  paths. RecompStore requires signing in with the repository's GitHub account
  before accepting a GitHub project.
