<div align="center">

<img src="meta/banner.png" alt="Aqua Wave" width="256">

**A music player for the Nintendo 3DS, with the glossy charm of the DS and Wii era.**

</div>

Aqua Wave plays the music on your SD card and is built around what makes the 3DS special: two screens, real buttons and a touchscreen. It aims to feel like it belongs on the console: playful and full of personality, but always easy to use.

<div align="center">

<img src="docs/screenshots/home.png" alt="Home, with cards for the automatic playlists and tiles for the library" width="32%">
<img src="docs/screenshots/now-playing.png" alt="Now Playing, with the controls on the touchscreen" width="32%">
<img src="docs/screenshots/visualizer-picker.png" alt="Choosing a visualizer, in the dark theme" width="32%">

<img src="docs/screenshots/equalizer.png" alt="The equalizer with its five bands" width="32%">
<img src="docs/screenshots/most-played.png" alt="Most played, with the listening stats" width="32%">
<img src="docs/screenshots/your-year.png" alt="Your year in music, with the top songs" width="32%">

</div>

## Getting started

You need a 3DS with custom firmware. If yours isn't set up yet, follow [3ds.hacks.guide](https://3ds.hacks.guide).

### Install from the 3DS

<img src="docs/install-qr.png" alt="QR code that installs the latest version of Aqua Wave" width="235" align="right">

