<p align="center">
    <img src="https://raw.githubusercontent.com/glisteningtwilights/Gold-Run-Unleashed/refs/heads/main/GoldRunUnleashed.png" width="512"/>
</p>

---

Gold Run Unleashed is an unofficial Windows Port of Talking Tom Gold Run on Android and features native GPU & modding support.

## How this project is meant to work

- This repo contains only original tools and original runtime code.
- You supply your own copy of the game's APK. Nothing from the game is ever committed or distributed.
- Everything derived from the APK (extracted assets, dumps, generated code) is produced on your machine inside `work/`, which is git-ignored.
- A pre-commit hook refuses commits that look like game data. Enable it once per clone:

      git config core.hooksPath .githooks

## Layout

| Folder | Purpose |
| --- | --- |
| `docs/` | Design spec, findings, modding documentation |
| `tools/` | Local tooling that turns your APK into build inputs |
| `runtime/` | Hand-written runtime layer (renderer interface, services, registry, mod loader) |
| `launcher/` | The launcher and installer |
| `modding/` | Mod format, `.tompack` spec, sample mods |
| `scripts/` | Repo maintenance scripts |
| `work/` | Local only and git-ignored: your APK and everything generated from it |
