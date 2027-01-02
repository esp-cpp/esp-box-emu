# esp-box-emu

<table style="padding:10px">
    <tr>
        <td><img src="./logo/logo.jpeg" alt="Logo" width="250" height="250"></td>
        <td><img src="./images/gbc_2023-Dec-17_06-18-11PM-000_CustomizedView36611443813.png" alt="Rendering" height="250"></td>
    </tr>
</table>

[![Release](https://img.shields.io/github/v/release/esp-cpp/esp-box-emu?sort=semver)](https://github.com/esp-cpp/esp-box-emu/releases)
[![License](https://img.shields.io/github/license/esp-cpp/esp-box-emu)](./LICENSE)
[![Build](https://github.com/esp-cpp/esp-box-emu/actions/workflows/build.yml/badge.svg)](https://github.com/esp-cpp/esp-box-emu/actions/workflows/build.yml)
[![Platform: ESP32-S3](https://img.shields.io/badge/platform-ESP32--S3-red)](https://www.espressif.com/en/products/socs/esp32-s3)
[![Web console](https://img.shields.io/badge/web%20console-esp--cpp.github.io%2Fesp--box--emu-blue)](https://esp-cpp.github.io/esp-box-emu/)

> A pocket-sized, Game Boy-style retro **emulation handheld** built around the
> ESP32-S3-BOX. Drop in a micro-SD card of ROMs and play NES, Game Boy / Color,
> Master System / Game Gear, Genesis, MSX and PICO-8 games — plus ports of
> **Doom**, **Dark Forces**, **Metal Gear Solid** and **Star Wars Episode I: The
> Phantom Menace** — on hardware you can 3D print and build yourself.

<p align="center">
  <img src="./images/hardware/handheld.webp" alt="The handheld filmed while it runs: the launcher goes through the consoles, then Sonic the Hedgehog 2 starts" width="35%">
  <img src="./images/hardware/highlights.webp" alt="Highlights, a minute and a half: the launcher, games of every console, the pause menu with its save slots, Doom, Dark Forces, The Phantom Menace, Metal Gear Solid, the settings and a firmware update on the handheld" width="52%">
</p>

> [!TIP]
> **Sister project: [tab5-emu](https://github.com/esp-cpp/tab5-emu)**, the
> same launcher, cores and web console on the M5Stack Tab5 (ESP32-P4, 5"
> 1280x720), which adds the Super Nintendo, the Game Boy Advance, the Sega
> 32X, ScummVM, a PC for Windows 95 games and native ports of Jedi Knight and
> Quake.
> The two share their emulator cores, web console and USB link as
> submodules, so a fix in one reaches the other. See
> [The esp-cpp handhelds](#the-esp-cpp-handhelds).

<!-- markdown-toc start - Don't edit this section. Run M-x markdown-toc-refresh-toc -->
**Table of Contents**

- [esp-box-emu](#esp-box-emu)
  - [Overview](#overview)
  - [Emulators](#emulators)
  - [Gallery](#gallery)
  - [The launcher](#the-launcher)
  - [Quick Start — Play It](#quick-start--play-it)
  - [Web Console](#web-console)
  - [Build the Hardware](#build-the-hardware)
  - [Build the Firmware](#build-the-firmware)
  - [ROMs and SD Card Setup](#roms-and-sd-card-setup)
    - [Boxart images](#boxart-images)
    - [cores.csv: which core plays which file](#corescsv-which-core-plays-which-file)
    - [metadata.csv format](#metadatacsv-format)
  - [Features and Roadmap](#features-and-roadmap)
  - [The esp-cpp handhelds](#the-esp-cpp-handhelds)
  - [References and Inspiration](#references-and-inspiration)
  - [License](#license)

<!-- markdown-toc end -->

## Overview

The ESP-BOX-EMU turns an [ESP32-S3-BOX or
ESP32-S3-BOX-3](https://github.com/espressif/esp-box) into a handheld retro game
console. A custom add-on board and 3D-printed shell wrap the BOX in a Game Boy
Color form factor — real d-pad and buttons, battery, haptics, and a micro-SD
slot — and the firmware runs a stack of emulators behind a polished LVGL
interface with boxart, save states, and settings.

**Highlights**

- 🎮 **Eight systems and engines** — NES, Game Boy / Color, Sega Master System
  / Game Gear, Sega Genesis, MSX 1/2 and PICO-8, plus ports of **Doom**,
  **Dark Forces**, **Metal Gear Solid** and **The Phantom Menace** — all with
  sound.
- 🧬 **Full-speed Genesis** — a custom **dual-core** port of gwenesis splits the
  emulation across both of the ESP32-S3's cores (CPU + video on one, the sound
  unit on the other) for full-speed Sega Genesis / Mega Drive *with* audio.
- ⚡ **No reboots** — every core and game loads on demand right from the menu, so
  you can jump between titles and even different systems without ever restarting
  the device.
- 🕹️ **Real controls** — d-pad, A/B/X/Y, Start/Select and volume buttons in a
  familiar Game Boy Color layout; the emulator is auto-selected from the ROM
  file extension.
- 💾 **Load from SD** — keep ROMs, boxart, and save states on a micro-SD card,
  and mount the card over USB-C as a mass-storage drive (TinyUSB MSC).
- 💤 **Save anywhere** — six save slots per game, each with an
  auto-generated screenshot shown in the pause menu. A game goes on from your
  last one when you start it again.
- 🔋 **Portable** — 1000 mAh LiPo battery with USB-C charging.
- 📳 **Haptics** — LRA haptic feedback (DRV2605), including in-game effects in
  Doom (weapon fire, taking damage, pickups, and more).
- 🖼️ **Polished UI** — an LVGL launcher with boxart, save counts and each
  console's colors, a console picker, settings (sound, brightness, display
  scaling, haptics) and a pause menu, shared with tab5-emu
  ([emu-ui](https://github.com/esp-cpp/emu-ui)).
- 🌐 **Web console** — plug into a computer and Chrome or Edge offers a control
  panel: watch and play the screen, manage games and boxart, browse the SD
  card, change settings, and update the firmware, with nothing to install. Its
  **Full flash** writes the newest published build from the browser, Android
  included.
- 🛠️ **Fully open hardware** — 3D-printable GBC-style case and an open PCB
  (Fusion/Eagle **and** [atopile](https://atopile.io) + [KiCad](https://kicad.org)),
  all included in this repo.

## Emulators

The right emulator is chosen automatically from each ROM's file extension, and
games load on demand **straight from the menu — no reboot required**. Pick a
title, play, then drop back to the menu and launch a different game (or a
completely different system) without ever restarting the device. Every core runs
with audio, and several offer an **Unlocked mode** (toggle with the **X** button)
that removes the frame-rate cap for maximum speed.

| System | Core | Unlocked mode | Notes |
| --- | --- | :---: | --- |
| NES | [nofrendo](https://github.com/espressif/esp32-nesemu) ¹ | ✅ | D-Pad / A / B / Start / Select |
| Game Boy / Color | [gnuboy](https://github.com/rofl0r/gnuboy) ¹ | ✅ | D-Pad / A / B / Start / Select |
| Sega Master System / Game Gear | [smsplus](https://github.com/ekeeke/smsplus-gx) ¹ | ✅ | D-Pad / A / B / Start / Select |
| Sega Genesis / Mega Drive | [gwenesis](https://github.com/bzhxx/gwenesis) ¹ | — | Full speed with sound; 6-button pad (A→B, B→A, C→Y); the 68000 clock (Normal / 125%) is in the pause menu |
| MSX 1 / 2 | [fmsx](https://fms.komkon.org/fMSX/) ¹ | — | D-Pad / A / B (fire buttons); Start = F1 (pause in Konami games); Select = on-screen keyboard; Y = fMSX menu |
| Doom | [prboom](https://prboom.sourceforge.net/) ¹ | — | Full speed with audio **and haptic feedback** |
| Dark Forces | [The Force Engine](https://theforceengine.github.io/) (via [BSzili's Amiga port](https://github.com/BSzili/TheForceEngine/tree/amiga)) ¹ | — | Software renderer, iMuse sound effects and OPL3 music; see [Dark Forces setup](#dark-forces-setup) |
| Metal Gear Solid (PlayStation) | [mgs_reversing](https://github.com/FoxdieTeam/mgs_reversing) + [psyz](https://github.com/Xeeynamo/psyz), native ¹ | — | Its decompiled code, compiled for this chip: no emulator. 12 to 24 frames a second of the game's 30, with music and speech; save states, and the game's own saves; see [Metal Gear Solid setup](#metal-gear-solid-setup) |
| Star Wars Episode I: The Phantom Menace (PlayStation) | [tpm-decomp](https://github.com/esp-cpp/tpm-decomp) + [psyz](https://github.com/Xeeynamo/psyz), native ¹ | — | Its decompiled code, compiled for this chip; Sony's libraries are read from your disc image and interpreted. 20 to 29 frames a second of the game's 30, with sound, music, speech and the movies; save states; see [The Phantom Menace setup](#the-phantom-menace-setup) |
| PICO-8 | [femto8](https://github.com/benbaker76/femto8) ¹ | — | `.p8` and `.p8.png` carts; D-Pad, A/Y = O, B/X = X, START = PICO-8 pause menu; save states; cartdata saves to `pico8/cdata/`; see [PICO-8 setup](#pico-8-setup) |

¹ An [emulator SDK](https://github.com/esp-cpp/emu-sdk) core: one file
(`nes.core`, `genesis.core`, `gb.core` / `gbc.core`, `sms.core` / `gg.core`, `msx.core`, `doom.core`, `pico8.core`, `darkforces.core`, `mgs.core`, `tpm.core`), built apart from the firmware against a versioned API, which runs
on any firmware build with that API's version (see
[Core files on the SD card](#core-files-on-the-sd-card)).

Every core is a submodule ([esp-cpp/nofrendo](https://github.com/esp-cpp/nofrendo),
[gnuboy](https://github.com/esp-cpp/gnuboy), [smsplus](https://github.com/esp-cpp/smsplus),
[gwenesis](https://github.com/esp-cpp/gwenesis), [fmsx](https://github.com/esp-cpp/fmsx),
[prboom](https://github.com/esp-cpp/prboom), [TheForceEngine](https://github.com/esp-cpp/TheForceEngine),
[femto8](https://github.com/esp-cpp/femto8), [mgs_reversing](https://github.com/esp-cpp/mgs_reversing) and
[tpm-decomp](https://github.com/esp-cpp/tpm-decomp) with
[psyz](https://github.com/esp-cpp/psyz)): the core plus its `port/` glue to
`BoxEmu`, shared with [tab5-emu](https://github.com/esp-cpp/tab5-emu). Each
`components/<core>/CMakeLists.txt` here is the board's wrapper for it
(requirements, compile flags, linker fragment).

> 🧬 **Full-speed Genesis on the S3.** The Genesis core ships with a custom
> **dual-core** modification of gwenesis that spreads the workload across both of
> the ESP32-S3's CPU cores: **core 0** runs the 68000 CPU and VDP (video), while
> **core 1** runs the sound unit (Z80 + YM2612 FM synth + PSG). Sound-chip writes
> are queued and applied in order on core 1, which lets Genesis / Mega Drive
> games run at full speed *with* audio — something a single core can't keep up
> with.

<details>
<summary><strong>Doom controls and haptics</strong></summary>

**Controls:** **A** fire / enter · **B** strafe / backspace · **X** use ·
**Y** weapon toggle · **START** escape · **SELECT** map.

**Haptic feedback** is triggered when you fire a weapon (varies by weapon), take
damage (scaled to the health/armor lost), interact with something (e.g. a door),
or pick up a weapon, ammo, health, armor, a power-up, or a key / card.
</details>

<details>
<summary><strong>Dark Forces controls</strong></summary>

**In a mission:** **D-pad** move / turn · **A** fire · **B** jump · **X** use ·
**Y** next weapon · **START** escape menu. Hold **SELECT** as a modifier:
**SELECT + Left/Right** strafe · **SELECT + Down** crouch · **SELECT + Up**
automap · **SELECT + A** secondary fire · **SELECT + B** headlamp ·
**SELECT + X** gas mask · **SELECT + Y** previous weapon · **SELECT + START**
night vision. Running is always on.

**Menus, briefings and cutscenes:** the **D-pad** moves a virtual mouse cursor,
**A** clicks, **START** is Enter, **B** is Escape (skips cutscenes) and **Y** is
Space. Quitting from the game's escape menu returns to the emulator menu.

**Typing an agent name:** hold **SELECT**: **Right** adds a letter, **Up/Down**
change the last letter, **Left** deletes it; release SELECT and press **START**
to confirm.

The emulator's own pause menu (touch button or START+SELECT) still works for
video scaling and save slots; save slots only work while in a mission.
</details>

## Gallery

Captured on the device over the USB link (`emulink screenshot`), at the
games' own resolution, scaled up.

| | | |
|:---:|:---:|:---:|
| <img src="./images/screenshots/nes-smb3.png" alt="Super Mario Bros. 3's world map on the NES core" width="100%"><br>**NES**: Super Mario Bros. 3 | <img src="./images/screenshots/gbc-links-awakening.png" alt="Link's Awakening DX's opening on the Game Boy Color core" width="100%"><br>**Game Boy Color**: Link's Awakening DX | <img src="./images/screenshots/genesis-sonic3.png" alt="Sonic 3's title screen on the Genesis core" width="100%"><br>**Genesis**: Sonic the Hedgehog 3 |
| <img src="./images/screenshots/sms-sonic.png" alt="Sonic the Hedgehog's first zone on the Master System core" width="100%"><br>**Master System**: Sonic the Hedgehog | <img src="./images/screenshots/gg-streets-of-rage-2.png" alt="Streets of Rage II's title screen on the Game Gear core" width="100%"><br>**Game Gear**: Streets of Rage II | <img src="./images/screenshots/msx-metal-gear-2.png" alt="Metal Gear 2's opening credits on the MSX core" width="100%"><br>**MSX**: Metal Gear 2: Solid Snake |
| <img src="./images/screenshots/doom.png" alt="Doom's first level" width="100%"><br>**Doom** (PrBoom) | <img src="./images/screenshots/dark-forces.png" alt="Dark Forces' agent menu" width="100%"><br>**Dark Forces** (The Force Engine) | <img src="./images/screenshots/pico8-celeste.png" alt="Celeste on the PICO-8 core" width="100%"><br>**PICO-8**: Celeste |

On the hardware (filmed: the picture is the running screen, set into a brighter
exposure of the case):

| | | |
|:---:|:---:|:---:|
| <img src="./images/hardware/links.jpg" alt="Link's Awakening DX on the handheld" width="100%"><br>**Game Boy Color**: Link's Awakening DX | <img src="./images/hardware/shantae.jpg" alt="Shantae on the handheld" width="100%"><br>**Game Boy Color**: Shantae | <img src="./images/hardware/toy.jpg" alt="Toy Story on the handheld" width="100%"><br>**Genesis**: Toy Story |
| <img src="./images/hardware/doom.jpg" alt="Doom on the handheld" width="100%"><br>**Doom** (PrBoom) | <img src="./images/hardware/tpm.jpg" alt="The Phantom Menace on the handheld" width="100%"><br>**The Phantom Menace** | <img src="./images/hardware/mgs.jpg" alt="Metal Gear Solid on the handheld" width="100%"><br>**Metal Gear Solid** |

<details>
<summary>Clips of earlier versions (with the old menus)</summary>

https://github.com/user-attachments/assets/2d3da6ea-2e80-42c3-bbd6-5a2c59601201

https://github.com/esp-cpp/esp-box-emu/assets/213467/3b77f6bd-4c42-417a-9eb7-a648f31b4008

https://github.com/esp-cpp/esp-box-emu/assets/213467/a3d18d03-c6a1-4911-89d1-e18119e8cc03

</details>

## The launcher

<p align="center">
  <img src="./images/screenshots/launcher.gif" alt="The esp-box-emu launcher: scrolling down the NES games, each with its boxart and save count, then right through the consoles (Game Boy, Game Boy Color, Master System), each in its own colors" width="32%">
  <img src="./images/screenshots/picker.png" alt="The console picker: a tile per console in its colors" width="32%">
  <img src="./images/screenshots/settings.png" alt="The settings screen: volume, mute, brightness, video, resume last save, haptic, test haptic and Genesis CPU" width="32%">
</p>

<p align="center">
  <img src="./images/hardware/launcher.jpg" alt="The launcher on the handheld: the Game Boy Color games in their own colors, with their save counts, Mario Golf selected with its boxart" width="21%">
  <img src="./images/hardware/settings.jpg" alt="The settings: volume, mute, brightness, video, resume last save, haptic, test haptic and USB drive" width="32%">
  <img src="./images/hardware/pause.jpg" alt="The pause menu in a game: resume, save, load, slot, reset and quit, and the picture of the chosen save slot" width="32%">
</p>

- **Games by console**: the list is grouped by console, and each console
  has its own colors and background. Left / right jump to the previous /
  next console.
- **Save counts**: a save badge after each game's name shows how many save
  states it has.
- **Console picker**: tap the console chip (or press X) for a grid of the
  consoles, to show only one console's games or all of them again.
  `emulink filter <console>` does the same over USB.
- **Boxart and names** come from `metadata.csv` on the card (see
  [ROMs and SD Card Setup](#roms-and-sd-card-setup)). Per-console art can go
  in `boxart/consoles/<key>.jpg`.
- **A** or **Start** plays the selected game; **B** or **Select** opens the
  settings: volume, mute, brightness, video scaling (original, fit, fill),
  haptics, the SD card as a USB drive and resume last save.
- **Pause menu** in game (the touch button or Start+Select): resume, save and
  load six slots with screenshots, reset, quit, the same settings, and
  the running core's own (the Genesis's 68000 clock: 125% removes most
  in-game slowdown).
- **Damaged save states** are noticed before the game gets them, for example one
  that was cut off because the power went while it was saved: a checksum is kept
  with the slot's picture (`.sav.bin`). The pause menu says so, and **Load** once
  more tries it anyway, for a file you have put there yourself.

## Quick Start — Play It

Already have the add-on hardware (or an ESP32-S3-BOX you want to flash)? You
don't need to build anything from source — a prebuilt one-time **programmer** is
published with every release.

1. Download the `programmer` for your OS (`windows`, `macos`, or `linux`) from
   the latest [releases page](https://github.com/esp-cpp/esp-box-emu/releases).
2. Unzip it.
3. Run it: double-click the `.exe` on Windows, or run it from a terminal on
   macOS / Linux, e.g.:

   ```sh
   ./esp-box-emu_programmer_v1.0.0_macos.bin
   ```

   (The version in the filename matches the release you downloaded.)

Or flash it from the browser, with nothing to download: open the
[web console](https://esp-cpp.github.io/esp-box-emu/) in Chrome or Edge (on a
desktop or Android) and use its **Full flash** tab. That writes the newest
published build and copies the game cores to the SD card. A box without this firmware yet goes into download mode when you hold its
BOOT button while resetting it.

Then [set up a micro-SD card](#roms-and-sd-card-setup) with your ROMs and you're
ready to play. The emulators' code lives on the card too
([core files](#core-files-on-the-sd-card)). The web console's Full flash copies
it itself. After the programmer, connect the web console once: its System tab
copies the cores (**Core files**), or brings the newest firmware with them
(**Update firmware**). Or copy the `cores` folder from the release's
`firmware-binaries.zip` to the card by hand.

Later updates are one click: **Update firmware** on the web console's System tab.

## Web Console

**Plug the emulator into a computer and it hands you a control panel.**
Connect the ESP-BOX-EMU's USB-C port to a computer running Chrome or Edge and
the browser pops up a notification pointing at
**[esp-cpp.github.io/esp-box-emu](https://esp-cpp.github.io/esp-box-emu/)**,
the firmware's WebUSB landing page. Click it, pick the emulator, and you're in:
no drivers, no app, no serial terminal. Watch the game being played,
take a screenshot, add a new game with its boxart, or update the firmware,
all from a browser tab.

<p align="center">
  <img src="./images/web-console/dashboard.jpg" alt="Web console dashboard: Sonic The Hedgehog 3 running, with frame rate, memory, firmware and SD card panels" width="49%">
  <img src="./images/web-console/screen.jpg" alt="Web console Screen tab: a capture of Sonic 3 next to an on-screen controller and save-state buttons" width="49%">
</p>

What you can do from each tab:

- 📊 **Dashboard**: what's running right now (with its boxart), live frame-rate
  and memory graphs, the firmware and partition it booted from, why it last
  reset, and a button that hands the SD card to your PC as a USB drive.
- 🖥️ **Screen**: grab the game's (or the launcher's) screen, or turn on
  **Live** to keep it updating, and save it as a PNG. Play with the on-screen
  controller or your keyboard (arrows, Z / X / A / S, Enter = Start), save and
  load states in any slot, or quit the game.
- 📚 **Library**: every game on the card, grouped by console with its boxart
  and a game count per console. Search, filter by console (and, if you like,
  filter the handheld's launcher the same way), start any game with **Play**,
  or **Add a game**: drop in the ROM and a cover and the page uploads both and
  adds the line to `metadata.csv` for you. **Remove** takes one out again.
- 📁 **Files**: browse the SD card, download files, upload by drag and drop,
  create folders and delete things (handy for copying save states off the card).
- ⚙️ **Settings**: volume, mute, brightness, video scaling, resume last save
  and the haptic effect. The handheld's own menu shows each change right away,
  and it's saved to the card a moment later.
- 🔧 **System**: chip, flash, PSRAM, heap, ESP-IDF version, OTA state and the
  services on the link; restart the emulator (or into download mode for
  `idf.py flash`), and **Update firmware**, which sends the newest published
  build to the running emulator and copies its game cores to the SD card: one
  click, under a minute, no file to pick. **My own build** takes your
  `build/esp-box-emu.bin`. **Core files** checks that the running firmware's
  game core files are on the SD card and copies them, from the published build
  or a build's `cores` folder (the Dashboard says when some are missing).
- 🧰 **Full flash**: writes a whole build through the ROM download mode
  (esptool-js): bootloader, partition table, OTA data and the emulator. The
  images are the newest published build (a release, or a later build of main),
  which the Pages workflow puts next to the page, or your own build's files. The
  page restarts the box into download mode, then you pick its port.
  - A box that no longer starts can be flashed too, without a connection.
  - On Android the port is opened over WebUSB, since Android's Web Serial
    does not list it.
  - NVS is left alone, and so is the SD card, except that the published
    build's game core files are copied to it once the box is back.
- 📜 **Console**: the device's log over Web Serial (pick the console's port),
  with a line filter, auto-follow, and save to a file.

<p align="center">
  <img src="./images/web-console/library.jpg" alt="Web console Library tab filtered to Sega Genesis, showing boxart for 13 games with Play and Remove buttons" width="49%">
  <img src="./images/web-console/settings.jpg" alt="Web console Settings tab with volume, mute, brightness, video scaling, resume and haptic controls" width="49%">
</p>
<p align="center">
  <img src="./images/web-console/files.jpg" alt="Web console Files tab listing the SD card's folders with Create, Upload and Delete buttons" width="49%">
  <img src="./images/web-console/system.jpg" alt="Web console System tab: chip and firmware details, firmware update and restart buttons" width="49%">
</p>

**How it works:** the firmware's composite USB device includes a vendor
(WebUSB) interface that carries the same request/response link as
[`emulink`](https://github.com/esp-cpp/emulink/tree/main/tools/emulink), plus a USB descriptor that names the
landing page, which is how the browser knows where to send you. The page is
plain HTML, CSS and JavaScript modules in [emulink's `web/`](https://github.com/esp-cpp/emulink/tree/main/web) (shared with tab5-emu, no build step),
published to GitHub Pages from `main`, and it talks to the device directly
from your browser; nothing goes through a server. Only one program can use the
link at a time, so close `emulink` (or the page) before switching between them.

Hacking on the page? Serve it locally with
`python3 -m http.server -d web 8000` and open http://localhost:8000 (WebUSB
needs https or localhost). See [its README](https://github.com/esp-cpp/emulink/blob/main/web/README.md) for the
details.

## Build the Hardware

The add-on is designed to match the Game Boy Color form factor and reuse GBC
button plastics and silicone membranes for an authentic feel. The shell is meant
to be 3D printed (PLA or PETG on a Prusa i3 mk3+) and assembled with M3 screws.

**Case / mechanical** — printable files are in [./mcad](./mcad) or on
[Printables](https://www.printables.com/model/396931-esp-box-emu). CAD is on
[Fusion 360 (free viewer)](https://a360.co/3le5oCQ):

[![Fusion 360 CAD](https://github.com/esp-cpp/esp-box-emu/assets/213467/da8a5d3b-a015-4a34-a58a-ef6c1c635c9c)](https://a360.co/3le5oCQ)

**Electronics** — schematic and layout files are in [./ecad](./ecad), provided
as both Fusion/Eagle files and [atopile](https://atopile.io) +
[KiCad](https://kicad.org) sources. You can also order the board directly:

<a href="https://www.pcbway.com/project/shareproject/ESP_BOX_EMU_92551d33.html"><img src="https://www.pcbway.com/project/img/images/frompcbway-1220.png" alt="PCB from PCBWay" /></a>

**GBC replacement buttons / membranes** used for a good play feel:

- [Silicone pads for Game Boy Color (1)](https://funnyplaying.com/collections/product/products/gbc-replacement-silicone-pads)
- [Silicone pads for Game Boy Color (2)](https://www.retromodding.com/products/game-boy-color-silicone-pads)
- [Game Boy Color button plastics](https://funnyplaying.com/collections/product/products/cgb-custom-buttons?variant=39333911920701)

## Build the Firmware

This repo uses submodules, so clone it recursively:

```sh
git clone --recurse-submodules git@github.com:esp-cpp/esp-box-emu
```

If you already cloned it non-recursively (or forgot the flag), pull the
submodules with:

```sh
git submodule update --init --recursive
```

Then build, flash, and open the serial monitor with
[ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/index.html)
v6.1:

```sh
idf.py -p PORT flash monitor
# the build's game core files, to the SD card (over the USB-C port's link)
(cd components/emulink/tools/emulink && python -m emulink cores ../../../../build)
```

After the first flash, updates can go over USB from the web console or
`emulink ota`. The web console's **Full flash** also writes a whole build,
bootloader and partition table included, from your build's files.

Replace `PORT` with your board's serial port. To exit the monitor, type
`Ctrl-]`.

**After pulling a newer version**, update the submodules and delete two files that
ESP-IDF made for the old one, before you build:

```sh
git pull && git submodule update --init --recursive
rm -f sdkconfig dependencies.lock    # made anew: the settings, the components' versions
```

ESP-IDF keeps them if they are there. With the old `dependencies.lock`, some of espp's
parts would stay old. With the old `sdkconfig`, changed defaults would not reach your
build. Memory is the first to suffer: with the main task's stack of an older version,
for example, the games have 10 KB less of the fast RAM, and save states of Metal Gear
Solid and The Phantom Menace are refused.

### Updates over USB

The flash has two emulator slots of the same size, `ota_0` and `ota_1`
(`partitions.csv`). `emulink ota build/esp-box-emu.bin` and the web console's
**Update firmware** send the new image to the running emulator, which writes
it into the slot it isn't running from, shows the progress on the screen,
checks the image and restarts into it. Until then nothing about the running
firmware changes, so an update that is cancelled, cut off or corrupted leaves
it as it was. A new firmware that resets before it is up and running falls
back to the slot it was updated from.

<p align="center">
  <img src="./images/hardware/update.jpg" alt="The handheld while it is updated: Updating firmware, 53 %, a progress bar, and the note to keep the USB cable connected" width="40%">
</p>

- **Quit a game first:** the emulator doesn't write its flash under one.
- **Only images that can update themselves** go in this way (each one says so:
  emulink's `EmulinkAppDesc`). An older firmware would leave the box with no
  way to update over USB again, so flash one of those over serial.
- **`idf.py flash` and `idf.py app-flash`** write `ota_0` and make it the slot
  that boots, whichever one was running.

**Boxes from before the two slots** have one 12 MB emulator slot and a small
updater app (`updater/`) in `ota_1`, which updates rebooted into (v1.x had a
single slot and no updates over USB). A partition table only changes with a
full flash over the USB port's download mode: one `idf.py flash`, or the web
console's **Full flash**. NVS and the SD card are left alone. Until then a box with the updater keeps updating through it: the new
firmware sees that `ota_1` can't hold it, and the hosts restart it into the
updater as before.

Keep `CONFIG_SPI_FLASH_ROM_IMPL` off (`sdkconfig.defaults`): with the flash at
120 MHz the ROM's flash driver reports its writes as done and leaves garbage.

### Core files on the SD card

The emulator cores are not in the firmware image: each is a file on the SD
card, loaded into PSRAM when a game starts.

- **The code overlay** ([components/core_overlay](components/core_overlay)):
  how the firmware's own linked-in cores loaded: every core's code linked at
  one address, written after linking to `build/cores/<core>.bin`, a file that
  only works with the firmware it was built with. It has no members now
  (every core is an emulator-SDK core file, below); `core_overlay.py image`
  still writes `cores.json`, which lists the core files.
- **Emulator-SDK cores:** NES, Genesis, Game Boy / Color, Master System /
  Game Gear, MSX, Doom, PICO-8, Dark Forces, Metal Gear Solid and The Phantom Menace are not in the firmware's link
  at all. Their cores (the `sdk/` folders of `components/nes/nofrendo`,
  `components/genesis/gwenesis`, `components/gbc/gnuboy`,
  `components/sms/smsplus`, `components/msx/fmsx`, `components/doom/prboom`,
  `components/pico8/femto8`, `components/darkforces/TheForceEngine`,
  `components/mgs/mgs_reversing` and `components/tpm/tpm-decomp`) are
  built against the
  [emulator SDK](https://github.com/esp-cpp/emu-sdk) (`components/emu-sdk`)
  into a file per console: `nes.core`, `genesis.core`, `gb.core`, `gbc.core`,
  `sms.core`, `gg.core`, `msx.core`, `doom.core`, `pico8.core`,
  `darkforces.core`, `mgs.core` and `tpm.core`, which call
  the firmware only through the SDK's versioned API: they run on any
  firmware with that API's version, whatever else changed. When a game starts, the firmware
  reads the file into PSRAM, links its imports and maps it at its own
  addresses ([main/sdk_cart.hpp](main/sdk_cart.hpp), [main/sdk_host.cpp](main/sdk_host.cpp));
  a core's hot code and data go to internal RAM while there is room. The
  PSRAM need not be in one piece: small blocks that stay after a game used to
  keep the biggest core, Metal Gear Solid's 1.6 MB, from starting. It
  gives the memory back when the game ends. A core's own settings appear in
  the pause menu, and their values are kept in `core_settings/<core>.txt` on
  the card. On the card they are shared: `/sdcard/cores/<core>.core`,
  beside the builds' folders, kept across updates. The build makes them and
  lists them in `cores.json` as `shared_files`; the copying below copies one
  only where the card's file differs, so an update whose cores did not
  change copies none of them, and `emulink cores <core>.core` installs a core
  file by itself.
- **On the card:** `/sdcard/cores/<the first 8 hex digits of the ELF
  SHA-256>/`. A file that is missing, damaged or from another build is
  refused: the launcher says why, and `emulink launch` fails with the same
  message.
- **Getting them there:**
  - `emulink ota build/esp-box-emu.bin` copies the files before an update and
    deletes other builds' folders after it.
  - `emulink cores <build folder>` does the same for the firmware already
    running (after `idf.py flash`).
  - The web console's **Update firmware** and **Full flash** bring the published
    build's along, and its System tab copies them by themselves.
  - By hand: copy `build/cores/*.bin` to the folder that `emulink status`
    names as `cores.dir`, and `build/cores/*.core` to `cores.shared_dir`
    (`/sdcard/cores`).

### Measuring performance and memory

The firmware prints greppable one-line reports on the serial console so a
captured play session doubles as a profile:

- `[mem] phase=boot|menu|launch|quit ...` — internal RAM / PSRAM free and
  largest free block at each phase, with `[mem] delta ...` lines at launch and
  quit relative to the menu (a non-zero delta after quitting is a leak or
  fragmentation).
- `[mem] block|region|task phase=...` — at boot and launch, every internal-RAM
  block above a threshold (labelled with the task whose stack it is), each
  registered heap region's used/free/largest, and every task's stack high-water
  mark (`stack_free_min`, repeated at quit after a full play session).
- `emu-sdk: CORE (SDK N.N): N KB image + N KB bss, read N ms, CRC N ms, N imports ...` /
  `emu-sdk: CORE: unloaded (N KB back to the heap)` — a game's core, read from its
  file on the SD card when the game starts ([core files](#core-files-on-the-sd-card)).
  A second line, `emu-sdk: CORE: fast code N B at 0x... (internal ...)`, says where its
  hot code went, and how much fast internal RAM was free before and after.
- `[genesis mem] NAME: N bytes -> INTERNAL|PSRAM` — where each big emulator
  buffer landed (the Genesis gets noticeably slower when its hot buffers fall
  back to PSRAM).
- `[genesis perf] fps=.. frame=..us 68k=..us vdp=..us convert=..us barrier=..us ...` —
  per-frame time breakdown averaged over the last 300 frames (~5 s): 68000,
  VDP render, RGB565 conversion, time core 0 spends waiting for the core-1
  sound unit, present/audio, pacing sleep, `late=`/`skipped=`/`dropped=`
  frame counts (skipped = emulated without rendering because the panel could
  not show the frame), `blit=` (video task time per displayed frame), the
  core-1 sound unit's own frame time, and Z80 counters (`irq=` V-ints taken,
  `busreq=`, `halted=` scanline slices lost to a held bus, `wto=` handshake
  timeouts, `ymw=` Z80→YM2612 writes). Compile with `GENESIS_PERF=0` to
  remove it.
- `[display] lcd spi clock: N Hz` — the clock the LCD SPI device actually got
  (the ESP32-S3 can only divide 80 MHz by integers, so a 60 MHz request runs
  at 40 MHz: all of 320×240×16bpp takes ~31 ms, which is ~31 frames a second).
  So only what has changed since the last frame is sent, found with espp's
  [`dirty_regions`](https://github.com/esp-cpp/espp/tree/main/components/dirty_regions):
  games that stand still or move only some things show up to 60 frames a second,
  ones that scroll all of the picture ~30, as before (with a frame more of lag:
  the next one is made while the last one is on its way).

Capture and summarise a session (performance PRs should include a before/after
from the same game and the same ~1 minute of play):

```sh
python tools/serial_capture.py PORT --out before.log --until "delta phase=quit"
# ... flash the change, play the same section again ...
python tools/serial_capture.py PORT --out after.log --until "delta phase=quit"
python tools/perf_report.py before.log after.log
```

`perf_report.py` prints each run's launch/quit memory, buffer placement, and
the perf-line averages side by side with deltas.

## ROMs and SD Card Setup

Format a micro-SD card as **FAT** and add your ROMs (`.nes`, `.gb`, `.gbc`, …),
boxart images (`.jpg`), and a `metadata.csv` file (see the example
[metadata.csv](./metadata.csv)). The game core files go in `cores/`
([core files](#core-files-on-the-sd-card)): updates and the web console
put them there.

### Boxart images

Boxart displays best at 100 px wide. The
[./boxart/source/resize.bash](./boxart/source/resize.bash) script resizes every
`.jpg` in `boxart/source` to 100 px wide (preserving aspect ratio) and writes the
results to the `boxart` folder. Copy those onto the SD card and reference them
from your metadata file.

### Dark Forces setup

Dark Forces is played with the original (purchased) game data; the engine does
not include it. Copy the DOS install files onto the SD card into a single
folder, for example `darkforces/`:

```
darkforces/DARK.GOB
darkforces/SOUNDS.GOB
darkforces/SPRITES.GOB
darkforces/TEXTURES.GOB
darkforces/LFD/*.LFD       (menus, briefings and cutscenes)
```

Then reference `DARK.GOB` from `metadata.csv`:

```csv
darkforces/DARK.GOB, boxart/darkforces.jpg, Star Wars: Dark Forces
```

Settings (`settings.ini`) and agent / save files are written to the same folder.

### Metal Gear Solid setup

Nothing of the game is in this repository: it reads the files of your own disc,
the US version. Extract them from an image of it (a raw `.bin`) with

```sh
python3 components/mgs/mgs_reversing/port/extract_disc.py <your-disc.bin> <out-dir>
```

and copy them to a folder `mgs/` on the card: `STAGE.DIR`, `RADIO.DAT`,
`FACE.DAT`, `DEMO.DAT`, `VOX.DAT`, `BRF.DAT` and `TEXT.DAT` (530 MB in all; the
movies, `ZMOVIE.STR`, are not played). The second disc's go to `mgs/DISC2/`. In
`metadata.csv`:

```csv
mgs/STAGE.DIR, boxart/mgs.jpg, Metal Gear Solid
```

What to expect:

- **Speed:** about 20 frames a second on foot (dock, tank hangar), 12 to 16 in
  heavy scenes. The game's own limit is 30.
- **Saving:** in the game, by calling Mei Ling on the codec (SELECT, 140.96). The
  memory card is the file `saves/mgs_card1.mcd`, which PC emulators read, too.
  Save states work as well, but they are the memory of the running program:
  another version of `mgs.core` refuses them. (An update that leaves this core as
  it was leaves them usable.) Keep what matters on the memory card.
- **Buttons:** by position, as on the PlayStation's pad: B is cross (crouch), A is
  circle (punch), Y is square (weapon), X is triangle (look around). In its menus
  START or A confirms and B goes back.
- **Items and weapons** (L2 and R2 on the PlayStation): hold SELECT and press left
  for the items, right for the weapons. Up and down choose, and letting go of
  SELECT takes what is chosen. SELECT + B / A are L1 / R1. SELECT by itself is the
  codec.
- 56 of the 96 stages have their own code in the decompilation, so the game
  cannot be finished yet.

### The Phantom Menace setup

Nothing of the game is in this repository: it needs an image of your own disc,
the USA version, Rev 1 (`SLUS_008.84`), as the `.bin` of a bin/cue rip (raw
2352-byte sectors, one track). Copy it to a folder `tpm/` on the card:

```
/sdcard/tpm/Star Wars - Episode I - The Phantom Menace (USA) (Rev 1).bin
```

and add a line to `metadata.csv` (the path names the game; there is no such file):

```csv
tpm/SLUS_008.84, boxart/tpm.jpg, Star Wars Episode I: The Phantom Menace
```

What to expect:

- **Speed:** 20 to 29 drawn frames a second in the levels, 14 in Otoh Gunga; the
  game's own limit is 30. When the drawing falls behind, frames are left out, so
  that the game keeps its pace.
  The movies play at their full 15.
- **Saving:** in the game (START, Save Game). The memory card is the file
  `saves/tpm_card1.mcd`, which PC emulators read, too. Save states work as well,
  but they are the memory of the running program: another version of `tpm.core`
  refuses them. (An update that leaves this core as it was leaves them usable.)
  Keep what matters on the memory card.
- **Buttons:** by position, as on the PlayStation's pad: B is cross, A is circle, Y
  is square, X is triangle.
- **The shoulder buttons**: SELECT is a shift for them. SELECT + up or down runs,
  SELECT + left or right steps to the side, SELECT + A / B is the next weapon and
  the one before. SELECT by itself is SELECT, when it is let go.

### PICO-8 setup

PICO-8 carts are plain `.p8` text files or `.p8.png` cartridge images. Put them
in a folder on the card (for example `pico8/`) and reference them from
`metadata.csv`:

```csv
pico8/celeste.p8, boxart/celeste.jpg, Celeste Classic
```

Carts that use `cartdata()` save to `pico8/cdata/`. The 128x128 screen shows
1:1 in the "original" video mode and scaled to 240x240 in "fit". Multi-cart
games that `load("#id")` their other carts work when those carts sit in the
same folder as `id.p8.png` / `id.p8`.

What to expect: the Lua interpreter runs at roughly 1.3M instructions per
second on the S3 (its heap lives in PSRAM), enough for carts of Celeste's
weight at full speed, but CPU-heavy carts close to PICO-8's limit run at a
few frames per second. Save states work (the cart's Lua heap and PICO-8
RAM are snapshotted between frames); carts' own `cartdata()` saves are kept
separately; there is no mouse or keyboard.

### cores.csv: which core plays which file

The firmware knows its own cores' file types
([components/rom_info/cores.csv](./components/rom_info/cores.csv)). For any other core, put a
`cores.csv` of your own on the card, next to `metadata.csv`. With it, a new core needs no new
firmware, only:

1. its core file, `cores/<core>.core` (`emulink cores <core>.core` copies it),
2. a line in `cores.csv`,
3. the games, in `metadata.csv` as always.

```csv
[consoles]
# key, name, short name (only for a console the firmware does not know)
ngp, Neo Geo Pocket, NGP

[files]
# file, core, console, options
.ngp, ngp, ngp, load
```

- **file:** the end of the file name if it starts with a dot (`.ngp`), else all of it
  (`stage.dir`). Upper and lower case are the same.
- **core:** `<core>.core` in the card's folder `cores`.
- **console:** where the game list shows it: a key from the firmware's `cores.csv` or your own. Its
  art is `boxart/consoles/<key>.jpg`.
- **load:** the firmware reads the file into memory for the core. Leave it out for a core that reads
  its files itself.

Your lines come before the firmware's, so you can also give a file type to another core. A game is
listed only if its core ships with the firmware or is on the card. What is wrong with a line is in the
log (`emulink log`, at the start).

### metadata.csv format

Each line maps a ROM to its boxart and display name:

```csv
<rom filename>, <rom boxart filename>, <rom display name>
```

Example:

```csv
mario.nes, boxart/mario.jpg, Mario Bros.
super_mario_1.nes, boxart/super_mario_bros_1.jpg, Super Mario Bros.
super_mario_3.nes, boxart/super_mario_bros_3.jpg, Super Mario Bros. 3
zelda.nes, boxart/zelda1.jpg, The Legend of Zelda
zelda_2.nes, boxart/zelda2.jpg, The Legend of Zelda 2: the Adventure of Link
mega_man.nes, boxart/megaman1.jpg, MegaMan
metroid.nes, boxart/metroid1.jpg, Metroid
pokemon_blue.gb, boxart/pokemon_blue.jpg, Pokemon Blue
pokemon_red.gb, boxart/pokemon_red.jpg, Pokemon Red
pokemon_yellow.gbc, boxart/pokemon_yellow.jpg, Pokemon Yellow
links_awakening.gb, boxart/tloz_links_awakening.jpg, The Legend of Zelda: Link's Awakening
links_awakening.gbc, boxart/tloz_links_awakening_dx.jpg, The Legend of Zelda: Link's Awakening DX
```

## Features and Roadmap

A checklist of what's implemented and what's still in progress.

**Emulation**

- [x] Auto-select emulator by ROM extension: NES, GB/GBC, SMS/GG, MSX, Genesis, Doom, Dark Forces, Metal Gear Solid, The Phantom Menace, PICO-8
- [x] On-demand core loading — every emulator and game loads at runtime with no reboot needed to switch games or systems
- [x] Custom **dual-core Genesis** (gwenesis): 68000 + VDP on one ESP32-S3 core, sound unit (Z80 + YM2612 + PSG) on the other, for full-speed audio and gameplay
- [x] Doom haptic feedback :rocket:
- [x] Save state (with automatic save-screenshot creation to the SD card)
- [x] Load state — six slots per game, with save-screenshot previews, and a word when a file is damaged
- [x] Shared-memory system so many emulators can be built in together while keeping their hot state in fast internal RAM
- [x] Dark Forces (The Force Engine port; software renderer with sound and music)
- [x] Metal Gear Solid (native, from its decompilation), with save states
- [x] Star Wars Episode I: The Phantom Menace (native, from its decompilation)
- [ ] SNES emulator (WIP)

**User interface**

- [x] LVGL ROM-select menu with boxart and title, navigable by controller
- [x] Games grouped by console: left / right jump to the previous / next
  console, and the console in the header (tap it, or press X) opens a picker
  that shows only one console's games (outlined while filtered; `emulink
  filter <console>` over USB)
- [x] LVGL settings menu (volume, video, haptics) and in-game pause menu
- [x] GUI data (titles + boxart) loaded from the [metadata file](./metadata.csv)
- [x] Launcher and pause menu shared with tab5-emu ([emu-ui](https://github.com/esp-cpp/emu-ui)), previewed on a desktop

**Video and audio**

- [x] Emulator framebuffers in SPIRAM, with queued screen transfers for maximum draw speed
- [x] Video scaling with ORIGINAL, FIT, and FILL display modes
- [x] Audio output over I2S via the es8311 codec (espp's [`codec`](https://github.com/esp-cpp/espp/tree/main/components/codec))
- [x] Mute button toggles audio while a ROM is running
- [x] Haptic feedback via a DRV2605-driven LRA
- [ ] Decorative graphics in the black borders during NES / GB/C emulation (WIP)

**Storage and input**

- [x] micro-SD (FAT) filesystem over SPI
- [x] TinyUSB MSC device to expose the SD card to an attached USB host
- [x] The selected ROM is read from the card into PSRAM
- [x] D-pad + A/B/X/Y + Start/Select input (MCP23x17 on v0 hardware, AW9523 on v1)
- [x] Touchscreen input (espp's [`tt21100`](https://github.com/esp-cpp/espp/tree/main/components/tt21100) and [`gt911`](https://github.com/esp-cpp/espp/tree/main/components/gt911))

**Hardware**

- [x] Control-board schematic / layout: joystick / d-pad / buttons (via I²C I/O expander + ADC), battery, charger, DRV2605 haptics, micro-SD, boost converter, and USB 2.0 passthrough from USB-C
- [x] Case CAD in the GBC footprint: USB-C port, micro-SD slot, Start/Select, ABXY, and D-pad in familiar locations

## The esp-cpp handhelds

esp-box-emu and [tab5-emu](https://github.com/esp-cpp/tab5-emu) are one
project on two devices. Both are built on [ESPP](https://github.com/esp-cpp/espp)
and share the emulator cores, the USB link, `emulink` and the web console.

| | **esp-box-emu** | **[tab5-emu](https://github.com/esp-cpp/tab5-emu)** |
|---|---|---|
| Device | [ESP32-S3-BOX / BOX-3](https://github.com/espressif/esp-box) in a 3D-printed Game Boy Color style shell with a custom PCB | [M5Stack Tab5](https://docs.m5stack.com/en/core/Tab5), off the shelf |
| Chip | ESP32-S3, 2× Xtensa LX7 @ 240 MHz, PSRAM | ESP32-P4, 2× RISC-V @ 360 MHz, 32 MB PSRAM |
| Screen | 2.4" 320x240 touch | 5" 1280x720 touch |
| Controls | d-pad, A / B / X / Y, Start / Select, haptics | touch gamepad, USB gamepads / keyboards / mice |
| Systems | NES, Game Boy / Color, Master System / Game Gear, Genesis, MSX, PICO-8, Doom, Dark Forces, Metal Gear Solid, The Phantom Menace | everything on the left, plus SNES, GBA, Sega 32X, ScummVM, a Windows 95 PC, and native Jedi Knight and Quake |
| Web console | [esp-cpp.github.io/esp-box-emu](https://esp-cpp.github.io/esp-box-emu/) | [esp-cpp.github.io/tab5-emu](https://esp-cpp.github.io/tab5-emu/) |

## References and Inspiration

**Other NES emulators**

* https://github.com/nesemu/NESemu
* https://github.com/NiwakaDev/NIWAKA_NES
* https://github.com/kanathan/plainNES
* https://github.com/blagalucianflorin/lbnes
* https://github.com/daniel5151/ANESE
* https://github.com/Grandduchy/YaNES

**Other Genesis emulators**

* https://github.com/h1romas4/m5stack-genplus
* https://github.com/libretro/blastem

**Useful background / information**

* https://github.com/alnacle/awesome-emulators
* https://www.zophar.net/nes.html
* https://yizhang82.dev/nes-emu-overview
* https://www.gridbugs.org/zelda-screen-transitions-are-undefined-behaviour/
* https://bgb.bircd.org/pandocs.htm
* https://github.com/pebri86/esplay-gb
* https://github.com/hex007/esp32-gnuboy
* https://github.com/rofl0r/gnuboy
* https://github.com/zid/gameboy
* https://github.com/Jean-MarcHarvengt/MCUME
* https://github.com/OtherCrashOverride/go-play
* [SNES signal reference](https://gamefaqs.gamespot.com/snes/916396-super-nintendo/faqs/5395)
* [NES signal reference](https://wiki.nesdev.com/w/index.php/Standard_controller)
* [Genesis signal reference](https://www.raspberryfield.life/2019/03/25/sega-mega-drive-genesis-6-button-xyz-controller/)
* [DIY Game Boy](https://learn.adafruit.com/pigrrl-raspberry-pi-gameboy/overview)

## License

This project is licensed under the terms in [LICENSE](./LICENSE).
