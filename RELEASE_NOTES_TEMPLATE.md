# Release notes template

Use this shape for new `CHANGELOG.md` sections. The release workflow uses the
matching `## vX.Y.Z` section as both the GitHub Release title and body.

```markdown
## vX.Y.Z — Short, plain-language title

One or two sentences describing what this release is about and whether the
user needs to do anything.

### Highlights (or What's new)
- The most important user-visible changes, in plain language.

### Settings page / Controls / Discovery / Installer and tooling
- Only include the sections that apply. Group related changes together;
  keep bullets short and explain the user-visible effect first.

### Fixed
- Bugs fixed, with the symptom a user would have noticed.

### Security
- Security and safety changes, if any.

### Developer notes
- Tests, refactors, CI, build/tooling details and technical notes for
  contributors. Keep this section brief.

### Notes
- Update/reboot instructions, tested hardware/firmware, known limitations.
- License: GPL-3.0. See the repository LICENSE and THIRD_PARTY_NOTICES.md.
```

Guidelines:
- Write for someone deciding whether to update, not just for a diff reader.
- Prefer short sentences and concrete effects over file/function inventories.
- One heading per version, with the tag exactly as it appears in
  `version.hpp` (for example `## v1.6.2 — ...`).
- The release workflow appends the GPL-3.0 and AI-assistance footer
  automatically, so it does not need to be repeated in the section body.
