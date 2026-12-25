# ouyaWind

*The Elder Scrolls III: Morrowind* on the **[OUYA](https://en.wikipedia.org/wiki/Ouya)** (Android 4.1, Tegra 3), with Tribunal and Bloodmoon. It is a port of
[Vita-Wind](https://github.com/TheLostPantheon/vita-wind), a Morrowind engine written for the PlayStation Vita, and plays your
own copy of the game at 960 x 544.

![OS](https://img.shields.io/badge/Android%204.1.2-green)
![Architecture](https://img.shields.io/badge/architecture-32bit-orange.svg)
![AI](https://img.shields.io/badge/AI-assisted%20coding-6e7781)
![Controller](https://img.shields.io/badge/Controls-Gamepad-blueviolet)

[![Support via PayPal](https://img.shields.io/badge/Support%20via-PayPal-0070BA?logo=paypal&logoColor=white)](https://paypal.me/andiweli)
[![Join The Lair on Discord](https://img.shields.io/badge/Discord-The%20Lair-5865F2?logo=discord&logoColor=white)](https://discord.gg/AB3WVBqD5G)


> [!IMPORTANT]
> **You need your own copy of Morrowind.** Nothing here contains the game's files, and what the converter makes from yours is
> for you alone: please don't share it. ouyaWind is an unofficial fan project, not affiliated with or endorsed by Bethesda
> Softworks or ZeniMax Media.

![Seyda Neen on the OUYA](docs/seyda-neen.jpg)

## Preparing the game data

The OUYA can't read Morrowind as it is installed: a computer converts it once. The **converter of Vita-Wind** is used
unchanged, and data already converted for Vita-Wind 1.0 works as it is.

You need a Windows, Mac or Linux computer, Morrowind installed on it (the Steam version is recommended, GOG's should work
too), about 7 GB of free space while it works, and a USB drive with 2 GB free.

1. **Download the converter:** `Vita-Wind-Converter.zip` from
   [Vita-Wind's latest release](https://github.com/TheLostPantheon/vita-wind/releases/latest). The `.vpk` there is for the
   Vita: you don't need it.
2. **Unzip it completely** and start `Windows.bat` (Mac: `Mac.command`, Linux: `sh Linux.sh`). The first time it fetches what
   it needs, about 100 MB, into its own folder.
3. **Choose your Morrowind folder:** the one with `Morrowind.exe` and `Data Files` in it. "Find it for me" looks in the usual
   places. For Steam it is `Steam\steamapps\common\Morrowind`. The folder is only read, never changed.
4. **Choose where to save and press Convert.** With both add-ons it takes about 3 to 15 minutes.
5. **Rename the folder it makes from `vitawind` to `ouyaWind`.**
6. **Copy `ouyaWind` to the top level of the USB drive**, not into another folder. It should look like this:

   ```
   USB drive
   └── ouyaWind
       ├── data          what the converter made from your game
       └── Data Files    Morrowind's own archives, sounds and music
   ```

7. **Plug the drive into the OUYA** and leave it there: the game reads from it all the time.

Convert again only when you add an add-on or a new version asks for it. If your Morrowind is German, French or another
translation, [LANGUAGES.md](LANGUAGES.md) says how the converter keeps its language.

The menus follow the language the OUYA is set to: German or English, whichever language the game's data is in. On an OUYA in
another language they use Morrowind's own words when the data is in that language, and English for what it has no words for.
Names of items, spells, places and people, the dialogue and the books are always in the language of your Morrowind.

If ouyaWind says that the Data Files folder is missing, check the folder's name and that it is at the top of the drive.

## Installing the game

1. Download the `ouyaWind` APK from the [latest release](https://github.com/Andiweli/ouyaWind/releases/latest).
2. Install it on the OUYA: open it there in a file manager, or run `adb install` from a computer.
3. Plug in the USB drive with the game data and start **ouyaWind**.

New versions install over the old one. Your saves and options are kept.

## Where things go

| On the USB drive, `ouyaWind` | |
|---|---|
| `data`, `Data Files` | The game data, see above |
| `save.json` and `saves` | Your saves |
| `settings.txt` | Your options |
| `log.txt` | What happened last time you played: handy if something goes wrong |

Up to version 1.0.1 the saves and options were in an `ouyaWind` folder on the OUYA's internal storage. Saves there are still
used. To have them on the USB drive, move `save.json`, `save.json.meta`, `settings.txt` and `saves` into the drive's
`ouyaWind` folder. If there are saves in both places, the game uses the place with the newest one.

## Controls

| Button | |
|---|---|
| Left stick, right stick | Walk, look |
| O | Use, talk, choose |
| A | Inventory and menus, back. Hold: rest or wait |
| U | Draw or put away the weapon |
| Y | Ready magic |
| L1, R1 | Jump, attack |
| D-pad up, down | Next, previous weapon. Hold: quick wheel, sneak |
| D-pad left, right | Previous, next spell |
| L3 or R3 | Journal. Hold: first or third person |
| OUYA button | Pause menu: save, load, options |

All of it can be changed under Options > Buttons.

## Speed

Measured at the Light picture setting, which is the default:

| Place | Frames a second |
|---|---|
| The ship, Seyda Neen | 60 |
| Vivec | mostly 50 to 58 |
| Balmora | 38 to 55 |

![Balmora on the OUYA](docs/balmora.jpg)

**Options > Picture > Frame rate** chooses between "Up to 60" and "30 steady", which shows every picture for the same time.

## Building

You need a JDK 17 or newer (Android Studio brings one), the Android SDK with NDK 23.2.8568313 and CMake 3.22.1, and
`ANDROID_HOME` set to the SDK.

In Android Studio, open the `android` folder and choose Build > Generate Signed App Bundle or APK. For a test build signed with
the debug key, from the command line:

```
cd android
gradlew assembleRelease -PtestBuild
```

That APK lands in `android/app/build/outputs/apk/release`. The OUYA's part of the engine is
in `source/platform/android`, the app around it in `android`. How the engine and the converter work inside is told in
Vita-Wind's own [VITA.md](VITA.md).

For testing, `ouya.txt` in the `ouyaWind` folder the saves are in takes `resolution=960x544`, `vsync=1`, `gpumem=128`,
`vbo=1`, `framecap=30` and `language=en`, one a line.

What changed from version to version: [CHANGELOG.md](CHANGELOG.md).

## Credits and license

- [Vita-Wind](https://github.com/TheLostPantheon/vita-wind) by TheLostPantheon: the engine and the converter this is built on.
- [MW3DS](https://github.com/3ds-conspiracy/mw3ds), the Nintendo 3DS engine Vita-Wind grew out of.
- [OpenMW](https://openmw.org), against which many of Morrowind's rules were worked out.

GNU General Public License v3.0 or later ([`LICENSE`](LICENSE)), as Vita-Wind and MW3DS. This is a modified version: the OUYA
port was made in December 2026 by Andiweli, and the history of this repository shows every change. Under their own licenses:
[cJSON](https://github.com/DaveGamble/cJSON) (`source/extern/cjson`, MIT), [minimp3](https://github.com/lieff/minimp3)
(`source/extern/minimp3`, CC0), the PSPSDK's debug font (`source/extern/debugfont`, BSD) and OpenMW's Mystic Cards font
(`source/extern/mysticcards`, SIL Open Font License). The LiveArea pictures are those of the OpenMW Vita port. The license
covers this repository's code; it grants no rights to Morrowind or its artwork.
