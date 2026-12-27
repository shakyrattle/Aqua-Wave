# Making a visualizer theme

A theme is a visualizer you make yourself: a folder on the SD card with a text file and, if you like, some pictures. No programming tools are needed, only a text editor. The [Fireflies](../themes/fireflies/theme.txt) example shows most of what is described here.

## Adding a theme

1. Copy the theme's folder into `/3ds/aqua-wave/themes/` on the SD card, so that there is, for example, `/3ds/aqua-wave/themes/fireflies/theme.txt`.
2. Start Aqua Wave (themes are looked for when it starts).
3. On Now Playing, open **Visualizer**: your themes come after the built-in ones, just before Simple.

Up to 24 themes are listed. If a theme can't be used, choosing it says why, with the line of the file to look at, and Lyrics is shown instead.

Only add pictures and characters you may use, above all if you share the theme with others.

## A first theme

Make a folder with this `theme.txt`:

```ini
[theme]
name = My first theme
format = 1

[gradient]
color = #101040
color2 = #6030A0

[circle]
x = 200
y = 120
radius = 40 + 60 * bass
color = #FFFFFF40

[song]
x = 40
y = 80
w = 320
h = 80
align = center
```

That is a purple sky, a circle that swells with the bass, and the song's title, artist and lyrics in the middle.

## How the file works

- Each `[section]` starts something, and the `name = value` lines under it describe it.
- After `[theme]` and the like come the **layers**, drawn in the order they are written: the first is at the back.
- The upper screen is **400 wide and 240 high**. `x` goes right, `y` goes **down**, and (0, 0) is the top left corner.
- Almost every number can be a **formula**, worked out again for each frame. That is how things move.
- A line that starts with `#` or `;` is a comment. A long line can go on to the next one with a `\` at its end.
- Names have letters, digits and `_`, and can be up to 23 characters long.

## [theme]

| Line | What it is |
| --- | --- |
| `name` | Shown in the app |
| `author`, `about` | For people who read the file |
| `format` | `1`, or `2` to use `depth` (Aqua Wave 1.2.0 and later; older versions say they are too old for the theme) |
| `preview` | A PNG in the folder to show under Visualizer. It is drawn 136 × 82 or smaller, so 272 × 164 is plenty; the name covers its bottom edge. |
| `background` | `dark` or `light` if the theme always is, so the clock stays readable. `auto` (the default) follows the app's look. |

## Layers

| Layer | What it draws | `x`, `y` is |
| --- | --- | --- |
| `[gradient]` | A rectangle going from `color` at the top to `color2` at the bottom | its top left |
| `[box]` | The same, with round corners if there is a `radius`. `style = pixel` makes an 8-bit window. | its top left |
| `[circle]` | A circle of `radius` | its centre |
| `[line]` | From `x`, `y` to `x2`, `y2`, `w` thick | one end |
| `[picture]` | One of your pictures, or a built-in one | its centre |
| `[cover]` | The song's cover, `w` wide and high. `style = pixel` makes it 8-bit. | its top left |
| `[text]` | A title, a lyric line, your own words... | its top left |
| `[lyric]` | The line being sung, lighting up word by word | its top left |
| `[song]` | Title, artist and lyric line together, in the middle of `h` | its top left |

For all of them:

| Line | What it does | If left out |
| --- | --- | --- |
| `w`, `h` | Size | As far as the right and bottom edges |
| `alpha` | From 0 (not visible) to 1 | 1 |
| `angle` | Turns it round its middle, in radians (`pi` is half a turn). Not for lines and circles. | 0 |
| `depth` | With the 3D slider up: how far behind the screen the layer lies (up to 6), or in front of it below 0 (down to -5). Needs `format = 2`. Leave plain backgrounds at 0, and make pictures that reach the edges a little wider than the screen, or a gap shows there. | 0 |
| `show` | Drawn only when this isn't 0: `show = dark`, `show = level > 0.5` | Always |
| `count` | Draws it this many times (up to 512). `i` is 0 for the first, 1 for the second... and `n` is how many. | 1 |
| `each` | Draws it for each particle of this kind (see below) | |
| `let name` | A number for this layer's own formulas: `let gx = i * 5` | |

A layer can have a name, `[song words]`, so others can ask how high it is with `height(words)`.

### Colours

`color` is written `#RRGGBB`, or `#RRGGBBAA` with how solid it is, or one of `white`, `black`, `clear`, `accent`, `accent-light` (the listener's accent colour), `cover1`, `cover2` and `cover3` (from the song's cover).

- A `/` separates the light look from the dark one: `color = #FFFFFF / #101020`. Please make both.
- Several colours, up to 8, can be listed with commas. `pick` says which to use, counting round: `color = #FF0000, #00FF00, #0000FF` with `pick = i`.

`[song]` also has `artist_color` and `lyric_color`.

### Pictures

List your PNG files first, each with a name:

```ini
[pictures]
sky = sky.png
hero = hero.png, sharp
```

`sharp` keeps the pixels of pixel art crisp. Then use them:

```ini
[picture]
picture = hero
part = 32 * floor(t * 8 % 4), 0, 32, 32
x = 200
y = 120
w = 64
```

- `part` is the piece of the picture to use (x, y, width, height), so one file can hold many drawings. Leave a couple of pixels between them, or edges can show.
- With only `w` or only `h` the picture keeps its shape. With neither, it has its own size.
- `flip = 1` mirrors it. `tint` (0 to 1) paints it over with `color`.
- Built-in pictures: `glow`, `flare`, `smoke`, `bubble`, `heart` and `spark`, in the layer's `color`, 32 wide unless you say otherwise.

