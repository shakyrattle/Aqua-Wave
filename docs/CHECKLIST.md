# App Features Checklist

This checklist tracks the features planned for the app; checked items should reflect implemented and verified behavior. Refer to the [UI/UX guide](UI-UX.md) for the visual direction and interaction principles instead of inventing new patterns. The goal is a consistent, approachable experience that feels designed for the 3DS.

## Step 0 - The experience

Status: implemented and confirmed working in testing.

- [x] Establish a coherent DS/Wii-era, Y2K, and Aero-inspired visual style that remains readable on the 3DS.
- [x] Give the upper and lower screens complementary roles, keeping the current track and playback easy to find.
- [x] Make list navigation and playback usable with both physical buttons and the touchscreen.
- [x] Provide clear empty, loading, unsupported-format, and error states.
- [x] Provide a Settings screen, reachable by touch and buttons, whose choices are saved on the SD card.
    - [x] Light or dark theme.
    - [x] Selectable accent color, with the original blue as the default.
    - [x] Turn animations on or off (off saves battery by only redrawing when something changes).
    - More settings will be defined in later steps.
- [x] Animate the interface: lists slide in when changing level, the selection glides between rows, screens and messages slide or fade in, and the song details animate on a track change.
- [x] Hide folders with no audio files anywhere inside from the folder view.

## Step 1 - The basics

Status: confirmed working in testing, FLAC and Ogg playback included.

- [x] Audio files in the SD card's `Music` folder appear in the app.
- [x] Browse all songs, with entries sorted alphabetically.
- [x] Browse songs by artist, with entries sorted alphabetically.
- [x] Browse songs by album, with entries sorted alphabetically.

- [x] Play a selected song correctly.
- [x] Start the next song immediately when the current one finishes; after the last song, continue from the first.
- [x] Support the `mp3` format.
- [x] Support the `wav` format.
- [x] Support the `flac` format.
- [x] Support the `ogg` format.

- [x] Keep playing with the lid closed (screens off); let the console sleep when nothing is playing.

## Step 2 - The functionalities

Status: confirmed working in testing, the anti-aliased drawing (Smooth edges) and cached text included.

- [x] Provide easy-to-use playback controls.
    - [x] Play/pause (including pressing A on the song that is already playing).
    - [x] Previous/next song.
    - [x] Shuffle (remembered between launches).
    - [x] Repeat: all (default), one or off (remembered between launches).
    - [x] A Now Playing screen (the Now button, which becomes Library while it is open) with a movable timebar and large controls, without duplicating the control bar's buttons, and room for future features such as visualizers and lyrics.

- [x] Stop playback after a user-defined amount of time when sleep mode is enabled (Now Playing > Sleep timer; the music fades out over the last 10 seconds).

