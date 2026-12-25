#!/usr/bin/env bash
# Replaces the files of the one rolling "nightly" pre-release with this build. The launcher reads latest.json from it (launcher/core/updater.h).
# usage: publish-nightly.sh <tag> <notes file>, inside a clone of the repository with gh signed in, with GoldRunUnleashed-win64-{setup.exe,portable.zip} in the current folder.
set -euo pipefail
tag="$1"; notes="$2"
stamp="${tag##*-nightly.}"
setup="GoldRunUnleashed-nightly-$stamp-setup.exe"; zip="GoldRunUnleashed-nightly-$stamp-portable.zip"
tmp="$(mktemp -d)"
cp GoldRunUnleashed-win64-setup.exe "$tmp/$setup"; cp GoldRunUnleashed-win64-portable.zip "$tmp/$zip"
jq -n --arg tag "$tag" --arg setup "$setup" --arg sha256 "$(sha256sum "$tmp/$setup" | cut -d' ' -f1)" --argjson size "$(wc -c < "$tmp/$setup")" \
  --arg published_at "$(date -u +%Y-%m-%dT%H:%M:%SZ)" --rawfile body "$notes" '{tag: $tag, setup: $setup, size: $size, sha256: $sha256, published_at: $published_at, body: $body}' > "$tmp/latest.json"
git tag -f nightly > /dev/null; git push -q -f origin refs/tags/nightly   # the release's source links follow the build
gh release view nightly > /dev/null 2>&1 || gh release create nightly --prerelease --latest=false --title nightly --notes-file "$notes"
# New files first and latest.json last, so it never names a file that is not there yet. The build before is kept for launchers that have just read the old one.
previous="$(gh release view nightly --json assets -q '.assets[].name' | tr -d '\r' | grep -- '-setup\.exe$' | sort | tail -n 1 || true)"
gh release upload nightly "$tmp/$setup" "$tmp/$zip" --clobber
gh release upload nightly "$tmp/latest.json" --clobber
gh release edit nightly --prerelease --latest=false --title "nightly: $(git rev-parse --short=7 HEAD)" --notes-file "$notes"
for name in $(gh release view nightly --json assets -q '.assets[].name' | tr -d '\r'); do
  case "$name" in latest.json|"$setup"|"$zip"|"$previous"|"${previous%-setup.exe}-portable.zip") ;; *) gh release delete-asset nightly "$name" --yes ;; esac
done
rm -rf "$tmp"
