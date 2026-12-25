#!/usr/bin/env bash
# Builds the portable release folder and zip from an already-built tree (run inside MSYS2 UCRT64). usage: package-release.sh <build dir> <version>
set -euo pipefail
build="$1"; version="$2"; out="GoldRunUnleashed"; rm -rf "$out"; mkdir -p "$out/runtime"
cp "$build/launcher/GoldRunUnleashed.exe" "$out/"
cp "$build/runtime/GoldRun.exe" "$out/runtime/"
cp packaging/README.txt "$out/"
cp packaging/third-party.txt "$out/"
cp resources/banner.png "$out/runtime/banner.png"
# the graphics layer (ANGLE) and whatever non-system DLLs the programs need
for dll in libEGL.dll libGLESv2.dll; do cp "$(dirname "$(command -v gcc)")/$dll" "$out/runtime/"; done
for exe in "$out/GoldRunUnleashed.exe" "$out/runtime/GoldRun.exe" "$out/runtime/libEGL.dll" "$out/runtime/libGLESv2.dll"; do
  ldd "$exe" | awk '/ucrt64|mingw64/ {print $3}' | while read -r d; do cp -n "$d" "$out/runtime/"; done
done
zip -qr "GoldRunUnleashed-win64-portable.zip" "$out"
echo "built GoldRunUnleashed-win64-portable.zip"
