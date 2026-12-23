# ouyaWind changelog

## 1.0.2

- The app is now listed as "Morrowind" on the OUYA

## 1.0.1

- New picture for the OUYA's game menu
- The letters of the O, U, Y and A buttons are now in the middle of their circles
- The menus, options and messages now follow the OUYA's system language: all German on a German OUYA, all English on an
  English one, whatever language the game data is in. In other languages Morrowind's own words are used where the data has them
- German game data: effects now name their attribute or skill ("Stärke festigen" instead of "Attribut festigen")

## 1.0

- First release
- Build: the release is signed with a key of its own, no longer with the debug key

## 0.2 (test build)

- New option Picture > Frame rate: "Up to 60" (default) or "30 steady", which shows every frame for exactly two display refreshes
- The on-screen keyboard's Done key now accepts the entered text at once

## 0.1 (test build)

- First Android port of Vita-Wind for the OUYA (Android 4.1.2, Tegra 3)
- New OpenGL ES 2.0 renderer, 960x544 scaled to the TV by the display hardware
- Sound through OpenSL ES, movies through the system's video decoder
- OUYA controller support with matching button names and icons
- Text entry with the OUYA's on-screen keyboard
- Game data is read from an `ouyaWind` folder on a USB drive or the internal storage, saves go to the internal storage
- Leaving the game and coming back keeps it where it was