Scan this code with [3dsDL](https://github.com/ankushKun/3dsDL), and nothing has to be copied from a computer:

1. Connect the 3DS to Wi-Fi and open 3dsDL.
2. Choose **Scan QR Code** and point the camera at this code.
3. Press **Download**, then choose to install it.

FBI works too: **Remote Install**, then **Scan QR Code**.

It always installs the [latest release](https://github.com/shakyrattle/Aqua-Wave/releases/latest), as an app on the Home Menu.

<br clear="right">

### Or copy it to the SD card

Download one of the two versions from the [latest release](https://github.com/shakyrattle/Aqua-Wave/releases/latest):

- **Home Menu:** put `aqua-wave.cia` anywhere on the SD card and install it with a title installer such as FBI.
- **Homebrew Launcher:** copy `aqua-wave.3dsx` into the `3ds` folder.

### Then

Put your songs in a folder called `Music` at the top of the SD card, and start Aqua Wave.

If the app says "No sound", the console's DSP firmware hasn't been dumped yet. [Building and Testing](docs/BUILDING.md) explains how.

Later versions install from the app itself: Settings > Help & about > Update. It looks for one once a day, says when there is one and only installs it when you choose to. "Check daily" turns that off.

## Features

**Listening**

- Plays MP3, FLAC, WAV, Ogg Vorbis, Opus and M4A (AAC)
- Gapless playback, shuffle, repeat, a queue and a sleep timer
- Keeps playing with the lid closed, and picks up where you left off
- Equalizer with presets or your own five bands, and even volume between songs
- Sound effects: speed, karaoke, old radio, underwater, reverb, echo and more

**Your library**

- Browse by song, artist, album or folder, or search everything
- Make playlists, import and export them (`.m3u`, `.m3u8`), and mark favorites
- Automatic playlists: Recently added, Most played and Favorites
- Listening stats, song details, and editing of titles, artists and albums
- Your year in music: your top songs, artists and albums, and your hours month by month

**Lyrics and visualizers**

- Synced lyrics, word by word or line by line (`.ttml`, `.lrc`, `.txt`), with downloads from [LRCLIB](https://lrclib.net)
- 23 visualizers that move with the music, from a spinning vinyl to a falling-block game
- Stereoscopic 3D, with the console's 3D slider
- [Make your own](docs/THEMES.md) visualizer themes, or add ones made by others
- Light and dark themes with eight accent colors
- In English, French, Spanish, German, Italian and Japanese ([help with the translations](lang/README.md))

**Connections**

- Manage your music from a computer's web browser, over Wi-Fi
- Send songs, albums and playlists to another 3DS
- Updates itself from this page's releases, over Wi-Fi

The [checklist](docs/CHECKLIST.md) shows which of these are confirmed on a real console and which still need testing.

### A few of the visualizers

<div align="center">

<img src="docs/screenshots/cute-cat.png" alt="Cute Cat" width="32%">
<img src="docs/screenshots/vinyl.png" alt="Vinyl" width="32%">
<img src="docs/screenshots/galaxy.png" alt="Galaxy" width="32%">

<img src="docs/screenshots/8-bit.png" alt="8-bit" width="32%">
<img src="docs/screenshots/vaporwave.png" alt="Vaporwave" width="32%">
<img src="docs/screenshots/rainy-window.png" alt="Rainy Window" width="32%">

<img src="docs/screenshots/okay-hey.png" alt="Okay Hey" width="32%">
<img src="docs/screenshots/blocks.png" alt="Blocks" width="32%">
<img src="docs/screenshots/y2k-disc.png" alt="Y2K disc" width="32%">

</div>

Themes add more. This is [Fireflies](themes/fireflies/), the example from [the guide](docs/THEMES.md), by day and by night:

<div align="center">

<img src="docs/screenshots/fireflies-day.png" alt="The Fireflies theme in light mode" width="40%">
<img src="docs/screenshots/fireflies-night.png" alt="The Fireflies theme in dark mode" width="40%">

</div>

## Controls

| Button | What it does |
| --- | --- |
| A | Open or play; hold for options |
| B | Go back |
| X | Play or pause |
| Y | Switch between Now Playing and the library |
| L / R | Previous or next song |
| ZL / ZR | Jump back or forward in the song |
| SELECT | Settings |

Everything also works by touch.

## Building

Aqua Wave is written in C with [devkitPro](https://devkitpro.org) (devkitARM, libctru, citro2d and citro3d).

| Command | Result |
| --- | --- |
| `make` | Builds `aqua-wave.3dsx`, for the Homebrew Launcher |
| `make cia` | Builds `aqua-wave.cia`, for the Home Menu (needs `makerom` and `bannertool`) |
| `make update` | Builds the app and offers it to a 3DS over Wi-Fi, while developing |
| `make release` | Builds both and gathers the files of a release |
| `make lang` | Checks the translations against the code |
| `make test` | Runs the unit tests on the computer (needs the `tests` folder) |

[Building and Testing](docs/BUILDING.md) covers the setup step by step.

## Documentation

- [Changes](CHANGELOG.md): what is new in each version
- [Building and Testing](docs/BUILDING.md): setup, building and what to test
- [Making a visualizer theme](docs/THEMES.md): the guide, with an example
- [Translations](lang/README.md): correcting one, or adding a language
- [User Interface and Experience](docs/UI-UX.md): how every screen and control works
- [Visual Design Guide](docs/DESIGN.md): colors, shapes and motion
- [Features Checklist](docs/CHECKLIST.md): what is done and what is confirmed
- [Guidance for AI agents](AGENTS.md): how the code is organized and the rules for changing it

## Credits

Made by the **Shaky Rattle Team**. The libraries, fonts, services and art made by others are listed in the app, under Settings > Help & about > Credits, and in [the notes on assets](assets/README.md).

Aqua Wave is an unofficial project. It is not affiliated with or endorsed by Nintendo.

## License

Aqua Wave's own code and art are under the [MIT License](LICENSE). The libraries, fonts and other parts made by others keep their own licenses, listed in [THIRD-PARTY.md](THIRD-PARTY.md). Fraunhofer's AAC decoder is one to look at before redistributing the app: its license grants no patent rights.

## Transparency

AI was used for part of this project's development: Claude, Anthropic's AI model, helped write the code base. The ideas, the direction and the testing on real hardware come from the Shaky Rattle Team.
