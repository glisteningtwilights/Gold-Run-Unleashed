# Install layout and file hygiene

A player who opens the folder should see a small, obvious structure.

## What a player downloads

One portable zip from Releases, named `GoldRunUnleashed-<version>-win-x64.zip`. Unzip it anywhere. There is no installer and no registry entry.

## Layout

    GoldRunUnleashed/
      GoldRunUnleashed.exe    the launcher and manager
      README.txt              one page: what this is, how to start, where things live
      runtime/                the loader and its libraries, nothing else
      game/                   the player's own APK files, a small manifest, and unpacked/ (rebuilt from the APK if missing)
      mods/                   installed .tompack files, one per mod
      saves/                  game saves and exported backups
      settings/               launcher and graphics settings as plain JSON
      logs/                   recent logs only
      cache/                  rebuildable data, safe to delete

## Rules

- Nothing loose: the only top-level files are the executable and the README.
- Each folder has one purpose and a plain, descriptive name. No temporary or version-numbered folders are left behind.
- Anything the launcher can rebuild lives in `cache/`, is size-capped, and is recreated on demand.
- Logs are bounded: old files are removed automatically.
- The player's APK is stored once, in `game/`, and is never copied elsewhere, uploaded or redistributed.
- Uninstalling means deleting the folder.
- If the folder sits somewhere that cannot be written to, saves and settings fall back to the player's local app data folder, and the launcher says so.
- Release zips contain no debug symbols or build leftovers. Those are separate, optional downloads.
- Settings files are human-readable and hand-editable.

## Inside game/

    game/
      base.apk                your APK, copied once
      split_arm64.apk         the arm64 library package from your bundle
      manifest.json           version, package name and hashes
      unpacked/               libraries and data taken from your APK; safe to delete, the launcher rebuilds it

## Settings files

`settings/graphics.json`: graphics API, window mode, window ratio (`phone` 9:16, `tablet` 3:4, `desktop` 16:9, or `unlocked`), size multiplier, vsync and frame limit.
`settings/launcher.json`: Discord presence (on by default), purchases (off by default) and ads mode.