A theme can have 6 pictures of up to 512 × 512. In memory each takes up a square of 8, 16, 32, 64, 128, 256 or 512 pixels a side, and together they can't be more than four of 512.

### Text

| Line | What it does |
| --- | --- |
| `text` | `title`, `artist`, `album`, `lyric`, `time`, `length`, `next-title`, `next-artist`, or your own words in quotes: `"Now playing"` |
| `which` | For `next-title` and `next-artist`: 0 is the next song, 1 the one after |
| `size` | Height of a line, in pixels (16 if left out) |
| `min` | Long text gets smaller down to this size to fit in `w`, and only then is cut short |
| `lines` | 1 or 2 |
| `align` | `left`, `center` or `right` |
| `font` | `system`, `cute`, `mono`, `marker`, `sans` or `pixel`. `marker` has only capitals. |
| `shadow` | `on` (the default) or `off` |
| `typed` | `on`: a lyric line appears letter by letter |

With `h`, text is centred in that height. `[lyric]` has `size`, `min` and `lyric_lines`, how many lines it may take (2 if left out). `[song]` has `size`, `min` and `lines` for the title, `artist_size`, `artist_min`, `lyric_size`, `lyric_min` and `lyric_lines` for the rest, and `gap` above the lyrics; `lyric = off` leaves the lyrics out.

## Formulas

`+ - * / %`, brackets, comparisons (`< <= > >= == !=`, giving 1 or 0), `&&`, `||` and `!`. Dividing by 0 gives 0.

### What they can use

| Word | What it is |
| --- | --- |
| `t` | Seconds, for things that move by themselves. It stands still when the listener turns animations off. |
| `level`, `bass` | How loud the music and its bass are, 0 to 1 |
| `beat` | 1 on a beat, fading to 0 |
| `onbeat` | 1 only at the moment of a beat (for particles) |
| `band(p)` | How strong one part of the sound is: `band(0)` the lowest, `band(1)` the highest |
| `wave(p)` | The sound's wave, -1 to 1, for `p` from 0 to 1 |
| `seconds`, `length`, `progress` | Where the song is, how long it is, and the first divided by the second |
| `playing`, `cover`, `lyrics`, `line` | 1 or 0: playing, has a cover, has timed lyrics, a line is being sung |
| `linetime` | Seconds since that line started |
| `newsong` | 1 at the moment a song starts |
| `upcoming` | How many songs come after this one |
| `dark`, `anim` | 1 with the dark look, 1 with animations on |
| `pi` | 3.14159... |

### Functions

`sin` `cos` `abs` `floor` `ceil` `round` `frac` `sqrt` `exp` `min(a, b)` `max(a, b)` `pow(a, b)` `atan2(y, x)`, and:

| Function | What it gives |
| --- | --- |
| `clamp(x, low, high)` | `x`, kept between the two |
| `mix(a, b, p)` | From `a` (p = 0) to `b` (p = 1) |
| `smooth(a, b, x)` | 0 below `a`, 1 above `b`, and a gentle curve between |
| `if(what, a, b)` | `a` if `what` isn't 0, otherwise `b` |
| `hash(a)`, `hash(a, b)`, `hash(a, b, c)` | A number from 0 to 1 that looks random but is always the same for the same numbers: good for scattering things with `i` |
| `rand()` | A new random number each time, 0 to 1 |
| `height(layer)` | How high a `[song]` or `[text]` with that name was |
| `alive(particles)` | How many there are now |
| `busy(particles, k)` | 1 if number `k` of them is there |

### Your own

```ini
[tables]
places = 40, 120, 260

[functions]
hill(x, base) = base + 14 * sin(x * 0.012)

[values]
turn += 0.01 + level * 0.05
where = places(floor(t) % 3)
```

A table is a list: `places(0)` is its first number, and it goes round. A function can use the ones written before it. A value with `=` is worked out 60 times a second; with `+=` it grows by that much each time.

## Particles

Particles are born, live for a while and go: sparks, bubbles, notes, characters jumping up.

```ini
[particles sparks]
max = 40
spawn = onbeat * 6
life = 60 + 30 * r1
keep px = rand() * 400
keep speed = 1 + rand() * 2

[picture]
each = sparks
picture = spark
x = px
y = 240 - age * speed
w = 12
alpha = 1 - u
```

| Line | What it does |
| --- | --- |
| `max` | At most this many at once, up to 128 (32 if left out). All kinds together: 320. |
| `spawn` | How many are born, asked 60 times a second |
| `life` | How long one lives, in 60ths of a second |
| `keep name` | A number worked out once, when it is born (up to 12) |
| `let name` | A number worked out all the time |
| `pop` | It goes early when this isn't 0 |
| `clear` | All of them go when this isn't 0: `clear = newsong` |
| `from` | Born where particles of another kind (written before) pop. Its numbers are then `from.name`. |

Their formulas, and those of layers with `each`, can use `age` (60ths of a second), `life`, `u` (from 0 at birth to 1 at the end), `k` (its place, from 0) and `r1` to `r4` (its own random numbers). Write `each` and `from` first, before the formulas that need them.

## Good to know

- A theme can have 64 layers and 8 kinds of particles. A frame can use up to 120,000 steps of arithmetic; if a theme needs more, the rest isn't drawn and the app says so. Fewer copies (`count`) help most.
- Large see-through layers on top of each other are what slows the console down. A few are fine.
- Try your theme in both looks, with long titles, with and without lyrics and a cover, and with animations off.
- A theme can only draw. It can't read other files, use the network or change anything.
