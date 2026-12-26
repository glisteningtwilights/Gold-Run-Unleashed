<p align="center">
    <img src="https://raw.githubusercontent.com/glisteningtwilights/Gold-Run-Unleashed/refs/heads/main/resources/banner.png" width="512"/>
</p>
<p align="center">
  <a href="https://github.com/glisteningtwilights/Gold-Run-Unleashed/releases">
    <img src="https://img.shields.io/github/downloads/glisteningtwilights/Gold-Run-Unleashed/total" alt="Downloads">
  </a>
  <a href="https://discord.gg/qMBw89yzd2">
    <img src="https://img.shields.io/discord/1583210691106578475" alt="Discord">
  </a>
</p>


Gold Run Unleashed is an unofficial PC port for Talking Tom Gold Run through a compatibility layer. This build supports Native GPU, higher quality graphics, widescreen mode with more on its way! Please feel free to join our small [Discord](https://discord.gg/qMBw89yzd2) server for the project!

**This project is not affiliated with or endorsed by Outfit7, supply your own game & assets.**  

## How to Install

1. Download the launcher from the releases tab, you can get a setup or the portable version. To try newer, less tested builds, set **Updates from** on the launcher's Options page to Pre-releases or Nightly builds.
2. Open the launcher and on the home page select your APK/APKM file. The APK version needed will always be listed in the latest release notes.
3. Configure your game's settings & install any mods you may want.
4. Launch the game and it should work correctly.

_If you have any issues, please open an issue and attach the latest log which can be found via a button on the home page._  

## Controls

**Keyboard:**
| Action | Keybind |
| --- | --- |
| Move | WASD / Space / Arrow Keys |
| UI Navigation | WASD / Space / Enter |
| Pause/Close | ESC |
| Switch Tabs | Q / E |
| Head Start | H |
| Hit Roy Rakoon | R |
| Select Character/Mobility | B |

**Controller:**
| Action | Keybind |
| --- | --- |
| Move & UI Navigation | Left Joystick / DPAD / A |
| Pause/Close | B / Start  |
| Switch Tabs | LB / RB |
| Head Start | Y |
| Hit Roy Rakoon | X |
| Select Character/Mobility | X |

## Save Backups

**Save backups** on the launcher's home page opens your list of backups. **Back up now** adds one, with a name if you like, **Load** goes back to one and **Delete** sends one to the Recycle Bin. **Export current save** and **Import save file** move your progress to or from a `.zip` anywhere on your computer. Close the game first. Loading a backup replaces your current progress, but a copy of it is added to the list in case you want it back.

<!-- Back when the debug menu is finished and in releases (g_has_debug_menu in launcher/app/main_win.cpp), with "| Debug Menu | F1 |" in the keyboard table:

## Debug Menu

Turn on **Debug menu** on the launcher's Options page, then press **F1** in the game. A menu opens over it where you can give yourself gold bars, diamonds, dynamite, event tokens and power-ups, or change the score multiplier and high score. The **Items** tab gives you a character, bike or skateboard you do not have yet. During a run, the **Summon** tab puts the tunnel to a side world of your choice on the road ahead, or starts a raccoon chase or boss fight (and skips the boss fight from the truck to the plane). The **Diagnostics** tab shows the frame rate and what the game is using of your graphics card, processor and memory. **F1** or **Esc** closes it, and you can drag it by its title bar. Changes made in the menu cannot be undone, so make a backup first (see Save Backups) if you want to be able to go back.
-->

## Requirements

- Windows 10 or 11, 64-bit
- A GPU with up-to-date drivers
- Your own copy of the supported game APK, the required version will always be listed in the latest release notes.

Your APK is stored once, in `game/`, and is never uploaded or copied anywhere else.  
Other operating systems may be considered in the future, for now windows is the only supported OS.

## AI Disclosure
Claude has been heavily used for the development & some of the documentation of this project, it read through files and built the code around the launcher and the port. 
However, AI is not behind the project's scope or what it aims to achieve and it is not behind the play testing. Every feature, custom art/asset, bug, quirk & inaccuracy has been found and decided by real people and not a machine that wouldn't have a clue how this game is meant to behave. All of the human input is what leads to the creation of this project, without that input this game would be a buggy barely functional mess and it would lack a lot of the features it has.

I understand there are a lot of fully anti-AI people out there who will turn their heads the moment they can sense AI usage, however I personally believe AI can be a very useful tool for projects like this as many projects like this would take a heavy load of effort and time that most people just don't have anymore. I am personally against AI art, music, stories, etc. However an AI writing or assisting in the programming of a project is okay in my eyes and that's why it was used in this project. I fully understand if you don't want to use this project purely for that, it is your choice at the end of the day.
