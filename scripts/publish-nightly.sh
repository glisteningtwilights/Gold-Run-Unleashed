#!/usr/bin/env bash
# Puts a nightly on the nightly-builds branch, where the launcher and people find it without there being a release.
# usage: publish-nightly.sh <tag> <notes file>, inside a clone of the repository, with GoldRunUnleashed-win64-{setup.exe,portable.zip} in the current folder.
# The branch is one commit that is replaced every time, holding this build, the one before it, and latest.json, which the launcher reads (launcher/core/updater.h).
set -euo pipefail
tag="$1"; notes="$2"; branch=nightly-builds
stamp="${tag##*-nightly.}"
setup="GoldRunUnleashed-nightly-$stamp-setup.exe"; zip="GoldRunUnleashed-nightly-$stamp-portable.zip"
tmp="$(mktemp -d)"
jq -n --arg tag "$tag" --arg setup "$setup" --arg portable "$zip" --arg sha256 "$(sha256sum GoldRunUnleashed-win64-setup.exe | cut -d' ' -f1)" \
  --argjson size "$(wc -c < GoldRunUnleashed-win64-setup.exe)" --arg commit "$(git rev-parse HEAD)" --arg published_at "$(date -u +%Y-%m-%dT%H:%M:%SZ)" --rawfile body "$notes" \
  '{tag: $tag, setup: $setup, size: $size, sha256: $sha256, portable: $portable, commit: $commit, published_at: $published_at, body: $body}' > "$tmp/latest.json"
printf '%s\n' '# Nightly builds' '' "Newest: **$tag**, built from the latest change on main. Less tested than a release." '' \
  "- [Installer]($setup)" "- [Portable zip]($zip)" '' 'The launcher installs these by itself when **Updates from** on its Options page is set to Nightly builds.' > "$tmp/README.md"

export GIT_INDEX_FILE="$tmp/index"
add() { git update-index --add --cacheinfo "100644,$(git hash-object -w --no-filters "$1"),$2"; }
# The build before stays for one more round: GitHub serves these files from a cache, so a launcher can be a few minutes behind.
if git fetch -q --depth 1 origin "$branch" 2>/dev/null; then
  for name in $(git show FETCH_HEAD:latest.json | jq -r '.setup, .portable' | tr -d '\r'); do
    blob="$(git ls-tree FETCH_HEAD "$name" | awk '{print $3}')"
    if [ -n "$blob" ]; then git update-index --add --cacheinfo "100644,$blob,$name"; fi
  done
fi
add GoldRunUnleashed-win64-setup.exe "$setup"
add GoldRunUnleashed-win64-portable.zip "$zip"
add "$tmp/latest.json" latest.json
add "$tmp/README.md" README.md
commit="$(GIT_AUTHOR_NAME=github-actions GIT_AUTHOR_EMAIL='41898282+github-actions[bot]@users.noreply.github.com' GIT_COMMITTER_NAME=github-actions GIT_COMMITTER_EMAIL='41898282+github-actions[bot]@users.noreply.github.com' git commit-tree "$(git write-tree)" -m "$tag")"
git push -q -f origin "$commit:refs/heads/$branch"
rm -rf "$tmp"