- [x] Create playlists in the app (Home > Playlists > New playlist, or hold A on a song, artist or album > Add to a playlist; rename, reorder, remove songs and delete). Saved as `.m3u8` files in `sdmc:/3ds/aqua-wave/playlists`.
- [x] Load playlists from the SD card (`.m3u` and `.m3u8` files anywhere in the Music folder, marked "SD"; they play as they are and can be copied into the app's playlists to change them).
- [x] Export playlists to the SD card (`Music/Playlists/<name>.m3u8`, with paths relative to that folder for players on a computer).
- [x] Order a playlist by hand: hold A on a song > Move..., then the D-Pad (Left/Right a page at a time) or the stylus moves it; A keeps the new place, B puts it back. Or sort it once: hold A on the playlist > Sort... by title, artist, album or file name.
- [x] Edit a song's details (hold A on a song > Edit details...): title, artist, album, album artist and track number. Written into MP3 (ID3v2), FLAC (Vorbis comments) and WAV (an id3 chunk) files, keeping everything else in them; for Ogg files the change is kept by the app (`sdmc:/3ds/aqua-wave/tag-edits.txt`). Saving runs in the background, with large file buffers (the first version froze for minutes on files that had to be rewritten).
- [x] Play the next song without a gap: the audio engine opens it before the current one ends and carries straight on (same sample rate and channels), or starts it the moment the current one has played out.
- [x] Drag the scroll bar to move quickly through a long list. In A-Z lists, a bubble shows the letter and the list lands on that letter's first entry.
- [x] Draw both screens with the GPU's 2x2 anti-aliasing (rendered at twice the size and averaged), so edges, curves and text look smooth. (Looks smoother on a New 3DS but felt slightly slower; now with Settings > Battery saving > Smooth edges On/Off, text laid out once and reused instead of every frame, and a frame-time readout with L+R+SELECT.) Testing found heavy visualizers ran at half speed with it on. Now animations keep real time when a frame is slow, the double-size screens have no depth buffer (less memory traffic for every pixel), and two hidden full-screen layers are gone; the overall speed-up is confirmed, frame times per visualizer still to measure.
- [x] Show the battery percentage next to the battery icon (from the MCU, as 3DSident does; the 0-5 level is used when it isn't available).

## Step 3 - The quality-of-life improvements

Status: everything here is implemented and confirmed working in testing.

- [x] Load and display static lyrics from the SD card (`Song.txt` next to `Song.mp3`; they scroll with the song).
- [x] Load and display time-synced lyrics from the SD card: `Song.ttml` (word by word, backing vocals, two singers, songwriters) or `Song.lrc` (line by line, or word by word with enhanced LRC), shown on the upper screen with words lighting up as they are sung (Now Playing > Visualizer > Lyrics). The line being sung stays lit until the next one starts (fixed after testing; confirmed).
- [x] Download lyrics to the SD card from the internet, from LRCLIB (lrclib.net, an open lyrics database): word by word when available (saved as `Song.ttml`), else line by line (`Song.lrc`), else plain (`Song.txt`). Hold A on a song > Find lyrics online (or Find lyrics again / Delete downloaded lyrics for lyrics the app downloaded); Settings > Music > Lyrics downloads them for every song without lyrics. Needs a build with devkitPro's curl (`sudo dkp-pacman -S 3ds-curl`); the 3DS build now includes it (curl 8.4.0 with mbedTLS), and the download path was checked against the real LRCLIB from a computer with the same settings and certificates. Confirmed on the console.

- [x] Scroll lyrics by hand: the C-Stick on a New 3DS, or a drag on the Now Playing screen on any model; plain lyrics stay where they were put. (Confirmed.)
    - [x] Timed lyrics now return to the line being sung 2.5 seconds after scrolling (was 5), and ZL/ZR no longer scroll (they seek) (confirmed).

- [x] Remember the latest track and its listening context (for example, an album, playlist, or all songs) so playback can resume after relaunching the app. (The song comes back paused at its position, in the list it was playing from; saved in `sdmc:/3ds/aqua-wave/resume.txt`.)

- [x] Show cover art: a picture inside the song (MP3/WAV ID3, FLAC, Ogg), or else an image in its folder (cover, folder, front, album or albumart first, then any JPEG or PNG). Shown on the upper screen.
- [x] On the web page, edit songs' details (one song, or several at once with optional track numbering) and manage the app's playlists (make, rename, delete, reorder by dragging, sort, remove songs, add ticked songs).

- [x] Cover art keeps the rounded corners of its frame (corners made transparent in the picture itself).
- [x] On the web page, select all songs of a folder, and save a folder, or the whole Music folder with the app's playlists, as one ZIP.
- [x] Reworked web page (confirmed): every row can be ticked (folders, songs, other files; Shift-click for a range, a box for everything shown), a selection bar to edit details, add to a playlist, find lyrics, move, download (several items as one ZIP) or delete, a ⋯ menu on each row, a filter box, and a LYRICS mark on songs that have lyrics.
- [x] Download lyrics from the web page, as on the 3DS: one song (Find lyrics, or Look for lyrics again), the songs in a selection (folders included), or every song without lyrics (Lyrics tab). The 3DS does the downloads with its own connection and the page shows the progress and can stop them. (Confirmed with the web page changes.)
- [x] The web page uses the app's theme (light or dark) and accent colour.
- [x] On the web page, fetch cover art for a folder: suggestions from iTunes and MusicBrainz for the folder's name, or a picture dropped in; saved as `cover.jpg` (at most 600 x 600, JPEG).
- [x] The computer transfer screen is modal: nothing hidden behind it responds.

- [x] Provide multiple visualizers that react to the audio: Now Playing > Visualizer picks Classic (the song card, with a Lyrics label when the song has lyrics), Lyrics, Nostalgic, Flow, Aero bubbles or Spectrum, and the ones after the cards show the synced lyric line being sung. (Confirmed working.)
    - [x] Reworked after testing: Nostalgic as a zooming trail tunnel in the spirit of early-2000s media players, Flow over a heavily blurred and moving copy of the cover, Spectrum with flat bars, drifting dust and smoke. New: Aurora and Y2K disc. (Tested; changes asked for below.)
    - [x] Second rework (confirmed): every visualizer follows the light or dark theme; titles shrink or wrap instead of ending in "..."; Spectrum with 32 smoother bars, lyrics at the top and the title (larger) and artist centred on the cover; Flow keeps lyrics on screen, centres the details on the cover without lyrics and moves more calmly; Aero redrawn with sprites (ribbons of light, rising and popping bubbles, soft lights); new Tiles (after a late-2000s console menu; now named Wii) and Vaporwave (sunset, palms and a neon grid).
    - [x] The visualizer picker is a scrollable two-column grid with a moving preview of each. (Confirmed; changes asked for below.)
    - [x] Picker changes: even spacing, previews kept inside their frames (the Vaporwave and Y2K disc floors spilled out), and a bar at the top saying styles change with the theme, with a Light | Dark switch (tap or Y; confirmed). Tiles became Wii, now renamed Channels; 3DS is now Handheld and Movie Maker Lyrics is Lyric Video (the old settings still work). (Confirmed.)
    - [x] Seven new visualizers, each with a light and a dark version: Handheld (squares and a disc case turning in 3D, coloured from the cover), Vinyl (a record player; the cover is the label), Lyric Video (a cheesy home-made lyric video), Retro Media Player (an early-2000s desktop player), 3DSamp (a late-1990s skinnable player with its playlist), Galaxy (a black hole and the Milky Way) and Shop (after a handheld shop's download screen; removed on request). Reworked after testing; all confirmed:
        - [x] Handheld: title and artist centred in their bar, a slower turn, the sheen kept inside the cover, a background that loops without a jump, and more reaction to the music (columns of squares light up with the spectrum; the glow and the case pulse on beats).
        - [x] Lyric Video (confirmed): a still background in the cover's colour, the lyric line as big as fits and centred, with an echo as it comes in and giant faint copies of the words sliding behind; the cover slideshow only when nothing is sung (no timed lyrics, or a break between lines).
        - [x] Galaxy: slower, and realistic: a black hole with its disc of hot gas bent over the top (a sprite made at start), hot spots orbiting in the disc, the Milky Way with dust lanes, and stars of different colours.
        - [x] Handheld again: the sheen now sweeps across the whole cover instead of stopping short of its right edge.
        - [x] Galaxy again: blue and purple colours brought back (nebulae, glow, disc, sky) in both themes.
    - [x] Picker as a 3×3 grid (three columns, smaller previews with the name on a strip), grouped by style one row each. (Confirmed.)
    - [x] Picker order: Classic first, Simple always last (Cute Cat moved up next to Vinyl and Lyric Video) (confirmed).
    - [x] 8-bit: a music player drawn like an 8-bit console game, with a pixel font, a pixelated cover and lyrics typed out in a text box. (Confirmed.)
        - [x] Lyric fixes: lines with look-alike letters from other alphabets (such as a Cyrillic "е"), curly quotes or an emoji now use the pixel font and type out instead of switching to the normal font; text in another script still types out; long lines use smaller pixels and stay inside the box. Checked with two word-timed TTML files (confirmed).
    - [x] Cute Cat reworked: the cat and the pattern pieces (paw, fish, yarn, sparkle, heart) are now pictures cut from the concept art and built into the app (`assets/`), instead of shapes drawn at start; the pattern fades behind the text (confirmed).
    - [x] Simple (cover, title and artist, white on black, still) (confirmed).
    - [x] Cute Cat uses the Cherry Bomb One font (built in from `assets/fonts/`); text with a character it lacks (such as Japanese) uses the system font.
    - [x] Picker order with the new styles: Classic, Lyrics, Flow / Vinyl, Lyric Video, Spectrum / Cute Cat, Aero bubbles / Aurora, Galaxy, Vaporwave / 8-bit, Handheld / 3DSamp, Retro Media Player, Nostalgic / Y2K disc, Channels, Simple.
    - [x] The app's author (shown in the Homebrew Launcher) is ShakyRattle.
    - [x] The developer is now "Shaky Rattle Team" (confirmed) (Homebrew Launcher and Settings > Help & about > Credits); Credits no longer lists things made for Aqua Wave itself (the 8-bit font, Rainy Window's pictures), and credits Poly Haven for Rainy Window's photos and textures.
    - [x] Visualizer picker: pressing a preview no longer turns the whole row a solid colour; only the touched preview darkens a little.
    - [x] Terminal (confirmed): a text-terminal visualizer in Bitstream Vera Sans Mono (`assets/fonts/VeraMono.ttf`), made of symbols, no cover, in the accent colour (light on near-black in Dark, ink on paper in Light): prompt, a box with the song, a time bar, a character spectrum and the lyric typed out with a cursor.
    - [x] Blocks (confirmed): a falling-block game that plays itself (`source/blocks.c`, tested on the computer), the classic pieces' shapes and colours, a 7-piece bag, clearing lines; animated with the music (speed with loudness, drops on beats, the grid and rim lighting up); NEXT, LINES, LEVEL, the cover, song and lyric beside the well.
    - [x] Rainy Window (confirmed): a window onto a misty town (Light) or a night city (Dark) with rain falling outside, drops landing on the glass and running down on beats, the song low on the glass and the cover as an instant photo on the sill; all pictures from `tools/make_rain_sheet.py` (`assets/rain.png`, `assets/rain_sky.png`).
        - [x] Changes after testing: drops no longer pop in and out (a new drop spreads out as it lands, one taken up by a running drop slides into it and fades, small ones slowly dry up, and a drop reaching the bottom fades with its trail); the window frame repainted with depth (a rounded sash, a step up to the casing, a sill standing out in front, lit from the top left, and the frame's shadow on the glass); the lyric line fades (the old one out, then the new one in, rising a little; away at a break); the view outside sways very slowly, and the rain's slant changes with the wind.
        - [x] Third round (confirmed), made realistic from CC0 photos and textures (Poly Haven): the view outside is a real photo, lens-blurred into bokeh (a courtyard with trees by day, a city at night); drops on the glass each show the view behind them upside down; hundreds of tiny drops, mist and water along the bottom stay on the glass; running drops leave beads and a trail that dries, and join the water at the bottom; the window is a recessed painted frame with an oak sill reflecting the view; the whole scene drifts slowly like a hand-held camera, the view outside moving further.
    - [x] Faster start-up and less memory: the visualizers' pictures and fonts are loaded the first time they are drawn (the upper screen's visualizer at once, the picker's previews a picture a frame) instead of all at start; Okay Hey's font has only capitals (`assets/fonts/marker-chars.txt`, with `text_upper` making accented letters capitals too); text cut to fit and the music analysis's bands are worked out once instead of every frame.
    - [x] Rainy Road (driving in the rain from the driver's seat) removed: the developer didn't like it. Its setting key `road` now reads as unknown, its pictures, photos and `tools/make_road_sheet.py` are gone, and so is the car photo's credit.
    - [x] Okay Hey: a black-and-white lyric-video style: grungy concrete, faint lyric lines drifting, a scrolling waveform, one big word at a time in Permanent Marker (popping in, some on a brush stroke), ink splatters, shakes and inverted flashes on beats, letterbox bars with the song (`assets/okay.png`, made by `tools/make_okay_sheet.py` from CC0 concrete textures).
        - [x] Fixes after testing: the word sits in the middle of the screen (the font is placed by its own rows instead of the system font's baseline); Permanent Marker is built at 64 points so the big words are sharp; each word is tilted a few degrees at random (`ui_turn_begin`).
        - [x] Without synced lyrics there is no big word at all (no more title and artist words on beats); the background stays as it is.
    - [x] The visualizer picker stays open after a choice, so styles can be tried one after another (B or Back closes it).
    - [x] Credits list Permanent Marker, Droid Sans, and Poly Haven for Okay Hey.
    - [x] Picker order with the new styles: Classic, Lyrics, Flow / Vinyl, Lyric Video, Okay Hey / Spectrum, Aurora, Galaxy / Cute Cat, Aero bubbles / Rainy Window, Vaporwave, Nostalgic / 8-bit, Blocks / Terminal, 3DSamp, Retro Media Player / Channels / Y2K disc, Handheld, Simple (since Rainy Road was removed).
    - [x] The app is named Aqua Wave (Homebrew Launcher, upper screen, welcome, web page; the file is `aqua-wave.3dsx`, and its settings, playlists and library are in `sdmc:/3ds/aqua-wave/`) (confirmed).

- [x] A queue (Up Next), as in Apple Music: hold A on a song, album, artist or playlist > Play next or Add to the queue; the Queue button (in place of Help, which moved to Settings) shows the playing song and what comes next, where songs can be played, moved (drag the grip, or Move...), removed or cleared. Queued songs carry over when another list is played.
- [x] Settings takes the whole lower screen (the control bar is hidden), and has a Seek step (5, 10, 15 or 30 seconds; 10 by default) for Left/Right on the time bar and Help at the end.
- [x] A Clock setting in Settings: 24-hour (default) or 12-hour with AM/PM, for the clock on the upper screen (confirmed).
- [x] Settings > Help & about > Credits: a window listing everything the app is made with (the developer, libraries, fonts, online services, characters and art), scrolled with Up/Down or a drag.
- [x] A Battery saving page in Settings: a Save battery switch for everything at once, Animations, Smooth edges, Offline mode (no network use), Dim screens (half the backlight, on models that report their brightness), Idle screen off (the lower screen's light goes off after 30 seconds without input while music plays) and 30 frames/sec.

- [x] Now Playing (confirmed): Y switches between Now Playing and the library; the Show in list button is gone (it is in the playing song's menu in Up Next) and the Queue button is wider, naming the next song; the focus ring glides between controls; ZL/ZR jump back or forward by the seek step.
- [x] A first-launch welcome over both screens: theme, accent colour, an offer to download lyrics in the background (when on Wi-Fi), the buttons, and how to connect a computer; Skip at any point, shown once (`welcome = done` in the settings file), and again whenever wanted from Settings > Help & about > Welcome. (Confirmed working.)

- [x] Send songs, albums, artists, folders and playlists to another 3DS nearby over local wireless (Send to a 3DS... in the options menu; Settings > Connections > Another 3DS to receive; lyrics and covers go too, playlists are recreated, songs already there are left out). (Confirmed working: about 200 KB/s, slow at the start.)
- [x] Faster local wireless sending: a quick start, only missing packets sent again, a bigger window and radio buffer. (Confirmed: about 450 KB/s, up from about 200.)
- [x] Sending to another 3DS over Wi-Fi (both on the same network), chosen with Local wireless on a first screen on both consoles. (Confirmed: about 550 KB/s.)
- [x] Search the library: the header's magnifier opens the keyboard; artists, albums and songs that match (ignoring capitals, accents and punctuation), best matches first; a song plays within its album. (Confirmed working.)
- [x] Automatic playlists: Recently added (the 100 newest), Most played (counted once a song plays half way) and Favorites (the heart on Now Playing, or Add to Favorites in a song's options), kept in `songs.txt`. (Confirmed.)
- [x] Home as cards: three large glossy cards for the automatic playlists, with their first songs' covers, over five tiles for Songs, Artists, Albums, Playlists and Folders; the Search row is gone (the magnifier stays). (Confirmed.)
- [x] Changing songs no longer waits for the SD card: lyrics are read, and the last song and play counts saved, in the background; the songs behind Home's covers are worked out only when the lists change. (Confirmed: skipping is smooth again.)
- [x] Optimization pass: the app file is about half as big (compressed fonts) for a quicker start, the library's files are read in big pieces, the visualizer pictures are decoded in the background, settings are saved in the background, and unused code is gone. Fixed: looking again for lyrics the app had downloaded always failed. (Confirmed.)
- [x] Songs opened ahead of time: the next song is opened a second and a half into the current one, so Next starts it almost at once. (Confirmed.)
- [x] Even volume (Settings > Music, off by default): loudness tags (ReplayGain, Opus R128) even out songs, never past their peak. (Confirmed.)
- [x] Equalizer (Settings > Music, off by default): Bass, Vocal and Small speakers. (Confirmed.)
- [x] Ready-made covers kept on the SD card (`covers/`), and album covers in the Albums list and search results. (Confirmed.)
- [x] Select several songs: play next, queue, playlist, Favorites, send, or remove from a playlist in one go. (Confirmed.)
- [x] Undo after removing songs from a playlist or Up Next. (Confirmed.)
- [x] The hidden timing display records the slowest moments (start-up, song change, visualizer picker) and saves them in `timing.txt`. (Confirmed.)
- [x] Opus songs (`.opus`, and `.ogg` with Opus inside). (Confirmed.)
- [x] M4A/AAC songs. AAC-LC and HE-AAC with Fraunhofer's FDK AAC; Apple Lossless inside .m4a is not supported. (Confirmed.)
- [x] Settings grouped in categories (Appearance, Music, Connections, Battery saving, Help & about), each with an icon and a summary; Home moves with the Circle Pad and its outline glides between cards; a smoother heart icon. (Confirmed.)
- [x] Settings > Appearance > List rows: Compact (default) or Spaced, taller rows that are easier to touch. (Confirmed.)
- [ ] Most played and Stats as one card on Home, opening one window with a Full list button. (Built, not yet tested on a 3DS.)
- [ ] Listening stats, with the time listened and the top songs, artists and albums. (Built, not yet tested on a 3DS.)
- [ ] Song details in a song's options. (Built, not yet tested on a 3DS.)
- [ ] My own equalizer: five bands, in a window from Effects or Settings > Music. (Built, not yet tested on a 3DS.)
- [ ] Sound effects on Now Playing: speed, Blurry, Karaoke, Old radio, Underwater, 8-bit, Around you, reverbs and echoes. (Built, not yet tested on a 3DS.)
- [ ] Splash screen while everything loads, with last time's songs at once and the Music folder checked in the background. (Built, not yet tested on a 3DS.)
- [ ] Updating the app from itself over Wi-Fi (`make update`, then Settings > Help & about > Update). (Download tested on the computer; installing and restarting not yet tested on a 3DS.)
- [ ] Home Menu version (`make cia`): icon, banner with sound, and updating itself. (Installing it and the HOME button are confirmed; the rest not yet tested on a 3DS.)
- [x] Visualizer themes from the SD card ([the guide](THEMES.md), and the example in `themes/fireflies/`): layers, formulas that follow the music, particles, pictures. (Confirmed.) Four visualizers that used other people's characters and textures left the app.
- [x] Installing from the 3DS with a QR code (3dsDL or FBI), in the README and the release notes. (Confirmed with version 1.0.0.)
- [x] New versions from the app's GitHub releases: Settings > Help & about > Update, and Check daily, which says when one is out. (Confirmed: 1.0.0 found, downloaded and installed 1.1.0.)
- [ ] What's new in Settings > Help & about: the changelog, built into the app. (Built, not yet tested on a 3DS.)
- [ ] Your year in music: a recap from the Most played window, with months, top songs, artists and albums, and a playlist of them. (Built, not yet tested on a 3DS.)
- [ ] Stereoscopic 3D on the upper screen: Now Playing, lyrics, the recap, the visualizers, and `depth` in themes. (Built, not yet tested on a 3DS: its speed and comfort can only be judged there.)
- [ ] French, Spanish, German, Italian and Japanese, following the console's language, with a Language setting. (Built and previewed on the computer; not yet tested on a 3DS, nor read by native speakers.)
- [x] Let a user connect to the app from a computer's web browser over a local connection to organize the music folder and transfer songs directly to the SD card. (Settings > Connections > Computer: an address and a 4-digit code on the 3DS; the page uploads songs and folders, makes, renames, moves and deletes, and downloads.)
