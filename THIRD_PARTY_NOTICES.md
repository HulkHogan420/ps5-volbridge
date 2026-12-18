# Third-party notices and credits

**PS5 Volume Bridge** is licensed under the GNU GPL-3.0 (see [`LICENSE`](LICENSE)).
It is a derivative work built on the PS5 injection, ShellUI and detour code from
[`rawalakshay/fps-monitor-panel`](https://github.com/rawalakshay/fps-monitor-panel)
and the OnionHEN / LightningMods code it is based on, licensed under the GNU
GPL-3.0. The files under `upstream/` retain their original copyright and
license headers.

This project replaces the FPS/overlay parts with a small controller watcher
(`watcher/`) and modular host services (`host/` and `common/`). Upstream
injection/detour support libraries remain under `upstream/source/`.

The GPL-3.0 does not replace the copyright or license terms attached to the
third-party files listed below; their file-level notices are kept unchanged.

## Components in this repository

| Component | Location | Author | Terms |
| --- | --- | --- | --- |
| cJSON | `upstream/third_party/cjson/` (`cJSON.*`, `cJSON_Utils.*`) | Dave Gamble and cJSON contributors | MIT, full text in each file header |
| SHA-1 in C | `upstream/third_party/sha1/sha1.hpp` | Steve Reid | Public domain, as stated in the file |
| inih | `upstream/source/include/ini.h` | Ben Hoyt ([benhoyt/inih](https://github.com/benhoyt/inih)) | BSD-3-Clause (`SPDX-License-Identifier` in the file) |
| Hacker Disassembler Engine 64 | `upstream/source/libonion_detour/include/onion/hde64.h`, `table64.h`, `source/libonion_detour/source/hde64.cpp` | Vyacheslav Patkov | Copyright notice retained in each file |
| ELF loader and ptrace helpers | `upstream/source/libonion_elfldr/` (`elfldr.*`, `elfldr_log.h`, `pt.*`) | John Törnblom | GNU GPL-3.0-or-later, notice in each file |
| Media-tab tile registration (nullfs bind, `sce_sys` staging, Sony install/uninstall) | `host/home_tile.cpp` | ps5upload by phantomptr ([phantomptr/ps5upload](https://github.com/phantomptr/ps5upload)) | GNU GPL-3.0; ported and cut down from `payload/src/register.c` and `payload/src/webui_tile.c` |
| Selected OnionHEN / LightningMods support libraries used for injection, detours, process queries and ready markers (`libonion_proc`, `libonion_platform`, `libonion_detour`, `libonion_ready`, `libonion_elfldr`, `libonion_ipc`) | `upstream/source/` | OnionHEN / LightningMods | GNU GPL-3.0 |
| libhijacker, libNineS | `upstream/source/libhijacker/`, `upstream/source/libNineS/` | CMake headers credit ChendoChap, Specter, Znullptr (PS5SDK template) | Received under GNU GPL-3.0 with the upstream project; no file-level notice |
| Mono runtime struct layouts | `upstream/source/shellui/include/monodef.h` | Mono project contributors | MIT (Mono runtime license) |
| FreeBSD `kinfo_proc` layout | `upstream/source/include/freebsd-helper.h` | The Regents of the University of California / FreeBSD contributors | BSD-3-Clause |
| PS5 native app build scaffolding and clean-room runtime (`native/tooling/`, `native/tools/`, `native/runtime/libc.prx.sha256`) | `native/` | BlackBearReloaded (ps5-native-app-boilerplate), via Felipe Melchior's DriftCheck | GNU GPL-3.0-or-later; original notices retained in file headers |

## Other acknowledgements

- **PS5 Payload SDK** by John Törnblom and contributors
  ([ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk)) — toolchain,
  libc, libc++ and the `http2_get`/SSL-callback pattern used by the WiiM worker.
- **ps5-payload-dev/elfldr** — the self-signed-certificate callback approach
  (`sceHttpsSetSslCallback`) adapted for the WiiM's local HTTPS API.
- **WiiM / Linkplay HTTP API** — community documentation of the local
  `httpapi.asp` endpoints (`getPlayerStatus`, `setPlayerCmd:vol:N`,
  `setPlayerCmd:mute:N`).
- **fps-monitor-panel's ShellUI `GamePad.GetData` shortcut hook** — the basis
  for the read-only controller watcher.

## Link stubs

`upstream/source/platform/ps5/stubs/*.so` are link-time stubs for PS5 system
libraries. They let the payload link against system functions and are not
shipped in, or loaded from, the built payload.

## External build dependencies

The [PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk) (toolchain, libc,
libc++) is required to build but is not part of this repository. Its own
license terms apply.

## Preservation rule

Do not remove or rewrite upstream copyright headers or license notices. When
adding a third-party component, add a row to this file in the same change.
