# ouyaWind

A port of [Vita-Wind](https://github.com/TheLostPantheon/vita-wind) (*The Elder Scrolls III: Morrowind*) to the **OUYA**
(Android 4.1.2, Tegra 3). Modified from Vita-Wind since December 2026; under the same license, GPL v3.0 or later
([LICENSE](LICENSE)). An unofficial fan project, not affiliated with Bethesda Softworks or ZeniMax Media.

**This is a test version, and you need your own copy of Morrowind.** Nothing here contains the game's files. What the
converter makes from yours is for you alone: please don't share it.

## Game data

The Vita version's converter is used as it is:

1. Get `Vita-Wind-Converter.zip` from [Vita-Wind's latest release](https://github.com/TheLostPantheon/vita-wind/releases/latest)
   and convert your Morrowind with it.
2. Rename the `vitawind` folder it makes to `ouyaWind` and copy it to the top of a USB drive. It holds `data` and `Data Files`,
   about 2 GB.
3. Plug the drive into the OUYA and start ouyaWind.

Saves, settings and the log go to `ouyaWind` on the internal storage.

## Speed

At the Light picture setting: 60 frames a second in Seyda Neen, 50 to 58 in Vivec, 38 to 55 in Balmora.
Options > Picture > Frame rate chooses between "Up to 60" and "30 steady".

## Building

Android Studio or its JDK, NDK 23.2.8568313 and CMake 3.22.1, with `ANDROID_HOME` set:

```
cd android
gradlew assembleRelease
```

The APK (signed with the debug key for now) lands in `android/app/build/outputs/apk/release`. The Android code is in
`source/platform/android` and `android/`.

`ouya.txt` in the `ouyaWind` folder on the internal storage takes `resolution=960x544`, `vsync=1`, `gpumem=128`, `vbo=1`
and `framecap=30`, one a line (for testing).

## Changelog

### 0.2 (test build)

- New option Picture > Frame rate: "Up to 60" (default) or "30 steady", which shows every frame for exactly two display refreshes
- The on-screen keyboard's Done key now accepts the entered text at once

### 0.1 (test build)

- First Android port of Vita-Wind for the OUYA (Android 4.1.2, Tegra 3)
- New OpenGL ES 2.0 renderer, 960x544 scaled to the TV by the display hardware
- Sound through OpenSL ES, movies through the system's video decoder
- OUYA controller support with matching button names and icons
- Text entry with the OUYA's on-screen keyboard
- Game data is read from an `ouyaWind` folder on a USB drive or the internal storage, saves go to the internal storage
- Leaving the game and coming back keeps it where it was
