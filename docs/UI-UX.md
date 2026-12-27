# User Interface and Experience

The app is intended for the Nintendo 3DS, so its interface should make the most of the dual screens, physical buttons, and touchscreen. It should feel designed for a handheld and work comfortably whether the player is being operated by touch or buttons.

## Design direction

The visual direction is friendly and polished, inspired by Nintendo DS/Wii-era interfaces with a touch of Y2K and Aero gloss. For the visual language, screen composition, and review checklist, see the [Visual Design Guide](DESIGN.md).

Keep text and controls legible at the 3DS's screen size, maintain clear contrast, and make the current selection obvious. Use animation and visualizers to add delight without slowing navigation or obscuring useful information.

## Two screens, one experience

Treat the upper and lower screens as parts of the same interface, not as duplicated pages. A useful starting point is to give the upper screen room for the current track, artwork, lyrics, or a visualizer, while the lower touchscreen focuses on the library and playback controls. The exact layout can evolve, but the currently playing track and the way to control playback should always be easy to find.

## Music list

The music list must work with both buttons and the touchscreen.

### Buttons

- Use the D-pad or Circle Pad to move the selection through the list.
- Use A to open a selected folder or start a selected song.
- Use B to go back to the previous folder or view.
- Keep the selected item visible as the list moves.

### Touchscreen

- Scroll the list with a swipe.
- Open a folder or play a song with a tap.
- Make interactive rows and controls large enough to tap comfortably.
- Keep touch and button navigation in sync: touching an item updates the selection, and button navigation updates the visible focus.

## Playback controls

Playback controls should be easy to locate and understandable at a glance. Clearly distinguish play from pause, and show which track is playing. Make shuffle, repeat, and sleep-timer states visible when enabled; don't rely on color alone to communicate a state.

Visualizers and lyrics should complement playback rather than replace essential controls. When a track changes, provide clear feedback while keeping the listener's place in the library or playlist.

## Helpful feedback

Make important states understandable without requiring guesswork:

- Show a friendly empty state when the `Music` folder has no playable songs.
- Explain when a file cannot be played or a format is unsupported.
- Show progress or a clear result during longer actions such as loading a library, downloading lyrics, or transferring files.
- Confirm playlist changes and make failures visible with a useful next step.
- If an internet-dependent feature is unavailable, keep local playback and imported lyrics usable.

## Current controls and feedback

The implementation uses the following choices. The in-app controls screen (Settings > Help & about > Help) and the upper screen's hints show them too.

### Navigation

The lower screen opens on **Home**, made of cards. Three large glossy cards on top open the automatic playlists (below): **Recently added** (aqua, a clock), **Most played** (sunset orange, rising bars; it opens the window with the listening stats, below, and says "+ stats" after its count) and **Favorites** (pink, a heart). Each shows how many songs it holds ("Nothing yet" when empty) and the covers of its first songs (one per album, up to three, fanned out). Five smaller tiles underneath open **Songs**, **Artists**, **Albums**, **Playlists** and **Folders**, the lists each with their count (Folders has none). The D-Pad or Circle Pad moves between cards (Left/Right along a row, Up/Down to the nearest card in the other row), the focus outline gliding from card to card, and A opens one; a tap opens it too. Holding A (or touching and holding) on a large card that has songs gives Play all, Play all next, Add all to the queue, Add all to a playlist... and Send to a 3DS... Songs lists every song A to Z (with its artist on the right). Artists and Albums list names A to Z and open that artist's songs (ordered by album, disc and track) or that album's songs (in disc and track order). Folders is the folder browser. Each level remembers its selection when you come back to it.

**Search** (the magnifier button in the header of Home and every library list) opens the system keyboard with the last search in it. What matches shows as a list: the search itself first (A or a tap types it again; its row says how many were found, or "Nothing found"), then artists, then albums, then songs (at most 20, 30 and 300). The first match is selected. Matching ignores capitals, accents and punctuation ("cafe" finds "Café", "dont" finds "Don't"), and every word typed must appear; names that start with the words come first. Songs also match on their artist and album, after those that match on their title. An artist or album opens its songs; a song plays within its album, so the album goes on after it. Holding A gives the same options as in the Artists, Albums and Songs lists. Cancelling the keyboard, or typing nothing, leaves things as they were; the results update after a library scan.

**Automatic playlists.** They keep themselves up to date and play like any list (the songs after the chosen one follow):

- **Recently added:** the 100 newest songs, newest first. The app notes the day it first finds each song; songs it already knew before this was kept, and every song on the very first scan, are dated by their file.
- **Most played:** the 100 songs played most, with how many times on the right ("12 plays"); equal counts put the one played last first. A play counts once the song has played half way (or four minutes for long ones); starting it again counts again.
- **Favorites:** every favourite, the newest first. The heart on Now Playing makes the playing song a favourite (filled pink) or not; holding A on a song (in any list, or in Up Next) offers **Add to Favorites** or **Remove from Favorites**. Only songs in the Music folder's library can be favourites.

Play counts and favourites are kept in `songs.txt` in the app's folder (`sdmc:/3ds/aqua-wave/`), written a moment after each change. Each empty list explains how it fills up, with a Go back button.

Songs without tags still appear: the title falls back to the file name, the album to the folder name, and the artist to "Unknown Artist" (listed last). Albums without an album artist that mix several artists show "Various Artists"; albums with the same name in different folders stay separate.

| Input | Action |
| --- | --- |
| D-Pad or Circle Pad Up/Down | Move the selection. Holding repeats and speeds up; a new press at either end wraps around. |
| D-Pad Left/Right | Move one page up or down. |
| A | Open the selected item, or play the selected song (the list it is in becomes the play queue). On the song that is already playing, pause or resume it. On rows that have options (songs, artists, albums, playlists), A acts when released, so it can also be held. |
| Hold A | Open the selected row's options, such as **Play next**, **Add to the queue** or **Add to a playlist** (about half a second). |
| B | Go back one level (or to the parent folder), reselecting where you came from. |
| X | Play or pause. With nothing playing, plays the selected song. |
| L / R | Previous / next song in the queue, wrapping around. Previous restarts the song if it has played for more than 3 seconds. |
| Y | Open the Now Playing screen; on it, go back to the library. |
| ZL / ZR | Jump back or forward in the playing song by the seek step (Settings > Music > Seek step). |
| SELECT | Open or close Settings. |
| START | Exit to the Homebrew Launcher. In the Home Menu version it only says to press HOME, so the app can't be closed by accident. |

Touch on the lower screen:

