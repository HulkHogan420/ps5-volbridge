#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Extract a release title and notes from CHANGELOG.md for a tag."""
import pathlib
import re
import sys


def find_section(text: str, tag: str):
    lines = text.splitlines()
    in_fence = False
    fence_char = ""
    fence_len = 0
    start = None
    title = ""
    for index, line in enumerate(lines):
        stripped = line.lstrip(" ")
        indent = len(line) - len(stripped)
        marker = None
        if indent <= 3:
            match = re.match(r"(`{3,}|~{3,})", stripped)
            if match:
                marker = match.group(1)
        if marker is not None:
            if not in_fence:
                in_fence = True
                fence_char = marker[0]
                fence_len = len(marker)
            elif (
                marker[0] == fence_char
                and len(marker) >= fence_len
                and stripped[len(marker):].strip() == ""
            ):
                in_fence = False
            continue
        if in_fence:
            continue
        if start is None:
            if not line.startswith("## "):
                continue
            heading = line[3:]
            if heading != tag and not (
                heading.startswith(tag)
                and len(heading) > len(tag)
                and heading[len(tag)] in " \t"
            ):
                continue
            start = index
            title = line[3:].strip()
        elif line.startswith("## "):
            body = "\n".join(lines[start + 1:index]).strip()
            return title, body
    if start is not None:
        return title, "\n".join(lines[start + 1:]).strip()
    return None, None


def main() -> int:
    if len(sys.argv) != 5:
        print(
            "usage: extract_release_notes.py <tag> <changelog> <title-out> <notes-out>",
            file=sys.stderr,
        )
        return 2
    tag, changelog_path, title_path, notes_path = sys.argv[1:]
    try:
        text = pathlib.Path(changelog_path).read_text(encoding="utf-8")
    except OSError as error:
        print(f"could not read {changelog_path}: {error}", file=sys.stderr)
        return 1
    heading, body = find_section(text, tag)
    if heading is None or not body:
        print(f"CHANGELOG.md has no section body for {tag}", file=sys.stderr)
        return 1
    title = f"PS5 Volume Bridge {heading}"
    notes = (
        f"# PS5 Volume Bridge {tag}\n\n"
        f"{body}\n\n"
        "---\n"
        "License: GPL-3.0. See the repository LICENSE and THIRD_PARTY_NOTICES.md.\n\n"
        "Built with AI assistance (AI-assisted).\n"
    )
    try:
        pathlib.Path(title_path).write_text(title + "\n", encoding="utf-8")
        pathlib.Path(notes_path).write_text(notes, encoding="utf-8")
    except OSError as error:
        print(f"could not write release notes: {error}", file=sys.stderr)
        return 1
    print(title)
    return 0


if __name__ == "__main__":
    sys.exit(main())
