> **This branch holds ouyaWind, a port of Vita-Wind to the OUYA (Android 4.1): see [OUYA.md](OUYA.md).** The rest of this page is
> Vita-Wind's own.

# Vita-Wind

*The Elder Scrolls III: Morrowind* on the **PlayStation Vita**, with Tribunal and Bloodmoon. It's an engine written for the
console: it draws with the Vita's own GPU library (GXM) and plays your own copy of the game, at 960 x 544 and 60 frames a
second in most places.

> [!IMPORTANT]
> **You need your own copy of Morrowind.** The Steam version is recommended, as it's the one this is tested with; GOG's
> should work too. Nothing here contains the game's files, and what the converter makes from yours is for you alone: please
> don't share it. Vita-Wind is an unofficial fan project, not affiliated with or endorsed by Bethesda Softworks or ZeniMax
> Media.

## Where it came from

Vita-Wind grew out of [MW3DS](https://github.com/3ds-conspiracy/mw3ds), a from-scratch Morrowind engine for the Nintendo 3DS.
The game's rules, the converter and the scripted tests come from there. The graphics, sound, controls and menus were
rewritten for the Vita's single screen, and the converter now does the heavy lifting on a computer so the Vita doesn't have
to. Many of Morrowind's rules were worked out against [OpenMW](https://openmw.org).

## Installing

You'll need a Vita that runs homebrew, with VitaShell, and a Windows, Mac or Linux computer for a one-time conversion.

1. Download `vitawind.vpk` and `Vita-Wind-Converter.zip` from the
   [latest release](https://github.com/TheLostPantheon/vita-wind/releases/latest).
2. Unzip the converter and open `Windows.bat`, `Mac.command` or `Linux.sh`. Choose your Morrowind folder (the one with
   `Data Files` in it) and where to save, then press Convert. It takes a few minutes and needs about 7 GB free while it
   works.
3. Copy the `vitawind` folder it makes into `ux0:data` on your Vita. In VitaShell, press Select to connect over USB, which is
   much faster than Wi-Fi.
4. Install `vitawind.vpk` with VitaShell and start it. If anything is missing or in the wrong place, the game tells you what.

## Where things go

Everything lives in `ux0:data/vitawind`:

| | |
|---|---|
| `data` | What the converter made from your game |
| `Data Files` | Morrowind's own archives, sounds and music, copied by the converter |
| `saves` | Your saves. Saves from OpenMW (`.omwsave`) can be copied here too and show up under Load game |
| `settings.txt` | Your options |
| `log.txt` | What happened last time you played: handy if something goes wrong |

## Building it yourself

How it's built, converted and tested, and how it works inside: [VITA.md](VITA.md).

## Credits and license

GNU General Public License v3.0 or later ([`LICENSE`](LICENSE)), as MW3DS. Under their own licenses:
[cJSON](https://github.com/DaveGamble/cJSON) (`source/extern/cjson`, MIT), [minimp3](https://github.com/lieff/minimp3)
(`source/extern/minimp3`, CC0), the PSPSDK's debug font (`source/extern/debugfont`, BSD) and OpenMW's Mystic Cards font
(`source/extern/mysticcards`, SIL Open Font License). The LiveArea pictures are those of the OpenMW Vita port. The license
covers this repository's code; it grants no rights to Morrowind or its artwork.
