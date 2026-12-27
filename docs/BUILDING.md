# Building and Testing

How to build the app, run it in the Azahar emulator, and run it on a real Nintendo 3DS. The commands below are for macOS; devkitPro and Azahar are also available for Windows and Linux.

The current build covers Steps 0 and 1 of the [checklist](CHECKLIST.md): the interface, Settings, playback of MP3, WAV, FLAC, Ogg Vorbis, Opus and M4A (AAC) files, and browsing by song, artist, album or folder.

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

## 6. What to check in this build

### Latest changes

Built and unit-tested on the computer, not yet tried on a 3DS:

- **3D:** raise the slider on Now Playing with each visualizer in turn. Look for a wrong direction (backgrounds should be behind, covers and lyrics in front), gaps at the left and right edges, and discomfort. Watch the speed with the timing display on, most of all Galaxy, Rainy Window and Spectrum, with Smooth edges on and off; lower the slider and check that everything is as before. Also go HOME and come back with it up.
- **Your year in music:** Most played > Your year (SELECT). Go through the pages both ways, keep the playlist, and check it in Playlists. After a few songs and a restart, the month's bar should have grown.
- **Languages:** Settings > Appearance > Language. Try each one, look for text cut short or running into something, and check that accents and Japanese show. Automatic should follow the console.
- **What's new:** Settings > Help & about > What's new scrolls and closes like Credits.
- **Update from GitHub:** confirmed from 1.0.0 to 1.1.0. Still to try: Wi-Fi off, and B during the download. A day after the last check, a message says when a new version is out.
- **Update from the computer:** put this build on the 3DS the usual way once, then try Option B above after any change: it should find the Mac, install and start again by itself (if the Homebrew Launcher opens instead, note it and start the app from there). Also try B during the download, and Update with `make update` not running.
- **HOME and START (fixes, first to check):** press HOME while music plays, and while it is paused: the HOME Menu opens, and Aqua Wave comes back where it was (the 3DS pauses an app's sound there). Close it from the HOME Menu, and open it again. Do the same in the `.3dsx` version, which used those services the same way. START no longer closes the Home Menu version. Also check the battery percentage, Dim screens, Idle screen off and the lid, whose services are now opened only while used.
- **Home Menu version:** the title is now "Aqua Wave" with a new icon in the banner's style (the Home Menu remembers names and icons by version, so this build has a new one; check that both show after an update). Install `aqua-wave.cia` once (Option C). Check the icon, the banner and its sound, that music plays, the C-Stick and ZL/ZR, the battery percentage, Dim screens, the computer page, an online lyrics search, sending to another 3DS, the lid and HOME while playing, and updating it with Option B.
- **Online lyrics:** search for one in the `.3dsx` version too (how HTTPS gets its random numbers was fixed).
- **Start:** the splash shows at once and moves smoothly, then fades into Home with the songs already there and the last song paused at its place. Add or delete a song on the computer: the list changes a moment after the start.
- **Effects** (Now Playing's top row): try each one alone, then several together, with headphones for Blurry and Around you. Listen for crackling, most of all with reverb, a heavy visualizer and 200% speed. Change songs and seek with an effect on.
- **Equalizer > My own:** move the bands while music plays (the change comes within a moment), restart the app and check they were kept.
- **Most played and Stats:** Home has one card for both, over five wider tiles. Full list (Y) opens the songs as a list, and B from it goes back to Home; holding A on the card still gives Play all and the rest.
- **Stats:** play a few songs, then open Most played on Home: the time grows only while music plays, and A plays a top song, artist or album.
- **Song details:** hold A on a song > Song details, in a list and in Up Next; compare a few files' bitrate and length with a computer.
- **Now Playing's top row** has five buttons now: check that their labels fit and are easy to tap.

### Confirmed in the last test

- Version 1.0.0: installing it with the QR code in FBI, Update finding the newest version, and themes from the SD card.
- Everything built before this round, the points still listed as open further down included.

### Confirmed in the round before

- Changing songs without a freeze.
- Home's new card look.
- Search: the magnifier opens the keyboard, results show artists, albums then songs, accents and punctuation don't matter, and a song plays within its album.

### Confirmed two rounds ago

- Sending to another 3DS both ways, chosen on a first screen: local wireless at about 450 KB/s (up from about 200) and Wi-Fi at about 550 KB/s.

### Still to check for sending to another 3DS

- Lyrics files and `cover.jpg`/`folder.jpg` arriving beside the songs; a playlist arriving with its songs in order; sending again (songs already there left out, a different file with the same name arriving as "Name (2)"); Stop on either side mid-way (no `.part` files left); wireless switched off or the consoles moved apart (a clear message after about 15 seconds); offline mode on; closing the lid while sending.

### From four rounds ago (looked good; a short stutter the first time the picker or a new style opens is expected)

- **Start-up:** the visualizers' pictures and fonts are now loaded the first time they are shown instead of all at start, so the app should start noticeably faster and use less memory. Please check:
    - start-up time, and that the visualizer shown at start has all its pictures from its first frame;
    - opening the picker: it opens at once and its previews fill in over a moment (a picture a frame); nothing should stay missing;
    - choosing a style not shown before (Rainy Window, Okay Hey, Cute Cat, Terminal): a short pause the first time is expected, but nothing should be missing or drawn in the wrong font.
- **Okay Hey:** its font now has only capitals (the app is about 0.5 MB smaller); accented letters in titles and lyrics (é, à, œ) should now show as capitals in the brush font (É, À, Œ), and in Spectrum's all-capitals title too.
- **Smaller things:** text cut short with "..." and the music analysis do less work each frame; long lists and the spectrum should look exactly as before.

### Still to check from earlier rounds

- **Four and five rounds ago:** Okay Hey shows no big word for a song without synced lyrics, and its text is centred, sharp and tilted; the picker staying open after a choice.
- **Six rounds ago:** Okay Hey's frame time with Smooth edges on (L+R+SELECT); pressing a preview in the picker darkens only that preview.
- **Seven rounds ago:** Simple; Handheld's sheen over the whole cover; Galaxy blue and purple again; Shop gone (if it was chosen, the app goes back to the default visualizer).
- **Before that:** Handheld (title centring, slower turn, looping background, music reaction), Galaxy's black hole and start-up time, Vinyl, Retro Media Player and 3DSamp.
- **Lyrics by hand:** the C-Stick scrolls (ZL/ZR no longer do); timed lyrics come back to the current line after 2.5 s.

### Confirmed in earlier rounds

- The look of Okay Hey (before this round's fixes); Rainy Window; the credits and the developer's name.
- Earlier: Terminal and Blocks; Cherry Bomb One at its own size.
- The Clock setting (24-hour or 12-hour).
- The new name (Aqua Wave and the `aqua-wave` folder), the 8-bit lyric fixes, Cute Cat's pictures, the picker order, the author name, start-up time and frame times.
- The first-launch welcome, and showing it again from Settings > Help & about > Welcome; the speed-up with Smooth edges on; Y switching between light and dark in the visualizer picker; Lyric Video; 8-bit; the 3×3 picker grouped by style.
- Before that: the visualizers' light and dark versions, ZL/ZR seeking, the gliding focus outline, Y between Now Playing and the library, the wide Queue button with the next song, the web page changes, the queue, Battery saving, scrolling lyrics by hand, online lyrics and the first set of visualizers.

### Earlier rounds

- **Lyrics fix:** after the last word of a line, the line now stays lit until the next line starts (it only dims for long instrumental breaks, when the dots appear).
- **Online lyrics** (this build includes curl; the 3DS needs Wi-Fi): hold A on a song without lyrics > **Find lyrics online**. A message says what was found (word-by-word, synced or plain) and the lyrics appear at once if the song is playing. On a song whose lyrics the app downloaded: **Find lyrics again** and **Delete downloaded lyrics** (lyrics you added yourself are never offered for deletion). **Settings > Music > Lyrics** downloads lyrics for every song that has none, one after another while you keep listening; press A on the row again to stop. Check that the results match the songs, and how long a library takes.
- **Visualizers:** Now Playing's middle button is now **Visualizer** (it shows the current one) and opens a picker: Classic (the song card; a "Lyrics" label next to the format when the song has lyrics), Lyrics (falls back to the card with "No lyrics"), Nostalgic, Flow, Aero bubbles and Spectrum. The last four react to the music; Flow, Aero bubbles and Spectrum also show the lyric line being sung. The choice is remembered. Please try them with Smooth edges on and off and tell me the frame times (L+R+SELECT), especially for Flow and Aero bubbles on an original 3DS.

### Confirmed before that

- Lyrics from `.ttml`, `.lrc` and `.txt` files; the frame-time readout (with Smooth edges on: CPU about 2 ms, GPU about 13 ms; off: GPU about 5 ms).

### Earlier rounds


- **Battery percentage:** the top right shows the charge (for example "87%") next to the battery. If your system doesn't allow it, the 5-step battery stays, without a number.
- **Continue where you left off:** play something from an album or playlist, wait a bit, press START to quit, and start the app again. Once the library is ready, the song is back, paused at the same place, in the same list (Show in list and next/previous follow that list).
- **Edit details:** hold A on a song > Edit details..., change a field (A opens the keyboard), Save changes. Try a song without tags, an MP3, a FLAC, a WAV and an Ogg (the Ogg message says it is kept in the app), and the song that is playing (it pauses briefly and continues). Then check the details in a player on a computer. Please try on copies of a few songs first.
- **Ordering a playlist:** in one of your playlists, hold A on a song > Move..., then Up/Down (or Left/Right for a page) or drag it with the stylus; A or Done keeps it, B or Cancel puts it back. Hold A on a playlist > Sort... to sort it by title, artist, album or file name.
- **Computer transfer:** Settings > Connections > Computer. On a computer on the same Wi-Fi, open the address shown and enter the code. Upload a few songs and a whole folder, make a folder, rename, move and delete something, and download a song. Press Stop on the 3DS: the new songs appear after the rescan. Also try a wrong code, the 3DS with Wi-Fi off, and music playing during an upload.

### Playlists (confirmed)

- **Home > Playlists** starts with **New playlist**: it opens the system keyboard; the new playlist opens empty and explains how to add songs.
- **Hold A** (or touch and hold) on a song, artist or album, then **Add to a playlist**: pick a playlist or make a new one. A message confirms it; adding a song twice says it's already there. A quick press of A still plays as before (on these rows it acts when A is released).
- **Now Playing > Add to playlist** (top left) adds the playing song.
- In one of your playlists, hold A on a song for **Move up**, **Move down** and **Remove**. Hold A on a playlist in the list for **Play**, **Rename...**, **Export to the Music folder** and **Delete...** (asks first).
- **SD card playlists:** copy an `.m3u` or `.m3u8` file (for example from a computer) anywhere into the Music folder. After the library scan it appears under Playlists with an "SD" chip and plays. Try one with Windows paths (`D:\Music\...`) and one with relative paths. Songs it can't find show as "Not found". **Copy to my playlists** makes a copy you can change.
- **Export** writes `Music/Playlists/<name>.m3u8`. Open it on a computer (next to the copied Music folder) in a player such as VLC to check it works.
- Your playlists live in `sdmc:/3ds/aqua-wave/playlists`; check they are still there after restarting the app.
- **Show in list** goes back to the playlist the music is playing from (now in the playing song's menu in Up Next).

### Step 2 controls (confirmed)

- **Now Playing has no duplicate buttons:** the control bar shows only Library, Show in list and Help (now Queue) while it is open.
- **Shuffle** (left of the controls) and **Repeat** (right; All → One → Off) work, show their state on the button and on the upper screen, and are remembered after restarting the app. With repeat Off, playback stops after the last song.
- **Sleep timer** (top of Now Playing): choose a length (−/+, or 15/30/60/90), Start; the button counts down, the music fades out over the last 10 seconds and then pauses. Try Turn off and Restart too, and the lid closed while it runs.
- **D-Pad focus on Now Playing:** Up/Down move between the top row (Add to playlist and Sleep timer), the timebar and the controls; Left/Right move along the controls (or seek on the timebar); A presses.

### Earlier changes (confirmed)

- **A on the playing song** (or tapping it) pauses it; again resumes it. A on any other song plays that one.
- **Now Playing screen:** **Now** (or Y) opens it, and the button turns into **Library**; Library, Back or B returns to exactly where you were in the list.
  - Drag the timebar knob or touch the bar: a bubble shows the time, and the song jumps there when you let go. Try MP3, WAV, FLAC and Ogg; MP3 may land up to about a second off.
  - With the timebar focused, D-Pad or Circle Pad Left/Right steps by Settings > Music > Seek step, 10 seconds by default (keep holding to move faster) and jumps when released.
  - X pauses; L and R skip; **Show in list** (or Y) goes to the song in the list it was started from.
- **Folders:** folders with no audio files anywhere inside no longer appear (after the library scan). A folder with only unsupported files such as `.wma` still appears.
- **Animations:** lists slide in row by row, the highlight glides, Settings, Now Playing, Help and messages slide or fade, and the upper screen animates on a track change. Check that nothing feels slow or gets in the way, on a New 3DS and if possible an original 3DS.
- **Settings > Battery saving > Animations Off:** everything changes instantly. The app then only redraws when something changes, so battery life should be a little better.
- Settings is now a scrollable list (Theme, Accent, Animations, Music library, Controls).

### Step 1: playback and library (MP3, WAV, library and lid confirmed; FLAC and Ogg still to try)

- **Home** lists Songs, Artists, Albums, Playlists and Folders. The first launch reads every song's tags (Home shows "Scanning..." and the lists show progress); later launches are fast because the details are kept in `sdmc:/3ds/aqua-wave/library.txt`.
- **Songs** is sorted A to Z with each artist shown on the right. **Artists** and **Albums** are sorted A to Z; an artist opens their songs (by album and track), an album opens its songs in track order.
- Choosing a song plays it. Try each format, mono and stereo files, and different sample rates (for example 44.1 and 48 kHz): pitch and speed should be right.
- The upper screen shows title, artist, album, format, the position in the list ("2 of 12") and a progress bar with elapsed and total time.
- When a song ends the next one starts on its own; after the last song in the list, the first one plays again.
- X pauses and resumes; L and R (or the on-screen buttons) skip. Previous restarts the current song if it has played for more than 3 seconds.
- **Show in list** (on the Now Playing screen, or Y there) goes back to the list the music is playing from (album, artist, all songs or folder) and highlights the song.
- A damaged file or an Ogg Opus file is skipped with a message saying why.
- **Lid closed:** while music plays, closing the lid turns the screens off and the music keeps going (L and R still skip). Pause first and closing the lid puts the console to sleep as usual.
- **Settings > Music > Music library** rescans everything (use it after editing tags on a computer). New or deleted files are noticed on every launch anyway.
- On an original (non-New) 3DS, check that MP3 and Ogg play without stutters, including while scrolling lists. Please report any stutter with the file's format and bitrate.

### Step 0: interface (already confirmed)

Upper screen:

- The track title, playing status ("Playing", "Paused", "Loading" with an icon), artist, album, format and position in the list are readable.
- The clock and battery level appear at the top right.
- Button hints along the bottom match what the buttons do.

Lower screen, buttons:

- D-Pad or Circle Pad Up/Down moves the selection; holding repeats. Pressing again at either end wraps around.
- D-Pad Left/Right moves a page at a time.
- A opens the selected item or plays a song. B goes back one level and reselects where you came from.
- X toggles play/pause, L/R skip to the previous/next song (wrapping around the list), Y jumps to the playing song.
- SELECT opens Settings (see below). Settings > Help & about > Help shows the controls; B, A, SELECT or a tap closes them. START exits.

Lower screen, touch:

- Tapping a row opens it or plays it. Swiping scrolls with momentum; touching a moving list only stops it.
- The Back, Settings (gear), Now, previous, play/pause, next and Queue buttons respond to taps and show a pressed state.
- After swiping, the next D-Pad press continues from a row that is on screen.

Settings (gear button or SELECT):

- Light/Dark and each accent colour apply to both screens straight away; Aqua is the default.
- Up/Down moves the highlight between rows, Left/Right changes the value, A toggles or steps it, B closes. Tapping Light, Dark, a colour or Controls works too.
- Text stays readable in both themes with every accent.
- After closing Settings, exiting and starting the app again, your choices are still there. They are stored in `sdmc:/3ds/aqua-wave/settings.ini`; deleting that file resets them.
- Playback buttons (X, L, R and the control bar) still work while Settings is open.

Feedback states:

- No `Music` folder: "No Music folder yet" with a **Check again** button.
- Empty folder: "This folder is empty" (mentions hidden non-music files, if any).
- `.wma` and similar files: a warning icon and "Not supported"; choosing one explains which formats to use.
- Large folders (hundreds of files, most noticeable on real hardware): a loading indicator while the folder is read.
- Messages appear above the controls, or at the top of the list when the selection is near the bottom.

Please also note anything hard to read on the real screens (contrast, small text, colours), since the palette has only been checked on a computer so far.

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
