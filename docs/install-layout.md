# Install layout and file hygiene

A player who opens the folder should see a small, obvious structure.

## What a player downloads

Two downloads from Releases:

- **Setup** (`GoldRunUnleashed-win64-setup.exe`): installs for the current Windows account (no administrator needed) into `%LOCALAPPDATA%\Programs\Gold Run Unleashed`, adds a Start menu entry and an uninstaller. The launcher updates itself from Releases. Your game, mods, saves and settings live in `%LOCALAPPDATA%\Gold Run Unleashed` (same layout as below), so updating and uninstalling never touch them.
- **Portable zip** (`GoldRunUnleashed-win64-portable.zip`): unzip anywhere. No registry entry. It tells you when an update is out but does not install one.

The installed copy is recognised by a `GoldRunUnleashed.install` file next to the launcher. Delete it to run that folder as a portable copy.

Release tags are `v<version>` for stable releases and `v<next version>-nightly.<date and time>` for nightlies (Brisbane time), for example `v1.0.1-nightly.20261224073500` after `v1.0.0`. GitHub sorts releases by version, so nightlies are listed above the stable release they follow. Their files are called `GoldRunUnleashed-nightly-win64-...`. The launcher offers updates from the channel chosen in Options, which follows the kind of build you installed by default.

## Layout

    GoldRunUnleashed/
      GoldRunUnleashed.exe    the launcher and manager
      README.txt              one page: what this is, how to start, where things live
      runtime/                the loader and its libraries, nothing else
      game/                   the player's own APK files, a small manifest, and unpacked/ (rebuilt from the APK if missing)
      assets/                 looks, icons and loading screens taken from other versions, one folder per version; only created when an APK is added on the Assets tab
      mods/                   installed .tompack files, one per mod
      saves/                  game saves
      backups/                the saves an import replaced; only created by the first import
      settings/               launcher and graphics settings as plain JSON
      logs/                   recent logs only
      cache/                  rebuildable data, safe to delete

## Rules

- Nothing loose: the only top-level files are the executable and the README.
- Each folder has one purpose and a plain, descriptive name. No temporary or version-numbered folders are left behind.
- Anything the launcher can rebuild lives in `cache/`, is size-capped, and is recreated on demand.
- Logs are bounded: old files are removed automatically.
- The player's APK is stored once, in `game/`, and is never uploaded or redistributed. APKs of other versions are only read: what can be used is copied to `assets/`, with a note of where the APK was so that it can be read again. While such a look is chosen, `cache/assets.apk` holds the game's data with it put in, and the player reads that instead.
- Uninstalling the portable copy means deleting the folder. The installed copy uses Windows' Apps list and leaves your data folder alone.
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
