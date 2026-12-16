<p align="center">
    <img src="https://raw.githubusercontent.com/glisteningtwilights/Gold-Run-Unleashed/refs/heads/main/GoldRunUnleashed.png" width="512"/>
</p>

---

Gold Run Unleashed is an unofficial Windows Port of Talking Tom Gold Run on Android and features native GPU & modding support. It runs the game from **your own copy** of the Android APK. This project contains no game files and never will.

> **Status: in development.** Nothing here is playable yet. The sections below describe what the finished project is meant to do. Items marked *(planned)* are not built yet. Progress is tracked in [BUILDING.md](BUILDING.md).

Not affiliated with or endorsed by the game's publisher. You need to own the game and supply your own APK.

## What you get

- **A Windows build that uses your graphics card directly** *(planned)*, with a graphics API setting in the launcher.
- **A launcher** *(planned)* with a Play button, graphics settings, a mod list and mod import. It also sets the game up for you from your APK.
- **Settings inside the game** *(planned)*, in the game's own style, including graphics options and save import/export.
- **Mods** *(planned)*: custom character skins, levels, movement items, menus and events, shared as single `.tompack` files. Details below.
- **Offline-friendly services** *(planned)*: purchases are off by default, and ads can be skipped. Both are optional toggles in the launcher.
- **Discord Rich Presence** *(planned)*: on by default, one switch to turn it off.

## Setup *(planned)*

1. Download `GoldRunUnleashed-<version>-win-x64.zip` from the Releases page and unzip it anywhere. There is no installer.
2. Run `GoldRunUnleashed.exe`.
3. When asked, point the launcher at your own APK (an `.apk`, or an `.apkm` bundle). The launcher checks that it is the supported version and sets up the game on your machine.
4. Press **Play**.

To uninstall, delete the folder.

### Requirements

- Windows 10 or 11, 64-bit
- A GPU with up-to-date drivers
- Your own copy of the supported game APK. The exact version is listed in each release's notes.

## Your folder

Everything lives in one tidy folder. Nothing is spread across your system.

    GoldRunUnleashed/
      GoldRunUnleashed.exe    the launcher
      README.txt              a short how-to
      runtime/                the program files
      game/                   your APK and a small manifest
      mods/                   installed mods, one file each
      saves/                  your saves and exported backups
      settings/               plain-text settings you can edit by hand
      logs/                   recent logs
      cache/                  safe to delete at any time

Your APK is stored once, in `game/`, and is never uploaded or copied anywhere else.

## Graphics settings *(planned)*

- **Graphics API**: choose between the common APIs. There is also an optional compatibility mode that translates the game's mobile graphics calls, for use if something misbehaves.
- Resolution, fullscreen mode, frame limit and quality options.

## Saves *(planned)*

Import and export save backups from the launcher or from the in-game settings screen.

## Modding *(planned)*

Mods are single `.tompack` files. Drop them in `mods/` or import them from the launcher.

- **Never contains the game's assets.** A mod only ships what its author made. To use something from the base game, a mod refers to it by ID (for example `base:character.tom`) and the game loads it from your own APK.
- **Each mod has its own namespace**, so mods cannot clash with each other.
- **Replacing base content** (for example a texture or level) is allowed only if the mod declares it. If a mod tries to replace base content without declaring it, or you have replacement turned off, the mod will not load and you get a clear error. Mods that replace base content are labelled in the mod list.
- **The mod list** shows a 128×128 icon for each mod, its dependencies and its load order.
- **What mods can add**: character skins, levels (including unlockable or random ones), props, movement items such as gliders and skateboards, custom menus, and events. Simple movement items need no code. Advanced ones can use small sandboxed Lua scripts.
- **A mod authoring tool and full docs** will be provided, including ID lists generated on your machine from your own APK.

## In-app purchases and ads *(planned)*

- **Purchases** are disabled by default. A toggle lets you claim items for free in single-player.
- **Ads** have an offline mode, or an instant-reward mode. The button text is plain ("Get reward"), not "Watch ad".

## Help

If something goes wrong, look in `logs/` and open an issue with the log attached. Please do not attach your APK or any game files.

## Building from source, contributing, project layout

See [BUILDING.md](BUILDING.md).
