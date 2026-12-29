<h1 align="center">Super Mario Galaxy 2 for PlayStation 3</h1>

<p align="center">
  <a href="https://discord.gg/RJD3N5F3x9"><b>Join our Discord</b></a> for help, news and feedback
</p>

Super Mario Galaxy 2 on the PlayStation 3. It isn't an emulator: the Wii and the PS3 both have PowerPC processors, so the game's own code runs directly on the console.

## How you can help

Play a level or two, then [open an issue](https://github.com/jpolo1224/smg2-ps3/issues) with:

- **Your console:** model, and whether it runs CFW or HEN.
- **What you saw:** whether it was smooth or slow, and in which galaxy. Crashes, freezes, wrong colors, missing objects and sound problems are all worth reporting.
- **The log file:** `dev_hdd0/game/SMG2PS301/USRDIR/log.txt`. It holds the timings I need to make the game faster on a real PS3. Copy it before you start the game again, because every start writes a new one.

"It worked fine" is useful too!

## What's in it

- **Set up from USB.** Put your game's files on a USB drive, start the game, and it copies them to the console with a progress bar. You only need the drive once.
- **720p widescreen,** with a 60 FPS target.
- **The whole game's controls on a PS3 controller.** The right stick moves the pointer, and one button does the spin.
- **A second player.** Connect a second controller and press any action button to join as the Luma that helps Mario.
- **Tilt on the left stick,** for rolling on the Star Ball and gliding with Fluzzard.
- **A settings menu.** Press Select + Start to change the language, volume, buttons, pointer and vibration.
- **HD texture packs.** The game converts them to the PS3's own texture format and keeps the result.
- **A check of your game files.** A damaged file is named, so it can't leave you stuck on a loading screen.
- **English, French and Spanish.** The game follows your console's language, or you can choose one.

## What you need

- A PlayStation 3 that can run homebrew, or [ARMSX3](https://github.com/ARMSX2/ARMSX3) on Android.
- Your own copy of Super Mario Galaxy 2, **US version (SB4E01)**. The game is not included.
- [Dolphin](https://dolphin-emu.org) on a computer, to extract the disc.
- About 1.4 GB of free space on the console, and a USB drive formatted as FAT32.

## How to play

1. Install `smg2-ps3.pkg` like any other package.
2. In Dolphin, right-click the game and choose **Properties**. In the **Filesystem** tab, right-click the disc and extract all of it.
3. Copy the extracted folder to a USB drive. It has the folders `sys` and `files` in it, and its name doesn't matter.
4. Plug the drive in and start the game.

**Why not the ISO itself?** Wii discs are encrypted, and the port doesn't include Nintendo's keys. Dolphin extracts the disc for you, and you only have to do it once.

## HD textures

1. Get the **DDS** version of a pack made for Dolphin. PNG packs don't work. If it isn't a `.zip`, extract it and pack it again as one.
2. Put the zip in a folder named `smg2` on a USB drive.
3. Start the game with the drive plugged in and choose **Yes** when it asks.

You can turn them off and on in the settings (Select + Start).

## Controls

| Button | What it does |
| --- | --- |
| Left stick | Move, roll the Star Ball, steer Fluzzard |
| Right stick | Move the pointer (press it in to center) |
| Cross | Jump, OK |
| Square | Spin |
| Circle, R1 or R2 | Shoot Star Bits |
| L1 or L2 | Crouch |
| Triangle | Camera behind Mario |
| D-pad | Turn the camera |
| Start | Pause |
| Select + Start | Settings |

**Player two** helps as the Luma:

| Button | What it does |
| --- | --- |
| Right stick | Aim the P2 star |
| Cross | Freeze an enemy, OK |
| Square | Spin |

On the title screen, press Cross and Circle together. You can change the buttons in the settings. **Move with**, on the Sticks page, moves Mario with the D-pad instead of the left stick.

## About the code

No game file is in this repository. The game's code is translated on your own computer from your own disc.

HD texture packs are read with code from [sms-pc-port](https://github.com/chasem-dev/sms-pc-port) by chasem-dev and contributors (MIT) and bcdec (MIT).

`ps3/gx` is the renderer of [mkwps3](https://github.com/rooklz/mkwps3) by rooklz, with changes. Licence: GPL-3.0 or later (LICENSE), other notices are next to the files they are about.

What the program knows about its game comes from [Garigari](https://github.com/SMGCommunity/Garigari) (names and addresses, CC0) and [Faceship](https://github.com/tangerineturtle1/Faceship) (GPL-3.0: the controller, the sound program, the parts that are skipped). The sound program (`ps3/src/dac.cpp`) also follows [Dolphin](https://github.com/dolphin-emu/dolphin)'s (GPL-2.0 or later). `tools/dac/check.sh` compares it with Faceship's.

## Thank you

To tangerineturtle1 for [Faceship](https://github.com/tangerineturtle1/FaceShip), to the [Garigari](https://github.com/SMGCommunity/Garigari) project, to rooklz for the renderer of [mkwps3](https://github.com/rooklz/mkwps3), to the Dolphin team, and to the PS3 homebrew community behind PSL1GHT. None of this would exist without them.

This is a free fan project, not affiliated with or endorsed by Nintendo or Sony.
