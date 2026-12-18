#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate the native PS5 title metadata and its version mapping."""

import json
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]


def main() -> int:
    version_text = (ROOT / "host" / "version.hpp").read_text(encoding="utf-8")
    match = re.search(r'kVersion\s*=\s*"(\d+)\.(\d+)\.(\d+)"', version_text)
    if not match:
        raise SystemExit("host/version.hpp has no kVersion")
    major, minor, patch = (int(part) for part in match.groups())
    expected_content_version = f"{major:02d}.{minor:03d}.{patch:03d}"

    param_path = ROOT / "native" / "sce_sys" / "param.json"
    param = json.loads(param_path.read_text(encoding="utf-8"))
    if param.get("titleId") != "PPSA91085":
        raise SystemExit("native param.json titleId mismatch")
    if param.get("conceptId") != "91085":
        raise SystemExit("native param.json conceptId mismatch")
    content_id = param.get("contentId", "")
    if not re.fullmatch(r"[A-Z]{2}\d{4}-PPSA91085_00-[A-Z0-9]{16}", content_id):
        raise SystemExit("native param.json contentId mismatch")
    if param.get("contentVersion") != expected_content_version:
        raise SystemExit(
            "native contentVersion %r does not match kVersion %d.%d.%d (%s)"
            % (
                param.get("contentVersion"),
                major,
                minor,
                patch,
                expected_content_version,
            )
        )
    localized = param.get("localizedParameters", {})
    default_language = localized.get("defaultLanguage", "")
    if localized.get(default_language, {}).get("titleName") != "PS5 Volume Bridge":
        raise SystemExit("native param.json titleName mismatch")

    icon = (ROOT / "native" / "sce_sys" / "icon0.png").read_bytes()
    if icon[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("native icon0.png is not a PNG")
    if struct.unpack(">II", icon[16:24]) != (512, 512):
        raise SystemExit("native icon0.png must be 512x512")

    main_source = (ROOT / "native" / "src" / "main.cpp").read_text(encoding="utf-8")
    for marker in (
        "/app0/assets/payload/volbridge.elf",
        "http://127.0.0.1:8085/",
        "kLoaderPort = 9021",
        "kSettingsPort = 8085",
    ):
        if marker not in main_source:
            raise SystemExit("native launcher missing expected marker: %s" % marker)

    print("native app metadata tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
