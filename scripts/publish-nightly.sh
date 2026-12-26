#!/usr/bin/env bash
# Replaces the files of the one rolling "nightly" pre-release with this build and moves its tag to the commit it was built from; the launcher compares that commit with its own.
# usage: publish-nightly.sh, inside a clone of the repository with gh signed in, with GoldRunUnleashed-win64-{setup.exe,portable.zip} in the current folder.
set -euo pipefail
setup=GoldRunUnleashed-win64-setup.exe; zip=GoldRunUnleashed-win64-portable.zip
notes='The latest commit for Gold Run: Unleashed, everything featured here is early in development and you will encounter bugs.'
gh release view nightly > /dev/null 2>&1 || gh release create nightly --prerelease --latest=false --title "Latest Nightly" --notes "$notes"
gh release upload nightly "$setup" "$zip" --clobber
git tag -f nightly > /dev/null; git push -q -f origin refs/tags/nightly   # after the files, so the new commit is never announced without them
gh release edit nightly --prerelease --latest=false --title "Latest Nightly" --notes "$notes"
for name in $(gh release view nightly --json assets -q '.assets[].name' | tr -d '\r'); do
  case "$name" in "$setup"|"$zip") ;; *) gh release delete-asset nightly "$name" --yes ;; esac
done
