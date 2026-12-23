#!/usr/bin/env bash
# Refuses commits that contain files which look like game data or game-derived code.
# Runs on staged files. Install with: git config core.hooksPath .githooks
set -u

blocked_ext='apk|apkm|xapk|aab|obb|so|tex|unity3d|assets|resS|bundle|dat'
blocked_name='global-metadata|libil2cpp|libunity|Assembly-CSharp|\.il2cpp\.'
max_bytes=$((5 * 1024 * 1024))

fail=0
while IFS= read -r f; do
  [ -z "$f" ] && continue
  lower=$(printf '%s' "$f" | tr 'A-Z' 'a-z')
  if printf '%s' "$lower" | grep -Eq "\.(${blocked_ext})$" || printf '%s' "$f" | grep -Eq "${blocked_name}"; then
    echo "BLOCKED (looks like game data): $f"
    fail=1
    continue
  fi
  if [ -f "$f" ]; then
    size=$(wc -c < "$f")
    if [ "$size" -gt "$max_bytes" ]; then
      echo "BLOCKED (over 5 MB, is it really your own file?): $f"
      fail=1
    fi
  fi
done < <(git diff --cached --name-only --diff-filter=AM)

if [ "$fail" -ne 0 ]; then
  echo
  echo "Commit refused. Game files and anything derived from them belong in work/, never in the repo."
  exit 1
fi
exit 0
