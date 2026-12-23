#!/usr/bin/env bash
# Writes the notes for a release to stdout. usage: release-notes.sh <tag> <body file>
# The required game version is read from the launcher's own supported-build table, so the notes can never disagree with what the launcher accepts.
set -euo pipefail
shopt -u patsub_replacement 2>/dev/null || true   # newer bash versions would otherwise replace every "&" in the notes
tag="$1"; body="$2"
ver=$(sed -n 's/.*SupportedBuild b = {"\([0-9.]*\)".*/\1/p' launcher/core/installer.cpp | head -1)
[ -n "$ver" ] || { echo "could not read the supported game version from launcher/core/installer.cpp" >&2; exit 1; }
BODY="$(cat "$body")"
tpl="$(cat packaging/release-notes.md)"
tpl="${tpl//\{\{GAME_VERSION\}\}/$ver}"; tpl="${tpl//\{\{TAG\}\}/$tag}"; tpl="${tpl//\{\{BODY\}\}/$BODY}"
printf '%s\n' "$tpl"
