#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Extract a release title and notes from CHANGELOG.md for a tag."""
import pathlib
import re
import sys


def main() -> int:
    if len(sys.argv) != 5:
        print(
            "usage: extract_release_notes.py <tag> <changelog> <title-out> <notes-out>",
            file=sys.stderr,
        )
        return 2
    tag, changelog_path, title_path, notes_path = sys.argv[1:]
    text = pathlib.Path(changelog_path).read_text(encoding="utf-8")
    pattern = re.compile(
        rf"^## {re.escape(tag)}(?=[ \t\r\n]|$)[^\n]*\n(.*?)(?=^## |\Z)",
        re.MULTILINE | re.DOTALL,
    )
    match = pattern.search(text)
    if not match or not match.group(1).strip():
        print(f"CHANGELOG.md has no section body for {tag}", file=sys.stderr)
        return 1
    heading_line = match.group(0).splitlines()[0]
    heading = heading_line[3:].strip()
    title = f"PS5 Volume Bridge {heading}"
    body = match.group(1).strip()
    notes = (
        f"# PS5 Volume Bridge {tag}\n\n"
        f"{body}\n\n"
        "---\n"
        "License: GPL-3.0. See the repository LICENSE and THIRD_PARTY_NOTICES.md.\n\n"
        "Built with AI assistance (AI-assisted).\n"
    )
    pathlib.Path(title_path).write_text(title + "\n", encoding="utf-8")
    pathlib.Path(notes_path).write_text(notes, encoding="utf-8")
    print(title)
    return 0


if __name__ == "__main__":
    sys.exit(main())