- Tapping a row selects it and opens or plays it. A swipe scrolls with momentum and never activates a row; touching a list that is still moving only stops it.
- Tapping the song that is already playing pauses or resumes it.
- Touching and holding a row (without moving) opens its options, like holding A.
- The scroll bar on the right can be dragged with the stylus to move quickly through a long list. In A-Z lists (Songs, Artists, Albums, folders), a bubble beside the thumb shows the letter and the list lands on the first entry with that letter (folders before files in the folder view; numbers and signs under #).
- The header has a Back button below the top level, and a Search (magnifier) and a Settings (gear) button on the right. The control bar has Now (open the Now Playing screen; it becomes Library while that screen is open), previous, play/pause, next and **Queue** (Up Next; a badge counts the songs you queued) buttons. Each shows a pressed state; a button is greyed out when it has nothing to act on.
- After the list is swiped away from the selection, the next D-Pad press continues from a visible row rather than jumping back.

Feedback:

- The list loads in the background. A loading indicator appears only when reading a folder takes more than a few frames, and the previous list stays visible until the new one is ready.
- Missing `Music` folder, unreadable SD card and empty folders each get a short explanation and a button to check again or go back. Empty folders mention how many non-music files are hidden.
- The folder view leaves out folders with no audio files anywhere inside (once the library scan has run). Folders holding only unsupported audio stay, so their "Not supported" files can explain themselves.
- Unsupported audio files stay in the list with a warning icon and "Not supported". Choosing one explains which formats to use.
- Short messages appear above the control bar, or at the top of the list when they would otherwise cover the selected row.
- The playing song is marked in the list with animated level bars, or a pause icon when paused. A brief glow on the upper screen confirms a track change.
- The upper screen shows the playing state ("Playing", "Paused", "Loading", "Can't play" or "No sound"), title, artist, album, format, position in the queue, and a progress bar with elapsed and total time.

**Most played and stats.** The Most played card on Home opens a window with the time listened (and since when it is counted), the number of plays and how many different songs, over the top songs, artists and albums (Left/Right or a tap on the tabs). A or a tap plays the chosen one. **Full list** (Y) opens the Most played songs as a list, where holding A gives each song's options and several can be selected. Only time really heard counts, not pauses or jumps; it is counted from the first version that has it. It is kept in `songs.txt` with the play counts.

**Your year in music.** **Your year** (SELECT) in the Most played window opens a recap over both screens: a hello, the time listened, the song, artist and album of the year with the next ones below, the hours month by month, and a last page that keeps up to 50 top songs as a playlist ("My 2026"). A or Right goes on, B or Left goes back, a tap uses the buttons, START closes. Y on the first page shows the year before or after when there is one; in January it opens on last year. Each year is kept in its own file, `years/<year>.txt`. Months are counted from version 1.2.0; what was heard before is only in that year's totals.

### Options menu

Holding A (or touching and holding) on a row opens a small window over the lower screen, titled with the row's name. Up/Down and A, or a tap, choose an action; B, the × button or a tap outside closes it. X still plays or pauses.

- **Song:** Play, Play next, Add to the queue, Add to a playlist..., Select songs..., Song details, Edit details..., Send to a 3DS..., Add to Favorites (or Remove from Favorites). In one of my playlists also Move... and Remove from this playlist.
- **Artist or album:** Play all, Play all next, Add all to the queue, Add all to a playlist..., Send to a 3DS...
- **Folder (in the Folders view):** Send to a 3DS... (the folder with everything in it).
- **One of my playlists:** Play, Play all next, Add all to the queue, Sort... (when it has two or more songs), Rename..., Export to the Music folder, Send to a 3DS... (when it has songs), Delete... (asks first; "Keep it" is selected so a double press doesn't delete).
- **Playlist from the SD card:** Play, Play all next, Add all to the queue, Copy to my playlists.

### Selecting several songs

**Select songs...** in a song's options starts choosing in the shown list, with that song chosen already. Each song's icon becomes a circle, ticked when chosen, and the header counts them ("3 songs chosen"). A or a tap adds or removes a song; Up/Down, Left/Right and the scroll bar work as usual. Y or **All** chooses every song, or none when all are chosen. X, L and R keep their playback roles.

START or **Options** opens what to do with them: Play all next, Add all to the queue, Add all to a playlist..., Add to Favorites (or Remove, when they all are), Send to a 3DS..., and in one of my playlists Remove from this playlist. Doing one ends choosing; closing the window or the keyboard goes back to it. B or **Cancel** ends it. It works in Songs, an artist's or album's songs, playlists, folders, the automatic playlists and search results; only songs can be chosen, not folders or missing songs.

### Undo

Removing songs from one of my playlists, removing a song from Up Next and Clear Up Next show a message with an **Undo** button for six seconds. Tap it, or press SELECT while it shows, to put the songs back exactly where they were (if the music has moved on past their place in Up Next, they come next). In Up Next it goes away when another list is started or shuffle changes. Only the last removal can be undone.

### Up Next (the queue)

**Play next** puts songs right after the playing one; **Add to the queue** puts them after the songs already queued (both keep the songs' order). With nothing playing, either one starts playing them. A message confirms ("Sea Glass plays next", "Added 12 songs to the queue").

The **Queue** button in the control bar (it replaces Help, which moved to Settings) opens **Up Next** over the list or Now Playing, and closes it again. The first row is the playing song ("Now playing"); then the songs to come in play order. Songs you queued come first, marked with an accent edge, a queue icon and "Queued"; the rest of the list they were started from follows. Queued songs stay queued when another list is started, as in Apple Music.

- A, or a tap, plays a song now (the songs before it are skipped); on the playing song it opens Now Playing. Holding A, or touching and holding, opens its options: **Play now**, **Move...**, **Remove from Up Next**, **Add to a playlist...** and **Clear Up Next** (the playing song carries on). The playing song's options also have **Show in list**, which closes Up Next and shows the song in the list it was started from.
- **Moving:** drag a song by its grip (the three bars on the right) with the stylus, or choose Move... and use Up/Down; A or B puts it down. The header says "Moving a song". A song moved among the queued ones becomes queued; one moved below them doesn't.
- Shuffle keeps queued songs next; turning shuffle off keeps them too. Previous goes back as usual.
- B, Back or the Queue button closes it; Y opens Now Playing; X, L and R keep their playback roles; SELECT opens Settings.
- With nothing playing it explains how to queue songs.

### Playlists

Home > **Playlists** starts with **New playlist**, then my playlists A to Z, then playlists found on the SD card A to Z (marked with an "SD" chip). Each shows how many songs it has; A or a tap opens it, and choosing a song plays the playlist from there.

- **Making one:** New playlist (or New playlist... in the Add to a playlist window) asks for a name on the system keyboard (up to 32 characters; Cancel changes nothing). A name already in use gets " (2)" added. From the Playlists view the new, empty playlist opens and explains how to add music; from Add to a playlist the songs go straight in.
- **Adding:** Add to a playlist lists my playlists with their song counts. Songs already in the playlist aren't added twice; a message says what happened ("Added to "Road Trip".", "Made "Chill Mix" with 12 songs.", "Already in "Road Trip".").
- **Changing:** Remove, Rename and Delete act at once and are saved straight away; a message explains if the SD card couldn't be written.
- **Ordering by hand (Move...):** the song lifts off the list (an accent edge, a shadow and a grip) and the header says "Moving a song". Up/Down move it one place, Left/Right a page; dragging with the stylus moves it under the finger (near the top or bottom edge the list scrolls). A or **Done** saves the new order, B or **Cancel** puts it back. Only Cancel, Done and Help are in the control bar meanwhile.
- **Sort...** offers Title, Artist (then album and track), Album (then track) and File name. It sorts once, ties keep their order, and songs that aren't found go last; Move can fine-tune it afterwards.
- **Files:** my playlists are `.m3u8` files in `sdmc:/3ds/aqua-wave/playlists`. Playlist files (`.m3u` and `.m3u8`) anywhere in the Music folder are listed after the library scan. Their songs are matched to the library by path, ignoring letter case, or by folder and file name (so lists made on a computer, such as `D:\Music\Album\Song.mp3`, still work). Songs that aren't found stay in the list, dimmed with a warning icon and "Not found", and are skipped when playing.
- **SD card playlists** are never changed by the app. **Copy to my playlists** makes an editable copy.
- **Export to the Music folder** writes `Music/Playlists/<name>.m3u8` with song paths relative to that folder and `#EXTINF` titles, which most players on a computer understand. It replaces an earlier export of the same playlist, and isn't listed a second time under SD card playlists.
- **Show in list** (hold A on the playing song in Up Next) leads back to the playlist and the playing song in it.

### Song details

**Song details** (in a song's options, and in Up Next) shows its artist, album, length, format (with sample rate, mono or stereo), bitrate, file size, how often it was played and when last, the time listened, when it was added, and its file name. A, B or × closes it.

**Edit details...** opens a window listing Title, Artist, Album, Album artist and Track, with each value (or "Not set"). A or a tap opens the system keyboard for that field (digits only for Track); a field can be cleared. **Save changes** writes them; **Cancel** or B leaves the song as it was.

- MP3, FLAC and WAV files are changed on the SD card, so other players see the new details too. Only those five fields change; cover pictures and other details stay. The library, lists and play queue update straight away, without a rescan.
- Ogg files can't be changed yet: the details are kept by the app instead, which says so.
- The playing song can be edited: it stops for a moment while its file is written, then continues where it was.
- Saving happens in the background: "Saving the song's details..." stays on screen and everything keeps responding. Usually the details fit in the file's existing space and saving is instant; a file without room (for example an MP3 with no tags at all) is copied once with extra space, which takes a few seconds for a large file.
- If saving fails (a locked or full SD card), a message says why and the file is left as it was.

### Cover art

The upper screen shows the playing song's cover in place of the note, fading in once it is ready. The picture comes from the song itself (MP3 and WAV ID3 pictures, FLAC pictures, Ogg METADATA_BLOCK_PICTURE; the front cover when there are several), or else from an image in the song's folder: `cover`, `folder`, `front`, `album` or `albumart` (`.jpg`, `.jpeg`, `.png`) first, then any JPEG or PNG there. It is decoded in the background and shrunk to 128 x 128, with its corners rounded to match the frame. Very large pictures (over about 2600 x 2600 pixels or 12 MB) are skipped, and songs without a picture keep the note.

Small ready-made copies of the covers are kept in `sdmc:/3ds/aqua-wave/covers` (one for each different picture, 48 KB each), so a cover seen before appears without decoding the picture again. A song or image that changes is noticed by its size and date; **Scan again** looks at every picture afresh. The folder can be deleted at any time.

Albums show their covers in place of the disc icon, in the Albums list and in search results (larger with Spaced rows). They load one at a time for the rows in view; albums without a cover keep the disc.

### Lyrics

Lyrics come from a file next to the song with the same name: `Song.ttml`, then `Song.lrc`, then `Song.txt`. They are read when the song starts (a lyrics file added from the computer is picked up after the transfer stops).

- **On the upper screen:** with lyrics on and the song having some, the song card gives way to a compact header (small cover, title, artist, time and a thin progress line) above the lyrics. The current line sits near the top of the lyrics area and the lines glide up as the song moves on; lines leaving or arriving fade at the edges.
- **Word by word** (TTML, or LRC with word times): the current line's words go from dim to full brightness and rise slightly as they are sung; other lines stay dim. Backing vocals show smaller under their line, lit the same way. A second singer's lines are on the right.
- **Line by line** (LRC): the current line lights up as a whole.
- **Instrumental breaks** of 4 seconds or more show three dots that fill one after another and gently breathe until the next line.
- **No times** (TXT): all lines are readable and scroll with the song's progress.
- **Scrolling by hand:** on a New 3DS the C-Stick scrolls the lyrics; on any model, a drag up or down on the Now Playing screen (anywhere but the time bar, even starting on a button) moves them, the words following the stylus. Timed lyrics go back to the line being sung 2.5 seconds after the last scroll; plain lyrics stay where they were put until the song changes. (ZL and ZR seek instead, see Now Playing.)
- "Written by" and the songwriters show after the last line when the file names them.
- Lyrics are one of the visualizers (Now Playing > **Visualizer**, see below). Songs without lyrics show the song card with a "No lyrics" label instead.
- The line being sung stays lit after its last word until the next line starts; before a long instrumental break it dims as the dots appear.

**Finding lyrics online.** Holding A on a song (in the library) offers **Find lyrics online** when it has no lyrics file. The app asks LRCLIB (lrclib.net), an open lyrics database, first for an exact match (artist, title, album and length), then by search, keeping only results whose length is within 4 seconds. Word-by-word lyrics are saved as `Song.ttml`, else line-synced as `Song.lrc`, else plain as `Song.txt`, next to the song. A message says what was found, or that nothing was, that LRCLIB lists the song as instrumental, or that the service couldn't be reached. For songs whose lyrics the app downloaded, the menu offers **Find lyrics again** (replacing them) and **Delete downloaded lyrics** (in case they belong to another song). The app keeps a list of what it downloaded (`downloaded-lyrics.txt` in its folder), so lyrics files the listener added are never deleted or replaced. It needs Wi-Fi and a build with devkitPro's curl; otherwise a message explains.

**Settings > Music > Lyrics** downloads lyrics for every song without a lyrics file, one at a time in the background while music keeps playing. The row shows how many songs were checked and found; A on it again stops after the current song. A message sums up at the end (how many word-by-word, synced and plain). The computer's web page can ask for the same downloads (one song, a selection, or every song; see Computer transfer), and so can the first-launch welcome.
- With animations off, the lines jump instead of gliding; words still light up in time.

**Formats.** For time-synced lyrics, TTML (Apple Music style, word by word, as lyric editors such as Lyrics Composer export) is the richest. For simple line-synced lyrics, use LRC, the most widely supported format (`[01:02.50]A line of lyrics`, one time per line; several times can share a line, `[offset:+300]` shifts everything, and enhanced LRC adds word times like `<01:02.50>word`). For static lyrics, a plain `.txt` file (UTF-8), one lyric line per line and a blank line between verses.

### Gapless playback

The app tells the audio engine which song comes next (following shuffle and repeat). A second and a half into a song the engine opens the next one in the background, so Next starts it almost at once. When the current song has been fully decoded, it keeps filling the same sound queue, so it follows without a pause when both have the same sample rate and channels; otherwise it starts the moment the current one has played out. Skipping, choosing another song or changing the queue simply replaces the next song. Editing the next song's details, or opening the computer transfer screen, closes its file first.

### Starting up

A splash screen (water, bubbles, the logo and a progress bar) covers both screens while the app gets ready behind it: the settings, the songs, the last session, its cover and the visualizer's pictures. It stays at least about a second, and fades into the app; after six seconds it goes even if something is still loading. With Animations off it is still and goes at once.

The songs known from last time are there right away. The Music folder is checked for new, changed and removed songs in the background, and the lists change only if something did.

### Continuing after a restart

The playing song, the list it came from (all songs, an artist, an album, a playlist or a folder) and the position are saved when the song or play/pause changes, every half minute while playing, and on exit. At the next launch, once the library is ready, that song is back in its list, paused at that position, with a message; Play continues it. If the list is gone (a deleted playlist, a renamed album) the song is placed in all songs instead; if the song itself is gone, nothing is restored.

### Now Playing screen

The **Now** button (or Y) opens the Now Playing screen on the lower screen; the upper screen keeps showing the song's details. Y again (or the **Library** button, Back or B) returns to the library exactly where it was, so Y toggles between the two. While it is open, the control bar holds only **Library** and a wide **Queue** button that also names the next song ("Next: Song Title", or "Nothing next"), so no control appears twice. To find the playing song in its list, hold A on it in Up Next and choose **Show in list**.

- Top row: the **heart** (makes the playing song a favourite, or not; filled pink when it is one), **Add** (the playing song to a playlist), the **Visualizer**, **Effects** (filled while any effect is on) and the **Sleep timer** button (it shows the time left while the timer runs). The format and position in the queue sit between the times under the timebar.
- A movable timebar: drag the knob (or touch anywhere along the bar) to choose a position; a bubble shows the time, and playback jumps there when you let go.
- The music controls: previous, play/pause and next, with **Shuffle** on the left and **Repeat** on the right. Toggles are filled with a dot when on and labelled underneath (On/Off; All/One/Off). Repeat cycles All → One → Off: All starts the list again after the last song (the default), One replays the song, Off stops after the last song, leaving the first song ready. Shuffle plays every song in the list once in random order per round, starting with the chosen song; a new round never starts with the song just heard. Both are remembered between launches and shown on the upper screen beside the playing state.
- With buttons, the D-Pad moves a focus ring between the top row (Left/Right between its five buttons), the timebar and the controls row (Left/Right within the row), and A presses the focused control. The ring glides from one control to the next, changing size to fit (it jumps with animations off). On the timebar, Left/Right steps by Settings > Music > Seek step (10 seconds unless changed; half that while held) and jumps when released. X plays or pauses and L/R skip from anywhere.
- **ZL and ZR** jump back or forward by the seek step, from the library or Now Playing (not while a window or menu is open).

**Effects.** The button opens a window over the lower screen, after the sound filters of the 3DS's own music app. Everything is heard at once, can be combined, and is off again at the next launch, so a forgotten effect never surprises:

- **Speed:** 50% to 200% in steps of 5; the pitch follows, like a tape.
- **Blurry:** only what differs between left and right; what is in the middle (often the voice) goes. Mono songs become silent.
- **Karaoke:** the same, but the bass stays.
- **Old radio**, **Underwater** (muffled, wobbling), **8-bit** (coarse samples) and **Around you** (the sound circles from side to side).
- **Reverb:** Off, Room, Hall or Church. **Echo:** Off, Short or Long.
- **All off** resets everything; **Equalizer...** opens the equalizer.

The D-Pad moves between controls, Left/Right changes a slider or choice, A switches a filter; X, L and R still play and skip.

**Equalizer.** Its window has the presets and **My own**, five bands (80 Hz, 250 Hz, 1 kHz, 3.5 kHz and 10 kHz) from -12 to +12 dB. Moving a band chooses My own. It is remembered, and also opens from Settings > Music > Equalizer.

**Sleep timer.** The button opens a window over the lower screen: − and + change the length in 5-minute steps (5 to 180 minutes; D-Pad Left/Right), quick choices offer 15, 30, 60 and 90 minutes, and **Start** (A) begins it. While it runs the window offers **Turn off** (X) and **Restart**; B or a tap outside closes it. The time left shows on the button and on the upper screen. Over the last 10 seconds the music fades out, then playback pauses (and with the lid closed, the console can then go to sleep).

Seeking is exact for WAV, FLAC, Ogg, Opus and M4A. MP3 files have no index, so the app estimates the position (using the Xing table of contents in VBR files); it lands within about a second.

### Animations

With animations on, new lists slide in row by row (from the right going deeper, from the left going back), the selection highlight glides between rows, the header title fades in when it changes, the Now Playing screen rises in, Settings slides in, the controls screen fades in, messages slide in and fade out, and on a track change the upper screen glows briefly while the details slide in and the note bounces. The upper screen's background drifts gently. No animation blocks input.

With animations off, everything changes instantly, swipes stop when you let go, and the screens are only redrawn when something changes (and a few times a second for the clock and progress), which saves battery.

### Playback

- When a song ends, the next one in the queue starts at once; after the last one the queue starts again from the first.
- A song that can't be played (damaged, or an unsupported encoding such as Ogg Opus) is skipped with a message saying why. If no song in the queue can be played, playback pauses with an explanation.
- If the console's sound system can't start (on hardware, when the DSP firmware hasn't been dumped), browsing still works and the upper screen says "No sound" with the reason.
- While music plays, closing the lid turns both screens off and playback continues; L and R still skip. When nothing is playing, closing the lid puts the console to sleep as usual, and pausing with the lid closed lets it sleep.

## Settings

Settings opens from the gear button at the top right of the lower screen, or with SELECT. It is a scrollable list that takes the whole lower screen below the header (the control bar's buttons are hidden and can't be pressed while it is open); the upper screen's now-playing card stays in place, so playback and the listening context are never lost, and X, L and R still play, pause and skip. The library is exactly where it was when Settings closes.

Its first page lists five categories, each a row with a coloured glossy icon, its name, a short summary of what is inside on the right and a chevron. A or a tap opens the category's own page (its header shows its name); B or Back returns to the categories with the one just left selected.

- **Appearance** (violet, a moon; the summary says the theme and accent, such as "Light, Aqua"):
  - **Theme:** Light or Dark.
  - **Accent color:** Aqua (the default blue), Indigo, Grape, Berry, Cherry, Sunset, Lime or Silver. The accent colours the header, buttons, icons and surfaces; each accent comes with a contrasting highlight colour for focus and the playing state.
  - **List rows:** Compact (default, 28-pixel rows, six on screen) or Spaced (38-pixel rows, easier to touch). Applies to the library lists (songs, artists, albums, playlists, folders, search and the automatic playlists) (`list_rows = compact` or `spaced`).
  - **Clock:** 24-hour (default, "14:05") or 12-hour ("2:05 PM"), for the clock at the top of the upper screen (`clock = 24h` or `12h` in the settings file).
  - **Language:** Automatic (default: the console's own language, or English if the app doesn't have it), English, French, Spanish, German, Italian or Japanese, with Left/Right or A. It changes at once (`language = auto`, `en`, `fr`, `es`, `de`, `it` or `ja`). Song names are never translated. The computer page, the changelog, the credits' details and most visualizers' names are in English.
- **Music** (aqua, a note; the summary gives the song count, or "Scanning..."):
  - **Music library:** shows how many songs were found and rescans the Music folder, reading every file's tags again (for tags edited on a computer). Added and removed files are picked up at every launch without this.
  - **Lyrics:** downloads missing lyrics (see Lyrics).
  - **Even volume:** Off (default) or On. On, songs with loudness tags (ReplayGain, or Opus's own) are turned down or up to the same level, using the song's value, or else the album's. Louder only as far as the song's peak allows, so it never distorts. Songs without these tags play as they are. It starts with the next song opened (`even_volume = on` or `off`).
  - **Equalizer:** Off (default), Bass (more bass), Vocal (voices forward, less bass) or Small (for small speakers such as the 3DS's own: less of the deep bass they can't play, clearer highs) with Left/Right; A or a tap opens the equalizer window, with **My own** (see Now Playing). It uses more battery, most on an Old 3DS (`equalizer = off`, `bass`, `vocal`, `speakers` or `custom`, and `equalizer_levels` for My own).
  - **Seek step:** 5, 10 (default), 15 or 30 seconds: how far Left/Right move on Now Playing's time bar per press (half that while held).
- **Connections** (green, an arrow out of a tray; the summary says "Offline mode is on" when it is):
  - **Computer:** opens the computer transfer screen (see below).
  - **Another 3DS:** receives songs from another 3DS nearby (see Sending to another 3DS).
- **Battery saving** (amber, a battery; the summary says Off, On or "Some on"): see below.
- **Help & about** (slate, a question mark):
  - **Help:** opens the controls screen.
  - **Welcome:** shows the first-launch welcome again (it starts from the first page, with the current choices selected).
  - **Update:** looks for a new version in the app's GitHub releases. It says which version there is and how big it is, and **Install** (A) replaces the app and starts it again; "You have the newest version" when there is nothing newer. The new file is checked in full before the old one is replaced; B stops the download and nothing changes. The Home Menu version updates itself the same way. Unavailable in offline mode. For development, Y looks for a computer on the same Wi-Fi instead (`make update` in the project's folder); Y again goes back to GitHub.
  - **Check daily:** On (default) or Off. Once a day, after the app has opened, it asks GitHub quietly whether there is a new version. If so, a message says so and the Update row reads "A new version is out!". Nothing is downloaded or installed by itself, and nothing is asked in offline mode or before the welcome is done.
  - **What's new:** the changes in each version, newest first, in the same window as Credits.
  - **Credits:** opens a window listing who and what made the app: the developer (Shaky Rattle Team), the libraries (devkitPro's, the decoders, and curl with Mbed TLS and zlib in builds with online lyrics), the fonts, the online services (LRCLIB, and the cover art searches of the computer page), and the art, photos and textures that come from others (things made for Aqua Wave itself are not listed). Up/Down (or the Circle Pad) scroll it, Left/Right a page, or drag it; a scroll bar shows where you are; B, A, SELECT or a tap outside closes it.

**Battery saving**:

- **Save battery:** All on / All off sets every option below at once (all on: animations and smooth edges off, the others on). When only some are on, neither side is lit.
- **Animations:** On (default) or Off.
- **Smooth edges:** On (default) or Off. On draws both screens at twice their size and lets the GPU average them down (2x2 anti-aliasing), so edges and text look smooth; Off is lighter on the GPU and battery. It changes at once. Animations follow the clock rather than the frames drawn, so if a heavy visualizer can't be drawn 60 times a second, it moves at its usual speed (less smoothly) instead of in slow motion.
- **Offline mode:** Off (default) or On. On, the app never uses the network: Find lyrics online, Settings > Music > Lyrics, Computer, Another 3DS and Send to a 3DS say that offline mode is on instead, and a lyrics download in progress stops after the current song.
- **Dim screens:** halves both screens' backlight while the app runs (never below a readable level). The system's brightness comes back when leaving for the Home Menu, sleeping or exiting. On models that can't report their brightness (the original 3DS family), it says so and leaves the brightness alone.
- **Idle screen off:** while music plays, the lower screen's light goes off after 30 seconds without a button or touch; any button or touch lights it again (that first touch isn't taken as a tap). The upper screen and its visualizer stay on.
- **30 frames/sec:** draws every other frame, lighter on the GPU; input, sound and timing still run at full speed.

Changes apply to both screens immediately, so the screens act as a live preview. They are saved to `sdmc:/3ds/aqua-wave/settings.ini` when Settings closes (and on exit). If the file is missing or unreadable, the defaults (Light, Aqua) are used; if saving fails, a message says so.

With buttons: Up/Down moves between rows (the focused row has the highlight outline), Left/Right changes the value, A toggles or steps a value, or opens the row, B goes back (from a category page to the categories, else closes), and SELECT or START closes Settings. X, L and R keep their playback roles, and Y shows the playing song in its list. With touch: swipe to scroll, tap a choice (Light or Dark, On or Off, a seek step, 24-hour or 12-hour, a colour) or a row that opens something. A control acts when the touch is released over it. Changing page slides the new one in from its side.

New settings go on the page of the category they belong to.

## Computer transfer

Settings > Connections > **Computer** starts a small web server on the 3DS so the Music folder can be organized from a browser on a computer, tablet or phone on the same Wi-Fi.

- The lower screen shows the address to open (for example `http://192.168.1.23`, or with `:8080` when port 80 can't be used) and a 4-digit code in boxes, new each time. It then says whether a browser is connected, shows the song arriving with a progress bar, and counts the files received.
- The page asks for the code first. Five wrong codes lock it for 30 seconds. Everything on the page stays inside the Music folder.
- The page looks like the app (glossy aqua header, glass panels, rounded rows with folder, note, playlist and warning icons) and follows the computer's light or dark setting. It lists folders first, then files with their format and size; files the 3DS can't play say so.
- **Add songs** and **Add a folder** (keeping its subfolders), or drag files and folders onto the page. Uploads run one after another with progress; a file that already exists asks Replace, Replace all or Cancel. Hidden system files (such as `.DS_Store`) are skipped.
- **New folder**, and a **Filter this folder** box that narrows the list by name. Songs with a lyrics file beside them are marked **LYRICS**.
- **Every row can be ticked:** folders, songs and other files. Clicking a file's row (or its tick box) ticks it, Shift-click ticks a range, and the box above the list ticks everything shown; clicking a folder's name opens it. Ctrl/Cmd+A ticks everything shown, Escape clears, Delete deletes what is ticked (asking first).
- **Selection bar** (stays at the top while scrolling): what is ticked ("2 folders, 5 songs selected"), **Edit details**, **Add to playlist** and **Find lyrics** (for the songs, including every song inside ticked folders), **Move** (a folder picker), **Download** (one file as it is; anything more as one ZIP), **Delete** and **Clear**.
- **Row menu:** each row's **⋯** button (or a right-click, or Enter on a focused row) lists what applies to it: Open, Edit details, Add to playlist, Find lyrics (Look for lyrics again when it has some; lyrics the listener added are never replaced), Rename, Move, Download or Save as ZIP, and Delete.
- **Song details:** editing one song shows all its fields (any can be cleared). Editing several shows the fields they share; empty fields keep each song's own value, and **Number them 1, 2, 3...** sets the track numbers in the order shown. MP3, FLAC and WAV are changed in the files; Ogg details are kept by the app, as on the 3DS.
- **Lyrics tab:** explains where lyrics come from and offers **Find lyrics for every song without them** (asking first). The 3DS does the looking up, with its own Wi-Fi, one song at a time while music keeps playing; the tab shows the progress (songs looked at, the song being looked up, how many were found word by word, line by line, as plain text or not at all) and **Stop**. A small card in the corner shows the same progress on the other tabs; when it is done a message sums up and the folder view refreshes. With offline mode on, or a build without online access, the tab says why lyrics can't be downloaded.
- **Playlists tab:** the app's playlists with their song counts, **New playlist**, **Rename** and **Delete**. Opening one lists its songs (title and artist; missing ones dimmed, "Not found"). Drag a song by its handle, or use the arrows, to move it; **Sort by** title, artist or file name; the bin removes a song. Changes are kept until **Save** ("Unsaved changes" shows meanwhile, and leaving asks first). **Add to playlist** from the Music folder tab adds the ticked songs to a playlist or a new one, skipping songs already in it.
- A song playing on the 3DS whose file is changed, renamed or deleted from the page stops for a moment and starts again (or is skipped if it is gone).
- The transfer screen is modal: only Back, **Stop** (or **Try again**) and the previous/play/next buttons respond; touches elsewhere do nothing.
- **Save folder** downloads the shown folder as a ZIP (a folder's row menu has **Save as ZIP** too). At the top level it is **Save everything**: the Music folder and the app's playlists in one ZIP, the playlists in a `Playlists` folder beside `Music` with paths such as `../Music/Album/Song.mp3`, so they work after unzipping. Songs are stored as they are, and the browser shows the download's progress.
- **Cover art** (inside a folder) opens a window with suggestions from iTunes and MusicBrainz for the folder's name and its parent's (years, formats and disc numbers left out); the words can be changed and searched again. A picture can also be dropped in or chosen. The chosen picture is shrunk to at most 600 x 600 and saved as `cover.jpg` (asking before replacing one). The window says that the search words go to those services.
- The page takes the app's colours (light or dark theme and accent) when it loads; before that, and with an older app, it follows the computer's light or dark setting.
- B, Back or **Stop** ends the transfer. If anything changed, the library rescans (reading the edited songs' details again), playlists reload and the folder view reloads, with a message. Music keeps playing meanwhile (X, L and R work), and the console stays awake with the lid closed while the transfer runs.
- Without Wi-Fi, the screen explains how to connect and offers **Try again**.

## Sending to another 3DS

Songs can go from one 3DS to another, one of two ways, chosen first on both consoles (the same way on each; the last one used is highlighted next time):

- **Local wireless:** the consoles talk directly, as in local multiplayer games (no router or internet), so it works anywhere with the two close together.
- **Wi-Fi:** both consoles on the same Wi-Fi network, as at home. The sender says on the network what it offers; the receiver lists the senders it hears and connects to one. This can be faster than local wireless.

Both consoles need Aqua Wave: the 3DS's Download Play can't send homebrew.

- **Choosing the way:** Send to a 3DS... and Settings > Connections > Another 3DS first show **Local wireless** and **Wi-Fi** as two cards (Up/Down and A, or a tap; B or **Cancel** closes). The sender gathers its files meanwhile.

- **Sender:** hold A on a song, album, artist, folder or one of my playlists and choose **Send to a 3DS...**. "Getting the files ready" gathers the songs, with each song's lyrics file (`.ttml`, `.lrc`, `.txt` of the same name) and its folder's cover picture (`cover`, `folder`, `front`, `album` or `albumart` `.jpg`/`.jpeg`/`.png`). It then shows the title, the number of files and their size, and a 4-digit code in boxes, and asks to open Settings > Connections > Another 3DS on the other console and choose the same way (on Wi-Fi, the two must be on the same network). Up to 4000 files go at once (the screen says "the first 4000" when there are more).
- **Receiver:** Settings > Connections > **Another 3DS** looks for consoles that are sending and lists each one (the owner's name, the title, songs/folder/playlist, files, size and code); Up/Down or a tap chooses, A or **Connect** connects. The sender then shows "*Name* is looking at it", and the receiver shows what is offered with **No thanks** (B) and **Receive** (A). When the SD card hasn't room, it says how much is needed and free.
- **Where files go:** into the Music folder, keeping their folders as on the sender (a folder or album arrives as its folder). A song already there with the same size is left out; a different file with the same name arrives as "Name (2)". A playlist is also made in the receiver's playlists, with its songs in order (a name already taken gets " (2)").
- **While it goes:** both screens show the file arriving, a progress bar, the speed and the time left. Over local wireless the speed builds up over the first seconds as the app finds how much the radio takes; packets that go missing are sent again on their own, without slowing down for the odd lost one. Music keeps playing (X, L and R work) and the console stays awake with the lid closed. Files are written under a temporary name and only take their own name once complete.
- **Stopping:** B, Back or **Stop** on either side ends it; the other side says so. Files that fully arrived are kept and the half-written one is removed. If the other console goes quiet for 15 seconds (moved away, wireless switched off), both sides say the other 3DS stopped answering; on Wi-Fi a dropped connection is noticed at once.
- **At the end:** the sender says "Sent to *Name*", the receiver how many new files arrived (and how many were already there); A or **Done** closes, and the receiver's library rescans so the songs show at once. "*Name* said no thanks" tells the sender when the offer was declined.
- If local wireless can't start (wireless off), the screen says how to switch it on; on Wi-Fi without a connection, it says to connect both consoles to the same network. The screen is modal like the computer transfer's: only its buttons, Back and the previous/play/next buttons respond.

## Visualizers

Now Playing's middle button, **Visualizer**, shows the current visualizer's name and opens a picker that covers the lower screen. A bar at the top says that styles change with the theme and has a **Light | Dark** switch (a tap, or Y) that changes the app's theme at once, so both looks can be compared in the previews and on the upper screen. Below it, a grid of three columns (as far apart across as down), grouped by style one row each (Classic, Lyrics and Flow; Vinyl, Lyric Video and Okay Hey; Spectrum, Aurora and Galaxy; Cute Cat, Aero bubbles and Rainy Window; Vaporwave, Nostalgic and Y2K disc; 8-bit, Blocks and Terminal; 3DSamp, Retro Media Player and Channels; then Handheld, any themes from the SD card, and Simple), Classic always first and Simple always last, with a small moving preview of each visualizer, its name on a strip along the bottom, a tick on the current one and a "No lyrics" mark on Lyrics when the song has none; the previews scroll under the bar and nothing in a preview spills out of its frame. Up/Down move a row, Left/Right a column, A (or a tap) chooses: the visualizer shows at once on the upper screen and the picker stays open, so others can be tried one after another (while a finger is down only the touched preview darkens a little); B or Back closes, and swiping scrolls; the focus outline glides between tiles. The choice is remembered (`visualizer` in the settings file; older files with `lyrics = off` become Classic, and the setting keys of renamed styles stay as they were: `tiles` and `wii` are Channels, `3ds` is Handheld, `moviemaker` is Lyric Video; Terminal `terminal`, Blocks `blocks`, Rainy Window `rain` and Okay Hey `okayhey`; a theme is `theme:` and its folder, and the key of a style that was removed is taken as a theme's folder).

**Stereoscopic 3D.** With the 3D slider up, the upper screen has depth, as strong as the slider says. On the now-playing card the cover floats in front of the panel and the line being sung comes forward; in the visualizers, skies, stars and mountains lie behind the screen and covers, titles and lyrics in front. Handheld's case is truly solid: each eye sees it from its own side. 8-bit, Terminal, Blocks, Retro Media Player and 3DSamp stay flat apart from their lyrics, as the screens they imitate are flat. Depths stay small, so it is comfortable to look at. With the slider down nothing changes, and nothing is drawn twice. Models without 3D (the 2DS family) are not affected.

Every visualizer except Simple follows the theme, with a light and a dark version. Song titles and artist names shrink to fit (and use a second line when needed) instead of being cut short, and lyric lines wrap within the screen.

- **Classic:** the song card. A "Lyrics" label next to the format says the song has lyrics.
- **Lyrics:** the lyrics view (above). Without lyrics: the card, labelled "No lyrics".
- **Nostalgic:** an homage to the media player visualizers of the early 2000s: a symmetrical shape of the spectrum (with a smaller one turning the other way) is drawn every other frame in rainbow colours that cycle; each zooms out of the middle and fades, leaving a tunnel of trails. Beats send rays out of the middle. On black in Dark, on white in Light.
- **Flow:** the sharp cover on the left over a large, heavily blurred copy of itself in three layers that slowly turn and drift over a gradient of its colours, pale in Light and deep in Dark. The cover breathes gently with the music. Title, artist and album sit beside it, with the lyric line below when there is one (wrapped to fit); without lyrics the text is centred on the cover.
- **Aero:** in the spirit of the glassy wallpapers of the late 2000s: a deep sky with a bright glow, ribbons of light flowing across (wider with the bass), soft lights out of focus, and soap bubbles (sprites with a rim, a rainbow sheen and highlights) rising and wobbling; some pop on the beat into droplets and a twinkle. The song sits in a glass panel. Bright blue in Light, night blue and teal in Dark.
- **Spectrum:** in the style of the electronic music channels' visualizers: 32 smooth bars in the cover's colour, dust drifting at three depths and pushed by the bass, and wispy smoke rolling at the bottom; under the bars, a small cover with the title in large capitals and the artist below it, centred on the cover. The lyric line is at the top. Dark grey smoke on black in Dark, soft grey on white in Light.
- **Aurora:** curtains of light in the cover's colours (or green, blue and violet) waving across the sky and rising with the music, each with a thin bright line along its edge, glints on beats. A pale sky in Light, night with stars in Dark.
- **Y2K disc:** a shiny disc with a rainbow sheen spinning (faster with the music) half out of its clear case, which holds the cover, over a grid running to the horizon. Silver in Light, neon on deep blue with stars in Dark.
- **Channels** (called Tiles, then Wii, before): in the spirit of a console menu of the late 2000s: a grid of rounded tiles (the cover in the first, small moving pictures of the music in the others), a blue outline that moves to another tile on each beat, and a curved bar along the bottom with round buttons, the title and the artist. White and grey in Light, charcoal in Dark.
- **Vaporwave:** a striped sun setting behind wireframe mountains, palm trees, and a neon grid floor that runs toward you with the music and ripples with it; the title in chrome with colour fringes. Pastel lilac, pink and peach in Light; magenta and indigo night in Dark.
- **Handheld** (called 3DS before): after a handheld's home menu: a field of rounded squares drifting slowly (it loops without a jump), lighting up in slow waves and, column by column from the bottom, with the music like a quiet equalizer, squares in the cover's colours floating upward, and a clear disc case turning slowly in 3D (the cover inside its front, the back insert in the cover's colours when it has turned round), its light and size pulsing on beats; a band of sheen sweeps across the whole cover as the case turns, fading in and out at its edges. The title and artist centred in a rounded bar at the bottom. Pale in Light, deep in Dark.
- **Vinyl:** a record player seen from above on a wooden plinth. The record turns at 33 1/3 while the song plays and stops with it; the cover is its label; light slides over the grooves; the platter's strobe dots turn; the tone arm moves in from the outer groove toward the label as the song goes on. The song and the lyric line on the right, with 33/45 buttons and a light. Honey wood in Light, dark walnut under a warm lamp in Dark.
- **Lyric Video** (called Movie Maker Lyrics before): after the home-made lyric videos of the late 2000s: a still background in the cover's main colour, the lyric line being sung as big as it fits (up to four rows) in the middle of the screen in outlined letters that change colour every line and pop in with a fading echo, and giant faint copies of the words sliding across behind. When nothing is sung (no timed lyrics, before the first line or in a break between lines), the cover comes in as a slideshow (slow zoom and pan, a new place and a new cheesy transition every 8 seconds: fade, spin, slide, flash); without timed lyrics a "~ Title ~ / by Artist" card goes under it and the ghosts show the title. Sparkles on beats. Deep in Dark, pale in Light.
- **Retro Media Player:** after the desktop media players of the early 2000s: a blue window with a task pane down the left (Now Playing lit), the music as bars and a wave in a large black pane with the song's details over it, and a control bar with a seek bar, a big round play/pause button, stop, previous, next, volume, the time and the format. Glossy blue and silver in Light; a smoked black skin with blue in Dark. (The clock over it is in white in both.)
- **3DSamp:** after the skinnable desktop players of the late 1990s: the main window with the time in large green digits, a spectrum analyser with falling peak marks, the song scrolling by in a box (or the lyric line being sung, scrolling once to show its end), the format and length, volume and balance sliders, a seek bar, the transport buttons and Shuffle/Repeat lights that follow the settings; under it, the playlist window with the playing song and the next three. The classic charcoal skin in Dark; a silver skin with a green LCD in Light.
- **Galaxy:** a black hole as simulations picture it, seen from just above its disc of hot gas: the gas crosses in front of the black shadow as a thin bright band and, bent by gravity, rises over the top of it (and a little under it); a thin ring of light hugs the shadow; the side turning toward you is brighter and the gas whiter near the middle. Hot spots go round in the disc, the inner ones faster, slowly drifting in. Behind, the Milky Way as a band of soft light with dark dust lanes, stars of different colours (a few with rays) and an occasional flare on a beat; the glow round the hole breathes with the bass. Blue, purple and pink nebulae and a blue-purple glow: deep space in Dark; a pale lavender sky in Light (the hole stays dark).
- **8-bit:** a music player as an 8-bit console game would draw it: blocky windows with double borders, everything in a 5×7 pixel font (accented letters lose their accents, look-alike letters from other alphabets and curly quotes are shown as their plain versions, and a stray emoji is left out; text mostly in another script, such as Japanese, uses the normal font and still types out), the cover cut into big pixels in the console's palette, NOW PLAYING or PAUSED, the time and a progress bar of 20 blocks; under it 16 columns of blocks rise with the music with falling peak blocks; at the bottom a text box types out the lyric line letter by letter with a blinking arrow (or shows the album); long lines use smaller pixels so they always fit in the box. Night sky with stars in Dark; a blue sky with blocky clouds in Light.
- **Cute Cat:** the cover in a rounded frame on the left, the title and artist beside it (sized by the title's length, centred on the cover without lyrics, moved up with the lyric line under them when there are lyrics), over a pattern of paws, fish, balls of yarn, hearts and sparkles that drifts slowly and bobs with the music; the pattern fades behind the text so it stays readable; sparkles on beats; slow waves along the bottom with a calico cat peeking over them, paws on the edge. Cream and peach in Light, plum in Dark. The cat and the pattern pieces are pictures taken from the concept art (in `assets/`), not drawn from shapes. Its text uses the rounded Cherry Bomb One font, a little larger than the system font with its rows closer together; a title or lyric with a character the font lacks, such as Japanese, uses the system font.
- **Terminal:** the song as a text terminal would print it, in a monospaced font (Bitstream Vera Sans Mono), with no cover: a prompt running `nowplaying --follow` (`--paused` when paused), a box drawn with `+`, `-` and `|` holding the title, artist and album, a `[####----]` time bar with the time, a spectrum of four rows of `#`, `=`, `-` and `.`, and the lyric line typed out after a `>` (wrapping onto a second row, the line before it faded above), with a blinking block cursor. Its colour is the accent colour, never the cover's: glowing light text on near-black with faint scan lines in Dark, dark ink on off-white paper in Light.
- **Blocks:** a falling-block game that plays itself in a 10 × 20 well, with the seven classic pieces in their usual shapes and colours (I cyan, O yellow, T purple, S green, Z red, J blue, L orange), dealt from shuffled bags of seven. It aims for full rows (it weighs height, holes, bumpiness and lines cleared), and full rows flash and clear. It falls faster when the music is louder, a piece in place drops at once on a beat, the grid brightens with the bass and the rim with beats, and the well bumps as a piece lands; a ghost outline shows where the piece will land. If the well fills up it greys out, empties and starts again. NEXT, LINES and LEVEL are on the left; the cover, title, artist, lyric line and a progress bar on the right.
- **Rainy Window:** a window seen from a room, made from real photos and textures: the wall, the reveals going in to a painted frame round two panes, and an oak sill with the light from outside and a faint reflection of the view on it. Through the glass, out of focus, a rainy courtyard with trees in Light and a city at night, its lights turned into round bokeh, in Dark; rain falls outside, slanting with the wind and heavier when the music is louder. On the glass sit hundreds of tiny drops, mist along the bottom and water gathered on the bottom edge of each pane. Drops land (more when it's loud) and spread out; each one shows the view behind it upside down, as a real drop does, so at night they sparkle with the city's lights. Big ones run down (one on each beat, others now and then) in fits and starts, taking up the drops in their way, leaving beads and a wet trail that dries in a few seconds, until they join the water at the bottom or have lost too much to keep going; small ones dry up. Nothing pops in or out. The whole scene drifts very slowly, like a camera held by hand, the view outside moving further than the window (it is far away). The title and artist are low on the left pane and the lyric line across the middle (when it changes, the old line fades out and the new one fades in, rising a little; at a break it fades away); the cover is an instant photo leaning on the sill. With Animations off it stays still.
- **Okay Hey:** black and white, like a hand-made lyric video: grungy concrete flickering like film, faint lines of the lyrics (or the title and artist) drifting sideways behind, and the music's waveform scrolling through the middle as mirrored bars. One word at a time, in capitals, in a big brush-marker font (Permanent Marker), the one being sung (with lines timed as a whole, the line's time is shared between its words; a song without synced lyrics shows no big word at all, only the rest of the scene): it pops in with a smeared echo, or (every other word) a brush stroke sweeps in behind it and the word is written in the paper's colour on it. Each word is tilted a few degrees one way or the other, and sits in the middle of the space between the bars. Ink splatters land on beats, the picture shakes on them and, on strong bass, flashes inverted for a moment. Black letterbox bars above and below; the title and artist in the lower bar with a thin progress line. White ink on black in Dark, black ink on off-white paper in Light. With Animations off nothing shakes or flashes.
- **Simple:** the cover, the title and the artist, white on pure black, with nothing moving. It doesn't change with the theme and doesn't analyse the music.
- Flow, Aero, Spectrum, Aurora, Y2K disc, Channels, Vaporwave and all the styles after it show the lyric line being sung when the song has synced lyrics, its words lighting up in time (3DSamp in its scrolling box, Lyric Video in its own big letters, Okay Hey one word at a time, 8-bit in its text box; Simple never shows lyrics).
- **Themes from the SD card:** visualizers anyone can make, each a folder in `/3ds/aqua-wave/themes/` with a `theme.txt` and pictures ([the guide](THEMES.md)). They are found when the app starts and come after the built-in styles, just before Simple, with their own name and preview picture (plain bars when they have none). The choice is remembered by folder. A theme that is missing or has a mistake is replaced by Lyrics, and choosing it says what is wrong and on which line. One that asks for more arithmetic than a frame has room for is drawn as far as it goes, and a message says it is too much for the 3DS.
- The full-screen visualizers take the whole upper screen, with the clock and battery over a soft band (dark text on light pictures, light text on dark ones) and no button hints (the lower screen has the controls). With animations off, their particles stay still but the music still moves them.
- The music is analysed from what is being heard (512 samples, 48 bands from 80 Hz to 16 kHz, with loudness, bass and beats) only while a visualizer that uses it is shown. The bars and the reactions are smoothed (quick to rise, slow to fall) so nothing jitters.

## First-launch welcome

The first time the app starts (no settings file yet), a welcome covers both screens before the library. Seven pages, with dots showing where you are; the upper screen shows a title, a line of explanation and a picture for each page, the lower screen the choices.

1. **Welcome:** what the setup covers; everything can be changed later in Settings.
2. **Light or dark:** two cards with a small picture of each look; the choice applies at once.
3. **Accent colour:** the eight colours, named; the choice applies at once.
4. **Lyrics:** what lyrics do, and **Yes, download lyrics** (in the background) or **Not now**. Yes is chosen when the 3DS is on Wi-Fi; without Wi-Fi, or in a build without online access, Yes is unavailable and says why. With Yes, the download starts once the first library scan is done (or a message says to use Settings > Music > Lyrics once songs are added).
5. **The buttons:** what A, B, X, Y, L/R, ZL/ZR, SELECT and START do, and the touch basics.
6. **Songs from a computer:** the three steps to the web page (same Wi-Fi, SELECT > Computer, type the address and the code), and that copying into the Music folder works too.
7. **All set:** how many songs were found (or how to add some), and **Start**.

A or **Next** goes on, B or **Back** goes back; Left/Right also turn pages without choices. On choice pages the D-Pad moves between the options (rows of four for the colours) and a tap picks one. START or **Skip** ends the welcome at any point, keeping what was chosen. Pages slide in from the side you are heading; with animations off they change at once. When it ends, the welcome fades into the app and `welcome = done` is saved in the settings file, so it isn't shown again. Settings files from earlier versions (without that line) count as done. **Settings > Help & about > Welcome** shows it again at any time; it ends back in Settings. The last page says so.

## Frame timing

Holding L and R and pressing SELECT shows how long the last frame took, in place of "Aqua Wave" at the top left of the upper screen: CPU (preparing the drawing) and GPU (drawing), in milliseconds, plus "smooth" while Smooth edges is on. Both need to stay under about 16 ms for 60 frames a second. The same keys hide it. It is meant for checking performance.

A small table under it shows the slowest moments since the app started, in milliseconds (last, average, worst, and the slowest frame meanwhile): the first picture, the songs being listed, a song starting (from the press to its first sound), the visualizer picker filling in, and the slowest frame at any other time. The file also says how each slowest frame was spent (the app's own work and its longest part, waiting for the graphics chip, drawing, and the visualizer shown) and how many frames took 40 ms or more, and how long the sound thread takes to open songs and decode them. Time in the keyboard or the Home Menu isn't counted. If the display was shown, the numbers are written to `sdmc:/3ds/aqua-wave/timing.txt` when the app closes.

## Usability principles

- Keep navigation predictable and provide a clear way back from subfolders and secondary views.
- Preserve the current listening context when moving between the library, playlists, lyrics, and visualizers.
- Keep button and touch interactions consistent across screens.
- Respect the limited screen space: prioritize the current track, essential controls, and the selected list item over decoration.
