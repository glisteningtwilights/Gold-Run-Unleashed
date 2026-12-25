#!/usr/bin/env bash
# Replaces the files of the one rolling "nightly" pre-release with this build. The launcher reads latest.json from it (launcher/core/updater.h).
# usage: publish-nightly.sh <tag>, inside a clone of the repository with gh signed in, with GoldRunUnleashed-win64-{setup.exe,portable.zip} in the current folder.
set -euo pipefail
tag="$1"
setup=GoldRunUnleashed-win64-setup.exe; zip=GoldRunUnleashed-win64-portable.zip
notes='The newest build of the latest change, replaced after every change. Less tested than a release.'
jq -n --arg tag "$tag" --arg setup "$setup" --arg sha256 "$(sha256sum "$setup" | cut -d' ' -f1)" --argjson size "$(wc -c < "$setup")" \
  --arg published_at "$(date -u +%Y-%m-%dT%H:%M:%SZ)" '{tag: $tag, setup: $setup, size: $size, sha256: $sha256, published_at: $published_at}' > latest.json
git tag -f nightly > /dev/null; git push -q -f origin refs/tags/nightly   # the release's source links follow the build
gh release view nightly > /dev/null 2>&1 || gh release create nightly --prerelease --latest=false --title nightly --notes "$notes"
# latest.json goes last, so it never describes a file that is not there yet.
gh release upload nightly "$setup" "$zip" --clobber
gh release upload nightly latest.json --clobber
gh release edit nightly --prerelease --latest=false --title nightly --notes "$notes"
for name in $(gh release view nightly --json assets -q '.assets[].name' | tr -d '\r'); do
  case "$name" in latest.json|"$setup"|"$zip") ;; *) gh release delete-asset nightly "$name" --yes ;; esac
done
