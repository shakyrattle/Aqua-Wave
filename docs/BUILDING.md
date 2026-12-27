# Building and Testing

How to build the app, run it in the Azahar emulator, and run it on a real Nintendo 3DS. The commands below are for macOS; devkitPro and Azahar are also available for Windows and Linux.

The [checklist](CHECKLIST.md) lists what the app can do and what is confirmed on a real 3DS.

## 1. Install the 3DS toolchain (once)

The app is built with [devkitPro](https://devkitpro.org)'s devkitARM, libctru, citro2d and citro3d.

1. Download `devkitpro-pacman-installer.pkg` from the [devkitPro pacman releases](https://github.com/devkitPro/pacman/releases/latest).
2. Install it. If macOS blocks double-clicking it, right-click the file and choose **Open**, or run:

   ```bash
   sudo installer -pkg ~/Downloads/devkitpro-pacman-installer.pkg -target /
   ```

3. Open a new Terminal window and install the 3DS packages. When asked which packages to install, press Return to accept all of them.

   ```bash
   sudo dkp-pacman -Sy
   ```

   ```bash
   sudo dkp-pacman -S 3ds-dev
   ```

   For online lyrics, also install devkitPro's curl (it brings mbedTLS for HTTPS). The Makefile finds it on its own; without it the app builds the same but can't download lyrics.

   ```bash
   sudo dkp-pacman -S 3ds-curl
   ```

   To play Opus songs, install devkitPro's libopus. The Makefile finds it on its own too; without it the app builds the same, and `.opus` files are marked "Not supported".

   ```bash
   sudo dkp-pacman -S 3ds-libopus
   ```

The Makefile looks for devkitPro in `/opt/devkitpro`, so you do not need to set environment variables. If you installed it somewhere else, set `DEVKITPRO` to that folder.

## 2. Build

From the project folder:

```bash
make
```

This creates `aqua-wave.3dsx` in the project folder. Run `make clean` to remove build output.

To build the Home Menu version too, `aqua-wave.cia`, put two extra tools in `tools/bin` (Git ignores that folder) or anywhere the shell finds them:

- `makerom`, from [Project_CTR](https://github.com/3DSGuy/Project_CTR/releases);
- `bannertool`, from [3ds-bannertool](https://github.com/carstene1ns/3ds-bannertool/releases) (no Mac version is offered: it has to be compiled from its source: all the `.cpp` files with `c++ -std=c++17` and the definitions in its `CMakeLists.txt`; Apple's compiler also needs `pad[padLength]` in `lz11.cpp` written as `pad[4]`).

```bash
make cia
```

What it is called and may use is in `meta/aqua-wave.rsf`; its banner is `meta/banner.png` and `meta/banner.wav` (made by `tools/make_banner.swift` and `tools/make_banner_sound.py`), and its icon is `icon.png` (`tools/make_icon.swift`). After changing the name or the icon, raise `CIA_VERSION` in the Makefile, or the Home Menu keeps showing the old ones. Everything else builds without these tools.

If the build stops with "devkitARM was not found", the toolchain from step 1 is missing or installed somewhere other than `/opt/devkitpro`.

## 3. Prepare some test music

The app plays the songs in the `Music` folder at the top level of the SD card, including its subfolders. Use real, tagged music (title, artist and album) so the Songs, Artists and Albums lists have something to sort. A useful test folder contains:

- a few albums in subfolders, mixing `.mp3`, `.flac`, `.wav` and `.ogg` files (more than six songs, so lists scroll);
- an album with several artists but no album artist tag (it should show "Various Artists"), and a few untagged files (they use their file and folder names);
- an unsupported audio file such as `.wma`, which should appear marked "Not supported";
- a non-music file such as `cover.jpg`, which should be hidden;
- an empty subfolder.

## 4. Test in Azahar (emulator)

1. Download Azahar from its [releases page](https://github.com/azahar-emu/azahar/releases) (the `macos-universal` build works on all Macs) and move it to Applications. If macOS blocks the first launch, right-click the app and choose **Open**.
2. Add test music to the emulated SD card: in Azahar choose **File > Open Azahar Folder > SDMC Folder** and create a `Music` folder there. On macOS this folder is `~/Library/Application Support/Azahar/sdmc`.
3. Choose **File > Load File...** and pick `aqua-wave.3dsx`.
4. Use the keyboard for the buttons and click the lower screen to touch it. Azahar's default keys are:

   | 3DS | Key | 3DS | Key |
   | --- | --- | --- | --- |
   | A | A | L | Q |
   | B | S | R | W |
   | X | Z | START | M |
   | Y | X | SELECT | N |
   | D-Pad | T, F, G, H | Circle Pad | Arrow keys |

   If you changed them, check Azahar's controls settings.

Azahar may log a warning that the shared font is missing. That is fine: it then uses its built-in replacement font, so text can look slightly different from a real 3DS.

To try the "No Music folder yet" state, rename the `Music` folder and choose **Check again** in the app.

## 5. Test on a real 3DS

You need a 3DS with custom firmware and the Homebrew Launcher. If your console is not set up yet, follow the community guide at [3ds.hacks.guide](https://3ds.hacks.guide).

### Option A: copy to the SD card

1. Turn the 3DS off and put its SD card in your computer.
2. Copy `aqua-wave.3dsx` into the `3ds` folder at the top level of the SD card (create it if it does not exist).
3. Create a `Music` folder at the top level of the SD card and add your test music.
4. Eject the SD card properly, put it back in the 3DS, open the Homebrew Launcher and start **Aqua Wave**.

### Option B: update the app from itself (quickest, once a build with Update is on the 3DS)

1. On the Mac, from the project folder, build and offer the app. It runs until Ctrl+C, and can stay on while `make` is run again in another Terminal tab. If macOS asks, allow Python to accept connections.

   ```bash
   make update
   ```

2. On the 3DS, on the same Wi-Fi: Settings > Help & about > **Update**, press **Y** (it looks for a computer instead of GitHub), then **Install**. The app closes and starts again by itself.

The `.3dsx` version replaces its own file on the SD card; the Home Menu version installs the new `.cia` (offered when the tools for it are there). Only these two files are offered, to anyone on the same network while it runs.

### Option C: the Home Menu version

Copy `aqua-wave.cia` to the SD card and install it once with a title installer such as FBI. It shares its settings, playlists and library with the `.3dsx` version. After that, update it with Option B.

### Option D: send to the Homebrew Launcher

1. Connect the 3DS and your Mac to the same network.
2. Open the Homebrew Launcher on the 3DS and press **Y**. It waits for a connection and shows its IP address.
3. On the Mac, from the project folder:

   ```bash
   make send
   ```

   If the console is not found, give its address, for example `make send IP=192.168.1.42`.

The app starts on the console when the transfer finishes. Press START in the app to return to the Homebrew Launcher.

**Sound on real hardware needs the DSP firmware.** Homebrew can only play sound if the console's DSP firmware has been dumped to `sdmc:/3ds/dspfirm.cdc`. The [3ds.hacks.guide](https://3ds.hacks.guide) setup includes this step (with the DSP1 homebrew); if it was skipped, run DSP1 once. Without it, the app works but shows "No sound". Azahar does not need it.

## 6. What to check on the 3DS

Try what you changed, then a few things that are easy to break:

- **Start:** the splash moves smoothly, then Home opens with the last song paused at its place.
- **Playback:** songs in several formats play without crackling, and changing songs is quick.
- **Lid and HOME:** music keeps playing with the lid closed. The HOME Menu opens while a song plays, and Aqua Wave comes back where it was.
- **Both versions:** the Homebrew Launcher (`.3dsx`) and Home Menu (`.cia`) versions behave the same.
- **Reading:** text is legible in the light and dark themes, and nothing is cut short in the other languages.
- **Visualizers:** they stay smooth with Smooth edges on, and with the 3D slider up. Hold **L+R** and press **SELECT** to show the frame times. Galaxy, Rainy Window and Spectrum are the heaviest.
- **Connections:** the computer page, sending to another 3DS and Update still work if you touched networking.

Then tick the feature in the [checklist](CHECKLIST.md), only once it is confirmed on a real 3DS.

## 7. Make a release

The app looks for new versions in the [releases](https://github.com/shakyrattle/Aqua-Wave/releases) of its repository.

1. Raise `VERSION` in the Makefile (three numbers, such as 1.1.0). If the name or icon changed, raise `CIA_VERSION` too. Say what is new in `CHANGELOG.md`.
2. Build and gather the files, in `release/`:

   ```bash
   make release
   ```

3. Commit and push, so the release's tag points to the code it was built from.
4. On GitHub, make a release with the tag `v` and the version (`v1.1.0`), paste `notes.md` as its text, and attach **every other file** in `release/`. Their names must stay as they are: the app reads `update.txt` of the latest release, then downloads `aqua-wave.3dsx` or `aqua-wave.cia` and checks its size and checksum.

The QR code in the README and the release notes (`docs/install-qr.png`, made by `tools/make_qr.swift`) holds the address of the latest release's `aqua-wave.cia`, so it never has to change unless the repository moves. It only works while the repository is public and has a release.

A release marked as a pre-release is not offered to anyone, so it can be used to try things.

## 8. Unit tests

The modules that do not depend on the 3DS (folder reading, the music library and its tag cache, tag reading, decoding the test files in `tests/fixtures`, list scrolling, player state, settings, and colour contrast for every theme and accent) have unit tests that run on your Mac with its normal C compiler. devkitPro is not needed:

```bash
make test
```
