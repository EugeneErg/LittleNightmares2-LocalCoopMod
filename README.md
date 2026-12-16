# LN2Couch — Local Couch Co-op for Little Nightmares II Enhanced

[![UE4SS](https://img.shields.io/badge/built%20with-UE4SS-blue)](https://github.com/UE4SS-RE/RE-UE4SS)

**Play Little Nightmares II Enhanced with two players on one PC: one screen, two gamepads.**

<p>
<a href="https://www.youtube.com/watch?v=QTNjY0iAIcU"><img src="media/video1.jpg" width="49%" alt="Watch the video"></a>
<a href="https://www.youtube.com/watch?v=O4pxR_3Duz0"><img src="media/video2.jpg" width="49%" alt="Watch: two players, 10 minutes"></a>
</p>

| ![Mono catches Six in a long jump](media/shot_catch.jpg) | ![Split screen: top and bottom](media/shot_split_tb.jpg) | ![Split screen: left and right](media/shot_split_lr.jpg) |
|:-:|:-:|:-:|
| Mono catches Six in a long jump | Split screen: top and bottom | Split screen: left and right |

In the game Six is always the AI companion. With LN2Couch a second person on the same PC takes over Six with their own gamepad, and the screen splits only when the heroes are apart.

**One game, one Steam account.** No second copy of the game and no second window: the mod adds Player 2 inside a single running game.

> **Alpha.** The mod is playable, but some scenes still have rough edges (see [Known issues](#known-issues)).

[Русская версия](README_RU.md)

---

## Features

### Two real players
- **Player 2 plays Six with their own gamepad**, using the game's standard controls: walk, run, crouch, jump, grab, carry and throw items, push and pull, climb and hang.
- **Boosting each other.** At the places where the game has a boost, hold the grab button (RT). Whoever holds it first gives the boost, the other jumps. Either hero can give the boost.
- **Catching each other in long jumps.** At the places where the game has a long-jump catch, hold the grab button: your hero steps to the edge and holds out their hands. The other player jumps towards them and is caught with the game's own animation. Either hero can catch.
- **Heavy objects need both of you,** as in the game: one hero alone cannot drag what needs two.
- **Level events react to both heroes.** Triggers, doors and scripted moments work when either hero reaches them.

### Enemies and death
- **Enemies hunt both of you.** In the single-player game enemies only go after Mono. With LN2Couch they chase, grab and shoot whichever hero is closer, Six included.
- **Six can die,** like Mono: from enemies, shots and falls, with the same death scenes as Mono. She falls into pits with a scream, like Mono. After either hero dies, the game restarts the checkpoint, both heroes appear asleep, and Player 2 wakes Six with any button on their gamepad.

### Camera, screen and sound
- **Shared screen when you are together, split screen when you are apart.** When the heroes are in different places, the screen splits; walk back together and it merges again.
- **Split direction to taste:** Auto (by where the heroes are), top/bottom, left/right, always top/bottom, always left/right.
- **Sound for both.** Each hero hears their own surroundings, also when the screen is split.

### Convenience
- **Co-op menu** in the main menu and in the pause menu: turn Player 2 on or off, choose the split, turn on logs for bug reports.
- **The mod remembers** whether you play alone or together. Next time just load your save.
- **Checkpoint archive.** Every checkpoint you reach is kept with a thumbnail, and the game's Load menu lets you pick any of them.
- **Both heroes keep their places.** After loading, each hero stands at the nearest game spawn point in the room where they were when the game saved (Six at a Six spawn point, Mono at a Mono spawn point; if there is none, at the other hero's spawn point, otherwise where they stood). If the save happened mid-jump or mid-fall, the room of the checkpoint itself is used.
- **Speaks your language:** the mod's menu is in Russian or English, following the game's language.

## Requirements

- Little Nightmares II Enhanced for PC (Steam), Windows
- **Two gamepads** (XInput: Xbox-compatible), one per player
- Start a regular single-player game. The mod hands Six to Player 2.

## Installation

1. Download the mod: the latest release from **[Releases](https://github.com/EugeneErg/LittleNightmares2-LocalCoopMod/releases)**, or this repository (**Code → Download ZIP**).
2. Open the game folder and go to `Helios\Binaries\Win64` (the folder that contains `Little_Nightmares_II_Enhanced-Win64-Shipping.exe`).
3. Copy the **contents** of the mod's `Win64` folder there: `dwmapi.dll` and the `ue4ss` folder. Replace files if asked.

```text
Helios\Binaries\Win64\
├── Little_Nightmares_II_Enhanced-Win64-Shipping.exe
├── dwmapi.dll        ← from the mod
└── ue4ss\            ← from the mod
```

4. Start the game. The main menu now has a **Co-op** item — the mod is working.

**To uninstall,** delete `dwmapi.dll` and the `ue4ss` folder.

## How to play

1. Connect both gamepads before starting the game.
2. In the main menu (or the pause menu), open **Co-op** and turn on **Two players**.
3. Start or load a single-player game. Player 2 takes Six as soon as both heroes are on screen.
4. Play. Player 1 is Mono on the first gamepad, Player 2 is Six on the second.

## Settings

Everything is in the **Co-op** menu (main menu or pause menu):

| Option | Values |
|---|---|
| Two players | on / off (remembered between sessions) |
| Split screen | Auto / Top and bottom / Left and right / Always top and bottom / Always left and right |
| Logs (for debugging) | on / off |

Settings are stored in `ue4ss\Mods\LN2Couch\coop_settings.txt`.

## How it works

LN2Couch is a Lua mod running on [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS), with a small native helper (`ue4ss/Mods/LN2Couch/native/ln2couch.dll`, source next to it). It does not change any game files.

```text
Before:  Player 1 ─ PlayerController ─ Mono
                    AI controller    ─ Six (companion)

After:   Player 1 ─ PlayerController 1 ─ Mono
         Player 2 ─ PlayerController 2 ─ Six   (AI controller suspended)
```

- A second local player is created inside the running game and takes over Six. The game reads only one gamepad, so a small helper script (`pad_reader.ps1`) reads the second one and passes it to the mod.
- The game is written for one player: enemies, level scripts and objects ask "who is the player" and always get Mono. The mod answers these questions with the hero that matters (for an enemy, the closer hero), so the game itself treats both heroes as players.
- Boosts and catches are played with the game's own animations for whichever hero gives the boost or catches.
- Split screen uses the engine's own two-player viewports.
- The checkpoint archive is kept by `save_keeper.ps1` in the `LN2Saves` folder next to the game.

## Known issues

- Some animations look wrong in a few places.
- Some scripted scenes are still written for the AI Six; if Six gets stuck, open the Co-op menu and turn Two players off and on.

## Compatibility

Mod version: **v0.9.85 (alpha)**.

Works with any PC build of Little Nightmares II Enhanced: the helper finds what it needs in the game executable by byte patterns, not by fixed addresses. Tested on the Steam version of Little Nightmares II Enhanced (December 2026) with this game executable:

| | |
|---|---|
| File | `Helios\Binaries\Win64\Little_Nightmares_II_Enhanced-Win64-Shipping.exe` |
| Size | 90 082 816 bytes |
| Date | 9 October 2025 |
| Engine | Unreal Engine 4.26 |

The game itself reports version 1.0.0.0 for every build, so compare the file size and date.

On start the mod writes one line to `ue4ss\UE4SS.log`: `[LN2Couch] совместимость с игрой: 64/64 — всё найдено` means everything was found. If the numbers differ, your build is different and some features are switched off. The mod then writes `ue4ss\Mods\LN2Couch\compat_report.txt` (what was not found and similar places in your executable). Please attach that file and `UE4SS.log` to an issue, and we will add your build.

## Troubleshooting

- **The game does not start or there is no Co-op item in the main menu.** Check that `dwmapi.dll` and `ue4ss` are directly inside `Win64`, not in `Win64\Win64`.
- **Player 2's gamepad does nothing.** Connect both gamepads before starting the game. The first gamepad is Player 1, the second is Player 2.
- **Something broke.** In the Co-op menu turn on **Logs (for debugging)**, reproduce the problem and attach `ue4ss\UE4SS.log` and `ue4ss\Mods\LN2Couch\trail.txt`; after a crash, also the newest `crash_*.dmp` from the `ue4ss` folder.

## Reporting bugs

[Open an issue](https://github.com/EugeneErg/LittleNightmares2-LocalCoopMod/issues/new/choose) and include what you did, what happened, where in the game, and the log files listed above.

## Credits

- **LN2Couch** by [EugeneErg](https://github.com/EugeneErg)
- [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS), MIT license (included in `ue4ss/LICENSE`)

## Disclaimer

Unofficial fan-made modification. Not affiliated with or endorsed by Bandai Namco Entertainment or Tarsier Studios. Little Nightmares is a trademark of its respective owners. You need a legitimate copy of the game. Use at your own risk.
