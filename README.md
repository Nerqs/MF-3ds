# Metroid Fusion 3DS

**English** · [Português (Brasil)](README.pt-BR.md)

A native port of **Metroid Fusion** (Game Boy Advance) to the Nintendo 3DS. It is not an emulator: it is the game's own
code, compiled for the console, with a full top screen, a touch screen in the game's own style, save states and an
optional Brazilian Portuguese translation.

It is a fork of [kalasyan/metroid-fs-recomp](https://github.com/kalasyan/metroid-fs-recomp), built from the
[metroidret/mf](https://github.com/metroidret/mf) decompilation, with the GPU renderer of
[tinaut1986/mzm](https://github.com/tinaut1986/mzm).

**The ROM is not included.** You need your own copy of Metroid Fusion (USA).

<p align="center">
  <img src="docs/screenshots/en-play-map.png" width="270" alt="Samus firing in Sector 1, with the sector's map and SPOILERS on the touch screen">
  <img src="docs/screenshots/en-play-samus.png" width="270" alt="Sector 4 on the top screen, with Samus' equipment on the touch screen">
  <img src="docs/screenshots/en-talk.png" width="270" alt="A conversation with the computer">
</p>

| ![Save states](docs/screenshots/en-states.png) | ![Items of each area](docs/screenshots/en-items.png) | ![Menu](docs/screenshots/en-menu.png) |
|:---:|:---:|:---:|
| Save states | Items of each area | Menu |

<sub>Pictures taken in the Azahar emulator, at 2x. They are not photos of a console.</sub>

## Two versions

| | Normal | Old |
|---|---|---|
| For | New 3DS, New 3DS XL, New 2DS XL | Old 3DS, 3DS XL, 2DS (also runs on a New one) |
| CPU | 804 MHz mode | 268 MHz, like the original console |
| Saves, states and settings | the same files in both versions | |

On the HOME Menu they are two separate apps, so one does not replace the other.

## What this port adds

- **Full screen:** the top view shows more of the room on both sides. The normal picture and the original 1:1 one are
  also there.
- **A live map on the touch screen:** drag it, tap twice to zoom, use the arrows for the other sectors. A button shows
  the objective.
- **SPOILERS** (optional, MENU > GAME): shows the whole area and where each tank still to be taken is.
- **Missiles and power bombs** switch on and off with a tap, without holding R.
- **A SAMUS page** with the equipment, and **an ITEMS page** with the tanks of each area, taken and in total.
- **Save states,** each with a picture.
- **Brazilian Portuguese** for all the texts, touch screen included, or the original English (MENU > GAME).
- **Skipping the story** of a new game with START.
- **The HUD** on top, as in the original, or only on the touch screen.

## Installing

You need a 3DS with custom firmware (Luma3DS).

**With the camera:** in FBI, open Remote Install > Scan QR Code and point it at the code for your console. It downloads
and installs the latest version.

| New 3DS / New 2DS | Old 3DS / 3DS XL / 2DS |
| :---: | :---: |
| <img src="docs/qr/new.png" width="220" alt="QR code of the New version"> | <img src="docs/qr/old.png" width="220" alt="QR code of the Old version"> |

1. Install the `.cia` for your console with FBI, or copy the `.3dsx` to `sdmc:/3ds/` and open it in the Homebrew
   Launcher.
2. Copy your ROM to the SD card, with this name:

   ```
   sdmc:/3ds/MetroidFusion3DS/mf_us.gba
   ```

   Only the **USA** version is accepted. Its SHA-1 is `ca33f4348c2c05dd330d37b97e2c5a69531dfe87`.
3. Sound needs the console's DSP firmware at `sdmc:/3ds/dspfirm.cdc`. Without it the game runs silent.

The save (`mf.sav`), the states and the settings are kept in the ROM's folder. `mf.sav` has the cartridge's format, the
same one emulators use.

## Controls

- **D-Pad or Circle Pad:** move.
- **A / B:** jump and shoot. MENU > CONTROLS swaps them.
- **R (or ZR):** hold it for missiles or power bombs. MENU > CONTROLS makes it switch them on and off.
- **L (or ZL):** aim diagonally.
- **START:** pause. In the story of a new game, it offers to skip it.
- **Touch screen:** MAP, SAMUS and MENU.

## Known limits

- The **Old version has not been tested on an Old 3DS** yet, only on a New 2DS XL at 268 MHz. That is an approximation:
  reports from Old 3DS owners are welcome.
- Conversations, menus and the story have no picture past the GBA's width, so they are stretched a little to fill the
  screen.
- This is a fan project, **not affiliated with or endorsed by Nintendo**.

## Building

With [devkitPro](https://devkitpro.org/wiki/Getting_Started) and its `3ds-dev` group:

```sh
cd platform/3ds
make -j                    # normal version, .3dsx
make -j FORCE_OLD3DS=1     # Old version, .3dsx
make -j cia                # .cia (Linux x86-64)
```

No ROM is needed to build, and none may enter the repository.
[.github/workflows/3ds.yml](.github/workflows/3ds.yml) builds both versions on every push, and a `vX.Y.Z` tag publishes
a Release. The last number of the version can be at most 15 (a limit of the `.cia`).

The 3DS code is in `platform/3ds`. The tests are described in [docs/PORT.md](docs/PORT.md), and the original project's
README is [docs/README-upstream.md](docs/README-upstream.md).

**AI notice:** this port was made with the help of Anthropic's Claude, which wrote most of the code, under the direction
and with the testing of Nerqs. The original project says the same of its own code.

## Credits and licenses

- [Nerqs](https://github.com/Nerqs): this port (touch screen, full screen, save states, Old version, translation).
- [kalasyan](https://github.com/kalasyan/metroid-fs-recomp): the native port this one is based on (GPL-3.0).
- [metroidret](https://github.com/metroidret/mf): the game's decompilation (MIT).
- [tinaut1986](https://github.com/tinaut1986/mzm): the 3DS GPU renderer, from the Zero Mission port (GPL-3.0).
- [Project Picori](https://github.com/999sian/tmc): the software renderer.

The port is under the [GPL-3.0](port/LICENSE); the decompilation's parts are under the [MIT license](LICENSE). Metroid
Fusion is © Nintendo. This repository does not contain the ROM.
