# Install layout and file hygiene

A player who opens the folder should see a small, obvious structure.

## What a player downloads

One portable zip from Releases, named `GoldRunUnleashed-<version>-win-x64.zip`. Unzip it anywhere. There is no installer and no registry entry.

## Layout

    GoldRunUnleashed/
      GoldRunUnleashed.exe    the launcher and manager
      README.txt              one page: what this is, how to start, where things live
      runtime/                the loader and its libraries, nothing else
      game/                   the player's own APK files and a small manifest with their hashes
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
