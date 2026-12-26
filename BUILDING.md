# Building and development

This file is for people working on the project. If you just want to play, see [README.md](README.md).

## Ground rules

- The repo contains only original tools and original runtime code.
- Nothing from the game is ever committed: no APKs, extracted assets, dumps, game libraries or generated code. Everything derived from an APK lives under `work/`, which is git-ignored.
- A pre-commit hook refuses commits that look like game data. Enable it once per clone:

      git config core.hooksPath .githooks

- Avoid the original game's and publisher's names, logos and art in code, docs and UI.
- The only thing built and published by CI is the **launcher/manager** (as a GitHub Release). The game itself is never built or published by CI. It always runs from the player's own APK on the player's machine.

## How it works

The runtime loads the game's original ARM64 libraries (`libil2cpp.so`, `libunity.so`) from the player's APK and runs them on Windows through a CPU translator (Dynarmic). The project supplies its own stand-ins for the Android and engine surface the libraries expect: libc and threads, Java/JNI, graphics (EGL/GLES through ANGLE), audio and input. Services hooks (ads, purchases, server config), the settings overlay, the mod system and Discord presence sit on top.

More in [docs/install-layout.md](docs/install-layout.md) (the player-side folder layout and file hygiene rules).

## Repository layout

| Folder | Purpose |
| --- | --- |
| `runtime/` | C++ loader: ELF mapper, CPU translator interface and Dynarmic backend, libc/file/thread stand-ins, Java VM stand-in |
| `launcher/` | The launcher and installer (not started) |
| `modding/` | Mod format, `.tompack` spec, sample mods (not started) |
| `tools/` | Local tools: `dump-check` (C#, inspects your libraries) |
| `docs/` | Design notes |
| `packaging/` | Installer script, release notes template, the README that goes in the portable zip |
| `resources/` | Icon and banner |
| `scripts/` | Repo maintenance scripts |
| `work/` | Local only, git-ignored: your APK and everything generated from it |

## Build (runtime)

Needs CMake 3.20+, a C++20 compiler, Ninja or Visual Studio, and Boost headers (Dynarmic needs them). Dynarmic is fetched by CMake at configure time at a pinned commit and is never committed here.

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build

Extract the libraries and data from your own APK into `work/` yourself. Do not commit them.

## Status

| Stage | State |
| --- | --- |
| ELF loading, relocations, imports | done |
| CPU translator (Dynarmic), about 1.2 G guest instr/s | done |
| libc, file, thread stand-ins, guest threads | done |
| `il2cpp_init` through the translator | done |
| libmain/libunity load, JNI start-up, `initJni` (Java VM stand-in) | done |
| Java stand-ins (class loader, activity, surface), graphics (ANGLE), audio, input | next |
| Services hooks, settings overlay | not started |
| Launcher, mod system, Discord presence | not started |

## Housekeeping

Remove files that are no longer needed as soon as a stage supersedes them (history keeps them). Keep built and player-facing folders clean, as described in `docs/install-layout.md`.

## Releases and the installer

Three workflows build the launcher and player into a portable zip and an installer (Inno Setup, script in `packaging/installer.iss`), with notes written by `scripts/release-notes.sh`. The launcher's **Updates from** setting picks which of them it follows.

| Workflow | Started | Version | Published as |
| --- | --- | --- | --- |
| `nightly` | every push to `main` | `v1.0.1-nightly.<time>` | the files of one rolling pre-release tagged `nightly`, replaced each time (`scripts/publish-nightly.sh`) |
| `pre-release` | by hand | `v<version you type>-prerelease.<time>` | a GitHub pre-release tagged `pre-v<version>-prerelease.<time>`; patch notes from `packaging/pre-release-notes.md` |
| `stable` | by hand, with a version number | `v1.0.1` | the latest GitHub release, with the update log from `packaging/update-log.md` (edit that first) | The notes always open with the game version the launcher accepts, read from `launcher/core/installer.cpp`, so change it there when supporting a new game build.

Local builds pass `-DGRU_VERSION=dev` implicitly and never offer updates. To try the updater, build with `-DGRU_VERSION=v0.0.1-nightly.20000101000000`.
