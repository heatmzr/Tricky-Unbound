<h1 align="center">Tricky Unbound</h1>

<p align="center">
  <b>SSX Tricky on your Android phone</b>, plus tablets, Android TV and Meta Quest (VR).<br>
  An unofficial fork of <a href="https://github.com/GiZcesi/OpenTricky">OpenTricky</a> by GiZcesi. Formerly OpenTricky-Android.
</p>

> [!IMPORTANT]
> **Bring your own game:** you need a disc image (`.iso` or `.xiso`) of ***SSX Tricky* for the original Xbox, USA
> release**. This is an early alpha, so expect bugs.

## Get it

- **Download** the newest app for your device from [Releases](https://github.com/heatmzr/Tricky-Unbound/releases), then
  follow its guide: [phone or tablet](docs/android/INSTALL.md), [Meta Quest](docs/quest/INSTALL.md) or
  [Android TV / Chromecast](docs/android-tv/INSTALL.md).
- **Or build it yourself** with the guides below. Please share the Releases page, not your own builds.

## Devices

| Device | State | Guide |
|---|---|---|
| **Android phone** (touch controls, or a pad such as a DualSense) | plays races, menus and saves | [Install](docs/android/INSTALL.md) · [touch controls](docs/android/TOUCH-CONTROLS.md) · [build](docs/android/BUILDING.md) |
| Android tablet | as the phone, with a tablet layout | [Install](docs/android/INSTALL.md) · [tablet notes](docs/android/TABLET.md) |
| Meta Quest | on a big flat screen; the 3D views are not checked in this version, please leave them off | [Install](docs/quest/INSTALL.md) · [controls](docs/quest/CONTROLS.md) · [build](docs/quest/BUILDING.md) |
| Android TV / Chromecast | runs on a Chromecast with Google TV at about 9–12 fps in races; speed work ongoing | [Install and build](docs/android-tv/INSTALL.md) |

On a PC, play [OpenTricky](https://github.com/GiZcesi/OpenTricky); on a Switch,
[OpenTrickyNX](https://github.com/DevCrashDay/OpenTrickyNX). The Windows build here is only for development
([building](docs/building.md), [differences](docs/pc-differences.md)).

### Phone: what you need

- arm64, Android 10 or later, OpenGL ES 3.2 (3.1 falls back), about 3 GB free for the game.
- Tested on a Snapdragon (Adreno) phone and the Android 14 emulator. Mali, Exynos and Tensor GPUs
  haven't been tested yet: reports welcome.
- Known issues: touch Ubers and flips are still being tuned; music mixing is fixed but untested in a race;
  custom tracks can show sky gaps on far slopes on Adreno.

## Features and progress

What this fork adds to OpenTricky. ✅ works · 🟡 works, still being tuned or tested · 🔧 in progress, off by default

| Feature | State | Notes |
|---|---|---|
| **Touch controls** | 🟡 | On-screen pad made for SSX: slide across grab buttons, drag-off to cancel a jump, a layout editor, an easy mode. Ubers and flips still being tuned. [Guide](docs/android/TOUCH-CONTROLS.md) |
| **Controllers on Android** | 🟡 | DualSense tested on a phone, with PS2 button pictures. Alpha 1 has no rumble from the game and sees only one pad; fixed in Alpha 2, not yet tried on a device. On Quest, Bluetooth controllers don't rumble yet. Other pads and two pads at once (each with its own rumble) not yet tested. |
| **Tap-to-select menus** | 🟡 | Tap menu items and swipe the carousels, in nearly every menu: Options, the Trick Book and its tutorial, name entry, outfits, boards, the rider's profile and the pause menu. A few screens still need the buttons, which stay visible there: save and load, the jukebox, results, points and the keyboard after a record. Tested on the Android emulator, and in part on a real phone. [Guide](docs/android/TAP-MENUS.md) |
| **Tablet layout** | 🟡 | The same app detects a tablet and uses a layout for holding it by its sides. Played on a Galaxy Tab S6 (60 fps in races); the latest control tweaks are not yet tried on it. [Guide](docs/android/TABLET.md) |
| **Play your own music** | 🔧 | In races, your music app keeps playing over the game: the game's own music steps aside, and its effects and voices are raised over your music, with a dip at "It's Tricky". In the menus your music is paused, unless you choose otherwise (Options → Extras → Music in menus). Fixed but not yet tested in a race on a real phone. [Guide](docs/android/MUSIC-MIXING.md) |
| **Extras in the game's Options** | 🟡 | A page in the game for this fork's switches: your own looks, the controls guide, tilt steering, a sharper picture, your music in the menus, the frame rate, and settings for mountain packs. It lists only what works on your device. Tested on Windows and the Android emulator; on a real phone only the sharper picture and the frame rate so far. |
| **Full-width menus** | 🟡 | The 3D scenes behind the menus fill wide screens; text and panels stay 4:3 in the centre. On by default on Quest, and on a new install on a phone or tablet (`Menus=Wide`). [Guide](docs/WIDE-MENUS.md) |
| **Meta Quest VR** | 🟡 | On Quest 3 with Touch controllers or a pad: the game on a big flat screen in front of you. It also has 3D views (a 3D screen, a chase camera, first person in progress), but they are **not checked in this version**: please [leave them off](docs/quest/INSTALL.md#3-play). [Guide](docs/quest/INSTALL.md), [controls](docs/quest/CONTROLS.md) |
| **Android TV / Chromecast** | 🟡 | Tested on a Chromecast with Google TV 4K (32-bit build): menus with the remote, races at about 9–12 fps and in slow motion. That was before Alpha 2, which has not been run on a TV yet. A Bluetooth pad and 2-player split screen are not yet tested there. [Guide](docs/android-tv/INSTALL.md) |
| **Local multiplayer** | 🔧 | Race each other on the same Wi-Fi, across devices. Off by default; so far tested only between Windows copies on one computer (up to 6 players), not yet on phones or Quest, and not available on TV. Use the same version on every device. [Plan](docs/netplay/PLAN.md) |
| **Load your own mountains** | 🟡 | Load track packs you built yourself, off by default (set in `settings.ini`). The game can list several packs. Works on Windows and Android; races on a pack are new. No tracks or pack-making tools are included. [Guide](docs/custom-tracks.md) |
| **SSX 3 courses** (planned) | 🔧 | A planned feature, not ready to play: riding *SSX 3* mountains in *SSX Tricky*, made from your own *SSX 3* disc. The first part inside the game is here, off by default and only tested on Windows. The tools that turn a disc into a course are still to come. No *SSX 3* content is included. |
| **Load your own riders** | 🟡 | Your own outfit textures and colours, and reshaped rider models (`XBOX_RIDER_FILES`, off by default), or a list of looks in the game's Options → Extras. Tested on Windows only; Quest, phone and TV not yet tested on a device. No custom riders are included. [Guide](docs/custom-riders.md) |
| **Load your own characters** | 🔧 | Whole pages of your own characters in the rider select, with outfits, boards and voices, from a folder you make. Off by default, only tested on Windows so far. No characters are included. [Guide](docs/custom-riders.md#characters-of-your-own) |
| **HD texture packs** | 🔧 | Runs on the Quest 3; on Android it loads within a tablet's memory limit in the emulator, not yet tested on real phones and tablets. [Guide](docs/android/TEXTURE-PACKS.md) |
| **Distance fog** | 🔧 | Softens the hard edge where the scenery stops being drawn. [Notes](docs/perf/README.md) |

## How it works

It isn't an emulator. The game's own Xbox code is translated to C on a computer, from a disc image, with
[xboxrecomp](https://github.com/sp00nznet/xboxrecomp), then compiled into an app for Android. The parts that
stood in for the Xbox's graphics, sound and controllers on a PC run here on OpenGL ES, Android's sound and SDL,
and on OpenXR for the headset. The app reads the pictures, music and videos from your own disc image.

## Help and bugs

Open an [issue](https://github.com/heatmzr/Tricky-Unbound/issues) here, not at OpenTricky. Say which device and release
you have, and what happened. Please don't attach game files or builds.

## Credits and licence

- Built on [OpenTricky](https://github.com/GiZcesi/OpenTricky) (its public source, 0.1.13),
  [OpenTrickyNX](https://github.com/DevCrashDay/OpenTrickyNX) and
  [xboxrecomp](https://github.com/sp00nznet/xboxrecomp). Everyone is credited in [CONTRIBUTORS.md](CONTRIBUTORS.md).
- [SSX-Library](https://github.com/GlitcherOG/SSX-Library) by Archy (GlitcherOG) and contributors was a reference for the
  game's file formats; the layout in our rider model tool follows it.
- [GPL-3.0-only](LICENSE), like OpenTricky's public source. Files marked MIT can be reused under MIT; third-party code keeps its own
  licence.
- A fan project, not affiliated with Electronic Arts, Microsoft, Meta, Google or the OpenTricky team. *SSX* and
  *SSX Tricky* are trademarks of Electronic Arts.
