# Assets

Pictures built into the app with `bin2s` (see the Makefile) and decoded with stb_image the first time they are drawn. Each is a square PNG of the size its sprite has in `k_sprite_size` (`source/ui.c`); a picture of the wrong size is not used.

| File | Sprite | Size | Notes |
| --- | --- | --- | --- |
| `cat_head.png` | `UI_SPRITE_CAT` | 256 | Cute Cat's calico cat peeking up with its paws, in its own colours, in the lower middle half of the square. |
| `cat_paw.png` | `UI_SPRITE_PAW` | 128 | Paw print, white (tinted when drawn). |
| `cat_fish.png` | `UI_SPRITE_FISH` | 128 | Fish facing left with an eye, white. |
| `cat_yarn.png` | `UI_SPRITE_YARN` | 128 | Ball of yarn with its thread, white. |
| `cat_spark.png` | `UI_SPRITE_SPARK` | 128 | Four-pointed sparkle, white. |
| `cat_heart.png` | `UI_SPRITE_HEART` | 128 | Heart, white. |
| `rain.png` | `UI_SPRITE_RAIN` | 512 | Rainy Window's window seen from the room (the wall, the reveals, a painted frame and an oak sill, the glass left clear), 400 × 240: day at (0, 0), night at (0, 256); an instant photo's frame at (404, 0). |
| `rain_glass.png` | `UI_SPRITE_RAIN_GLASS` | 512 | What stays on Rainy Window's glass (tiny drops, mist along the bottom, the water gathered on each pane's bottom edge), 400 × 240, day and night as above; rain streaks seen outside and wet trails in the column from x 400. |
| `rain_drops.png` | `UI_SPRITE_RAIN_DROPS` | 512 | Rainy Window's drops in 32 × 32 cells, each showing the view behind its place on the glass upside down, as a drop does: 16 places across by 4 down, round, then running; day in the top half, night in the bottom half. |
| `rain_sky.png` | `UI_SPRITE_RAIN_SKY` | 512 | The view through Rainy Window, out of focus (a lens blur, so lights turn into round bokeh): a rainy courtyard with trees in the top half (Light), a city at night in the bottom half (Dark). |
| `okay.png` | `UI_SPRITE_OKAY` | 512 | Okay Hey's pieces, white (tinted when drawn): concrete grunge 400 × 240 at (0, 0); ink splatters 56 × 56 at (400, 0), (456, 0), (400, 56), (456, 56); scratches 112 × 128 at (400, 112); brush strokes 256 × 64 at (0, 256), (256, 256), (0, 320), (256, 320); a dab 128 × 128 at (0, 384); film grain 128 × 128 at (128, 384). |

The `cat_` pictures are cut from the Shaky Rattle Team's Cute Cat concept art (the dark version, where the shapes stand out from the background). The white pieces keep only their shape as transparency, so the visualizer can tint them for the light and dark themes.

`fonts/` holds Cherry Bomb One (`CherryBombOne-Regular.ttf`, by the Cherry Bomb Project Authors, under the SIL Open Font License 1.1 in `OFL-CherryBombOne.txt`), the font of Cute Cat, and of themes that ask for it. The Makefile turns it into a 3DS font with devkitPro's `mkbcfnt` (at 24 points), keeping only the characters listed in `cute-chars.txt` (Latin letters with accents, and common punctuation) so it stays small.

`fonts/` also holds Bitstream Vera Sans Mono (`VeraMono.ttf`, by Bitstream, Inc., under the Bitstream Vera license in `LICENSE-BitstreamVera.txt`), Terminal's monospaced font, built with `mkbcfnt` at 16 points.

`fonts/` also holds Permanent Marker (`PermanentMarker-Regular.ttf`, by Font Diner, under the Apache License 2.0 in `LICENSE-Apache-2.0.txt`), Okay Hey's brush font, built at 64 points (so its big words stay sharp) with only the characters in `marker-chars.txt`: all of its own but the lower-case letters, as Okay Hey only writes in capitals; and Droid Sans Bold (`DroidSans-Bold.ttf`, by Google, Apache License 2.0), for [themes](../docs/THEMES.md) that ask for it (`sans`), built at 24 points with the characters in `cute-chars.txt`.

Several pictures are spritesheets: several pieces in one picture, drawn part by part with `ui_sprite_part`. They are made by scripts in `tools/` (Python with Pillow; numpy):

- `tools/make_rain_sheet.py assets/source/rain assets` makes Rainy Window's four pictures (`rain.png`, `rain_sky.png`, `rain_glass.png`, `rain_drops.png`) with numpy and Pillow, from photos and textures in `source/rain/`, all CC0 from [Poly Haven](https://polyhaven.com) and cut down small: `night_city.jpg` and `day_courtyard.jpg` are views cut from the *Shanghai Bund* and *Urban Courtyard 02* panoramas (HDRIs), `oak.jpg` is *Oak Wood Planks* (the sill) and `white_paint.jpg` is *White Planks Clean* (the paint on the frame). It grades the views (night darker, a rainy day hazier), blurs them like an out-of-focus lens, lights the frame and sill from the window, and makes every drop refract the view where it sits.
- `tools/make_okay_sheet.py assets/source/okay assets/okay.png` makes Okay Hey's sheet from two CC0 concrete textures from Poly Haven in `source/okay/` (*Painted Concrete 02*, *Concrete Wall 006*), with the brush strokes, splatters, scratches and grain drawn in the script.
