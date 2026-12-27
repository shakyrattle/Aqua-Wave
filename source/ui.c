#include "ui.h"
#include "lang.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "theme.h"
#include "third_party/stb_image.h"
#ifdef __3DS__
#include "worker.h"
#endif

#define TEXT_BUF_GLYPHS  6144  /* the upper screen may be drawn twice (3D) */
#define TEXT_MAX_BYTES   512
#define FONT_CELL_HEIGHT 30.0f  /* system font glyph cell at scale 1.0 */
#define CORNER_SEGMENTS  6
#define UI_PI            3.14159265f

static C2D_TextBuf s_text_buf;
static UiFont s_font = UI_FONT_SYSTEM;

/*
 * Text laid out once and reused: parsing a string into glyphs (and measuring
 * it) costs CPU time for every character, and most text on screen stays the
 * same from one frame to the next. Entries live until the cache fills, then
 * it starts over.
 */
#define TEXT_CACHE_SLOTS   1024           /* a power of two */
#define TEXT_CACHE_GLYPHS  12288
#define TEXT_CACHE_PROBES  12

typedef struct {
    uint64_t hash;      /* 0: empty */
    uint32_t len;
    bool     parsed;
    bool     measured;
    float    width;     /* at scale 1 */
    float    fit_scale, fit_max; /* the last cut made to fit (ui_text's max_w): at this scale and width, */
    uint32_t fit_bytes;          /* these leading bytes fit (0: none made yet) */
    C2D_Text text;
} TextSlot;

static TextSlot    s_cache[TEXT_CACHE_SLOTS];
static int         s_cache_count;
static C2D_TextBuf s_cache_buf;

static void text_cache_flush(void)
{
    memset(s_cache, 0, sizeof s_cache);
    s_cache_count = 0;
    if (s_cache_buf)
        C2D_TextBufClear(s_cache_buf);
}

static TextSlot *text_cache_slot(const char *s)
{
    uint64_t h = 1469598103934665603ull ^ ((uint64_t)s_font * 0x9E3779B97F4A7C15ull); /* the same text in each font */
    uint32_t len = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++, len++)
        h = (h ^ *p) * 1099511628211ull;
    if (h == 0)
        h = 1;
    if (s_cache_count > TEXT_CACHE_SLOTS * 3 / 4)
        text_cache_flush();
    for (int attempt = 0; attempt < 2; attempt++) {
        for (int i = 0; i < TEXT_CACHE_PROBES; i++) {
            TextSlot *slot = &s_cache[(h + (uint64_t)i) & (TEXT_CACHE_SLOTS - 1)];
            if (slot->hash == h && slot->len == len)
                return slot;
            if (slot->hash == 0) {
                slot->hash = h;
                slot->len = len;
                s_cache_count++;
                return slot;
            }
        }
        text_cache_flush(); /* a crowded neighbourhood: start over */
    }
    return NULL;
}
static float s_line_feed = FONT_CELL_HEIGHT;
/* The fonts built into the app (the system font is index 0, unused here). */
typedef struct {
    C2D_Font font;  /* NULL if it couldn't be loaded */
    float shift;    /* moves its baseline onto the system font's */
    float size;     /* undoes citro2d's resizing of it (see load_font) */
    float spacing;  /* its rows' distance apart, against the system font's */
} ExtraFont;
static ExtraFont s_fonts[UI_FONT_COUNT];
static float s_cos[CORNER_SEGMENTS + 1];
static float s_sin[CORNER_SEGMENTS + 1];

/* ---- Transform: an offset and a fade applied to everything drawn ---------------------- */

typedef struct {
    float dx, dy, alpha;
} Transform;

static Transform s_transform = { 0.0f, 0.0f, 1.0f };
static Transform s_stack[16];
static int s_depth;

void ui_push(float dx, float dy, float alpha)
{
    if (s_depth < (int)(sizeof s_stack / sizeof s_stack[0]))
        s_stack[s_depth++] = s_transform;
    s_transform.dx += dx;
    s_transform.dy += dy;
    s_transform.alpha *= alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
}

static float s_eye;

void ui_set_eye(float eye)
{
    s_eye = eye;
}

float ui_eye(void)
{
    return s_eye;
}

void ui_depth(float depth)
{
    ui_push(s_eye * depth, 0.0f, 1.0f);
}

#ifdef __3DS__
static C3D_Mtx s_view_saved, s_turn_saved;
#else
void ui_host_view(float x, float y, float scale);
void ui_host_view_end(void);
void ui_host_turn(float cx, float cy, float angle);
void ui_host_turn_end(void);
#endif

void ui_view_begin(float x, float y, float scale)
{
    /* Primitives add the push offset before the view applies: undo its scaling. */
    float tx = x + s_transform.dx - s_transform.dx * scale, ty = y + s_transform.dy - s_transform.dy * scale;
#ifdef __3DS__
    C2D_ViewSave(&s_view_saved);
    C2D_ViewTranslate(tx, ty);
    C2D_ViewScale(scale, scale);
#else
    ui_host_view(tx, ty, scale);
#endif
}

void ui_view_end(void)
{
#ifdef __3DS__
    C2D_ViewRestore(&s_view_saved);
#else
    ui_host_view_end();
#endif
}

void ui_turn_begin(float cx, float cy, float angle)
{
    cx += s_transform.dx;
    cy += s_transform.dy;
#ifdef __3DS__
    C2D_ViewSave(&s_turn_saved);
    C2D_ViewTranslate(cx, cy);
    C2D_ViewRotate(angle);
    C2D_ViewTranslate(-cx, -cy);
#else
    ui_host_turn(cx, cy, angle);
#endif
}

void ui_turn_end(void)
{
#ifdef __3DS__
    C2D_ViewRestore(&s_turn_saved);
#else
    ui_host_turn_end();
#endif
}

void ui_pop(void)
{
    if (s_depth > 0)
        s_transform = s_stack[--s_depth];
}

static uint32_t faded(uint32_t color)
{
    if (s_transform.alpha >= 0.999f)
        return color;
    uint32_t alpha = (uint32_t)((float)(color >> 24) * s_transform.alpha + 0.5f);
    return (color & 0x00FFFFFFu) | (alpha << 24);
}

/* All drawing goes through these so the current transform applies. */
static void prim_rect(float x, float y, float w, float h, uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3)
{
    C2D_DrawRectangle(x + s_transform.dx, y + s_transform.dy, UI_DEPTH, w, h, faded(c0), faded(c1), faded(c2), faded(c3));
}

static void prim_triangle(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2, uint32_t c2)
{
    float dx = s_transform.dx, dy = s_transform.dy;
    C2D_DrawTriangle(x0 + dx, y0 + dy, faded(c0), x1 + dx, y1 + dy, faded(c1), x2 + dx, y2 + dy, faded(c2), UI_DEPTH);
}

static void prim_ellipse(float x, float y, float w, float h, uint32_t color)
{
    C2D_DrawEllipseSolid(x + s_transform.dx, y + s_transform.dy, UI_DEPTH, w, h, faded(color));
}

static void prim_line(float x0, float y0, float x1, float y1, float thickness, uint32_t color)
{
    uint32_t c = faded(color);
    C2D_DrawLine(x0 + s_transform.dx, y0 + s_transform.dy, c, x1 + s_transform.dx, y1 + s_transform.dy, c, thickness, UI_DEPTH);
}

/* ---- Textures: the cover, its blur, and sprites made at start ------------------------------- */

#define COVER_TEX 128 /* matches COVER_SIZE in cover.h */
#define BLUR_TEX  32  /* matches COVER_BLUR_SIZE in cover.h */

/*
 * Sprites, white or in their own colours. Soft light and smoke are drawn once at
 * start from code; the visualizers' pictures are in assets/ (square PNGs of the
 * sizes below), built into the app and decoded the first time they are drawn
 * (see sprite_ready), so start-up doesn't wait for pictures that may never show.
 */
static const int k_sprite_size[UI_SPRITE_COUNT] = {
    [UI_SPRITE_SMOKE] = 64, [UI_SPRITE_GLOW] = 64, [UI_SPRITE_BUBBLE] = 128, [UI_SPRITE_FLARE] = 64,
    [UI_SPRITE_HOLE] = 256, [UI_SPRITE_PAW] = 128, [UI_SPRITE_FISH] = 128, [UI_SPRITE_YARN] = 128,
    [UI_SPRITE_HEART] = 128, [UI_SPRITE_SPARK] = 128, [UI_SPRITE_CAT] = 256,
    [UI_SPRITE_RAIN] = 512, [UI_SPRITE_RAIN_SKY] = 512,
    [UI_SPRITE_RAIN_GLASS] = 512, [UI_SPRITE_RAIN_DROPS] = 512, [UI_SPRITE_OKAY] = 512,
};

#ifdef __3DS__
#include "cat_head_png.h"
#include "cat_paw_png.h"
#include "cat_fish_png.h"
#include "cat_yarn_png.h"
#include "cat_spark_png.h"
#include "cat_heart_png.h"
#include "rain_png.h"
#include "rain_sky_png.h"
#include "rain_glass_png.h"
#include "rain_drops_png.h"
#include "okay_png.h"
#else
/* Provided by the preview harness: the bytes of a file in assets/ (NULL if there is none). */
const uint8_t *ui_host_asset(const char *name, size_t *size);
#endif

/* The picture in assets/ for a sprite: its file name and, on the 3DS, its bytes built into the app. */
static const uint8_t *sprite_asset(UiSprite sprite, size_t *size)
{
#ifdef __3DS__
#define ASSET(name) (*size = name##_size, name)
    switch (sprite) {
    case UI_SPRITE_CAT:   return ASSET(cat_head_png);
    case UI_SPRITE_PAW:   return ASSET(cat_paw_png);
    case UI_SPRITE_FISH:  return ASSET(cat_fish_png);
    case UI_SPRITE_YARN:  return ASSET(cat_yarn_png);
    case UI_SPRITE_SPARK: return ASSET(cat_spark_png);
    case UI_SPRITE_HEART: return ASSET(cat_heart_png);
    case UI_SPRITE_RAIN:  return ASSET(rain_png);
    case UI_SPRITE_RAIN_SKY: return ASSET(rain_sky_png);
    case UI_SPRITE_RAIN_GLASS: return ASSET(rain_glass_png);
    case UI_SPRITE_RAIN_DROPS: return ASSET(rain_drops_png);
    case UI_SPRITE_OKAY:  return ASSET(okay_png);
    default:              return NULL;
    }
#undef ASSET
#else
    switch (sprite) {
    case UI_SPRITE_CAT:   return ui_host_asset("cat_head.png", size);
    case UI_SPRITE_PAW:   return ui_host_asset("cat_paw.png", size);
    case UI_SPRITE_FISH:  return ui_host_asset("cat_fish.png", size);
    case UI_SPRITE_YARN:  return ui_host_asset("cat_yarn.png", size);
    case UI_SPRITE_SPARK: return ui_host_asset("cat_spark.png", size);
    case UI_SPRITE_HEART: return ui_host_asset("cat_heart.png", size);
    case UI_SPRITE_RAIN:  return ui_host_asset("rain.png", size);
    case UI_SPRITE_RAIN_SKY: return ui_host_asset("rain_sky.png", size);
    case UI_SPRITE_RAIN_GLASS: return ui_host_asset("rain_glass.png", size);
    case UI_SPRITE_RAIN_DROPS: return ui_host_asset("rain_drops.png", size);
    case UI_SPRITE_OKAY:  return ui_host_asset("okay.png", size);
    default:              return NULL;
    }
#endif
}

typedef struct {
    int size;
#ifdef __3DS__
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
    bool ok;
#else
    uint8_t *pixels;   /* layout previews on a computer hand the picture to the SVG writer */
#endif
} UiTexture;

static UiTexture s_cover, s_blur, s_pixel, s_sprites[UI_SPRITE_COUNT];

/* The sprites that are files on the SD card: a theme's pictures and the themes' previews. */
#define FILE_SPRITES (UI_SPRITE_COUNT - UI_SPRITE_THEME)
typedef struct {
    char path[256];
    int  size;
    bool sharp;
} PictureFile;
static PictureFile s_files[FILE_SPRITES], s_files_next[FILE_SPRITES];
static bool s_file_changed[FILE_SPRITES];

static int sprite_size(int i)
{
    return i >= UI_SPRITE_THEME ? s_files[i - UI_SPRITE_THEME].size : k_sprite_size[i];
}
#define HOME_TEX 64 /* Home's small covers: half the size of the playing song's */
static UiTexture s_home[UI_HOME_COVERS];
static const UiTexture *sprite_ready(UiSprite i);

#define PIXEL_TEX 32 /* the 8-bit cover: 32 x 32 blocks */

#ifndef __3DS__
/* Provided by the preview harness: draws an RGBA picture, stretched to w x h around (cx, cy). */
void ui_host_image(const uint8_t *rgba, int size, float cx, float cy, float w, float h, float angle, uint32_t tint,
                   float blend);
/* ...and draws the next pictures with hard-edged pixels (the 8-bit cover) when `on`. */
void ui_host_pixelated(bool on);
/* ...and scales what follows (picker previews) until the scale is ended. */
void ui_host_view(float x, float y, float scale);
void ui_host_view_end(void);
#endif

/* The GPU wants 8x8 tiles with their pixels in Z order, each texel as R, G, B, A from the top byte down. */
static bool texture_upload(UiTexture *t, const uint8_t *rgba)
{
#ifdef __3DS__
    if (!t->ok)
        return false;
    static const uint8_t k_z[8] = { 0, 1, 4, 5, 16, 17, 20, 21 }; /* a column's place in Z order; a row's is twice it */
    int size = t->size;
    uint32_t *tile = (uint32_t *)t->tex.data;
    for (int ty = 0; ty < size; ty += 8) {
        for (int tx = 0; tx < size; tx += 8, tile += 64) {
            for (int y = 0; y < 8; y++) {
                const uint8_t *p = rgba + ((size_t)(ty + y) * (size_t)size + (size_t)tx) * 4;
                uint32_t *row = tile + k_z[y] * 2;
                for (int x = 0; x < 8; x++, p += 4)
                    row[k_z[x]] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
            }
        }
    }
    C3D_TexFlush(&t->tex);
    return true;
#else
    if (!t->pixels)
        return false;
    memcpy(t->pixels, rgba, (size_t)t->size * (size_t)t->size * 4);
    return true;
#endif
}

static bool texture_init(UiTexture *t, int size)
{
    t->size = size;
#ifdef __3DS__
    t->ok = C3D_TexInit(&t->tex, (u16)size, (u16)size, GPU_RGBA8);
    if (t->ok) {
        C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        t->sub = (Tex3DS_SubTexture){ (u16)size, (u16)size, 0.0f, 1.0f, 1.0f, 0.0f };
    }
    return t->ok;
#else
    t->pixels = calloc((size_t)size * (size_t)size, 4);
    return t->pixels != NULL;
#endif
}

static void texture_free(UiTexture *t)
{
#ifdef __3DS__
    if (t->ok)
        C3D_TexDelete(&t->tex);
    t->ok = false;
#else
    free(t->pixels);
    t->pixels = NULL;
#endif
}

/*
 * Draws a texture stretched to w x h around (cx, cy), turned by `angle`.
 * blend 0 keeps its colours; 1 paints it in `color`. The alpha of `color` (and of
 * the current ui_push) fades it.
 */
static void texture_draw(const UiTexture *t, float cx, float cy, float w, float h, float angle, uint32_t color,
                         float blend)
{
    color = faded(color);
#ifdef __3DS__
    if (!t->ok)
        return;
    C2D_Image image = { (C3D_Tex *)&t->tex, &t->sub };
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, color, blend);
    C2D_DrawImageAtRotated(image, cx + s_transform.dx, cy + s_transform.dy, UI_DEPTH, angle, &tint,
                           w / (float)t->size, h / (float)t->size);
#else
    if (t->pixels)
        ui_host_image(t->pixels, t->size, cx + s_transform.dx, cy + s_transform.dy, w, h, angle, color, blend);
#endif
}

/* The colours an 8-bit home console could show (its usual palette, without the repeated blacks). */
static const uint32_t k_console_palette[] = {
    0x7C7C7C, 0x0000FC, 0x0000BC, 0x4428BC, 0x940084, 0xA80020, 0xA81000, 0x881400, 0x503000, 0x007800, 0x006800,
    0x005800, 0x004058, 0x000000, 0xBCBCBC, 0x0078F8, 0x0058F8, 0x6844FC, 0xD800CC, 0xE40058, 0xF83800, 0xE45C10,
    0xAC7C00, 0x00B800, 0x00A800, 0x00A844, 0x008888, 0xF8F8F8, 0x3CBCFC, 0x6888FC, 0x9878F8, 0xF878F8, 0xF85898,
    0xF87858, 0xFCA044, 0xF8B800, 0xB8F818, 0x58D854, 0x58F898, 0x00E8D8, 0x787878, 0xA4E4FC, 0xB8B8F8, 0xD8B8F8,
    0xF8B8F8, 0xF8A4C0, 0xF0D0B0, 0xFCE0A8, 0xF8D878, 0xD8F878, 0xB8F8B8, 0xB8F8D8, 0x00FCFC, 0xF8D8F8,
};

/* The cover in 4 x 4 blocks, each turned to the nearest of the console's colours. */
static void make_pixel_cover(const uint8_t *rgba, uint8_t *out)
{
    const int block = COVER_TEX / PIXEL_TEX;
    for (int by = 0; by < PIXEL_TEX; by++) {
        for (int bx = 0; bx < PIXEL_TEX; bx++) {
            int sum[4] = { 0, 0, 0, 0 };
            for (int y = 0; y < block; y++)
                for (int x = 0; x < block; x++) {
                    const uint8_t *p = rgba + ((size_t)(by * block + y) * COVER_TEX + (size_t)(bx * block + x)) * 4;
                    for (int k = 0; k < 4; k++)
                        sum[k] += p[k];
                }
            int n = block * block, r = sum[0] / n, g = sum[1] / n, b = sum[2] / n;
            uint32_t best = 0;
            int best_d = 1 << 30;
            for (size_t i = 0; i < sizeof k_console_palette / sizeof k_console_palette[0]; i++) {
                uint32_t c = k_console_palette[i];
                int dr = r - (int)(c >> 16), dg = g - (int)((c >> 8) & 0xFF), db = b - (int)(c & 0xFF);
                int d = dr * dr * 3 + dg * dg * 4 + db * db * 2; /* weighted roughly as eyes see it */
                if (d < best_d) {
                    best_d = d;
                    best = c;
                }
            }
            uint8_t *o = out + ((size_t)by * PIXEL_TEX + (size_t)bx) * 4;
            o[0] = (uint8_t)(best >> 16);
            o[1] = (uint8_t)(best >> 8);
            o[2] = (uint8_t)best;
            o[3] = (uint8_t)(sum[3] / n);
        }
    }
}

bool ui_cover_upload(const uint8_t *rgba)
{
    static uint8_t pixels[PIXEL_TEX * PIXEL_TEX * 4];
    make_pixel_cover(rgba, pixels);
    texture_upload(&s_pixel, pixels);
    return texture_upload(&s_cover, rgba);
}

void ui_cover_draw_pixel(float x, float y, float size)
{
#ifndef __3DS__
    ui_host_pixelated(true);
#endif
    texture_draw(&s_pixel, x + size * 0.5f, y + size * 0.5f, size, size, 0.0f, UI_RGBA(0xFF, 0xFF, 0xFF, 0xFF), 0.0f);
#ifndef __3DS__
    ui_host_pixelated(false);
#endif
}

bool ui_home_cover_upload(int slot, const uint8_t *rgba)
{
    if (slot < 0 || slot >= UI_HOME_COVERS)
        return false;
#ifdef __3DS__
    bool ready = s_home[slot].ok;
#else
    bool ready = s_home[slot].pixels != NULL;
#endif
    if (!ready && !texture_init(&s_home[slot], HOME_TEX))
        return false;
    /* Halved: each pixel the average of four. */
    static uint8_t half[HOME_TEX * HOME_TEX * 4];
    for (int y = 0; y < HOME_TEX; y++)
        for (int x = 0; x < HOME_TEX; x++)
            for (int c = 0; c < 4; c++) {
                const uint8_t *p = rgba + ((size_t)(y * 2) * COVER_TEX + (size_t)(x * 2)) * 4 + c;
                half[((size_t)y * HOME_TEX + (size_t)x) * 4 + c] =
                    (uint8_t)((p[0] + p[4] + p[COVER_TEX * 4] + p[COVER_TEX * 4 + 4] + 2) / 4);
            }
    return texture_upload(&s_home[slot], half);
}

void ui_home_cover_draw(int slot, float x, float y, float size)
{
    if (slot >= 0 && slot < UI_HOME_COVERS)
        texture_draw(&s_home[slot], x + size * 0.5f, y + size * 0.5f, size, size, 0.0f,
                     UI_RGBA(0xFF, 0xFF, 0xFF, 0xFF), 0.0f);
}

bool ui_blur_upload(const uint8_t *rgba)
{
    return texture_upload(&s_blur, rgba);
}

void ui_blur_draw(float cx, float cy, float size, float angle, float alpha)
{
    texture_draw(&s_blur, cx, cy, size, size, angle, UI_RGBA(0xFF, 0xFF, 0xFF, (uint8_t)(alpha * 255.0f)), 0.0f);
}

void ui_cover_draw(float x, float y, float size)
{
    texture_draw(&s_cover, x + size * 0.5f, y + size * 0.5f, size, size, 0.0f, UI_RGBA(0xFF, 0xFF, 0xFF, 0xFF), 0.0f);
}

void ui_cover_draw_rotated(float cx, float cy, float size, float angle, uint32_t tint, float blend)
{
    texture_draw(&s_cover, cx, cy, size, size, angle, tint, blend);
}

void ui_cover_draw_slice(float u0, float u1, float x, float y, float w, float h, uint32_t tint)
{
    if (w <= 0.0f || h <= 0.0f || u1 <= u0)
        return;
    tint = faded(tint);
#ifdef __3DS__
    if (!s_cover.ok)
        return;
    Tex3DS_SubTexture sub = { (u16)COVER_TEX, (u16)COVER_TEX, u0, 1.0f, u1, 0.0f };
    C2D_Image image = { &s_cover.tex, &sub };
    C2D_ImageTint t;
    C2D_PlainImageTint(&t, tint, 0.0f);
    C2D_DrawImageAt(image, x + s_transform.dx, y + s_transform.dy, UI_DEPTH, &t, w / (float)COVER_TEX,
                    h / (float)COVER_TEX);
#else
    /* The preview harness draws whole pictures: hand it the slice, stretched to a square. */
    if (!s_cover.pixels)
        return;
    static uint8_t slice[COVER_TEX * COVER_TEX * 4];
    for (int py = 0; py < COVER_TEX; py++) {
        for (int px = 0; px < COVER_TEX; px++) {
            int sx = (int)((u0 + (u1 - u0) * ((float)px + 0.5f) / (float)COVER_TEX) * (float)COVER_TEX);
            if (sx >= COVER_TEX)
                sx = COVER_TEX - 1;
            memcpy(slice + ((size_t)py * COVER_TEX + (size_t)px) * 4,
                   s_cover.pixels + ((size_t)py * COVER_TEX + (size_t)sx) * 4, 4);
        }
    }
    ui_host_image(slice, COVER_TEX, x + w * 0.5f + s_transform.dx, y + h * 0.5f + s_transform.dy, w, h, 0.0f, tint,
                  0.0f);
#endif
}

void ui_sprite(UiSprite sprite, float cx, float cy, float w, float h, float angle, uint32_t color, float blend)
{
    const UiTexture *t = (unsigned)sprite < UI_SPRITE_COUNT ? sprite_ready(sprite) : NULL;
    if (t)
        texture_draw(t, cx, cy, w, h, angle, color, blend);
}

void ui_sprite_part(UiSprite sheet, int sx, int sy, int sw, int sh, float cx, float cy, float w, float h, float angle,
                    bool flip_x, uint32_t color, float blend)
{
    if ((unsigned)sheet >= UI_SPRITE_COUNT || sw <= 0 || sh <= 0)
        return;
    const UiTexture *t = sprite_ready(sheet);
    if (!t || sx < 0 || sy < 0 || sx + sw > t->size || sy + sh > t->size)
        return;
    color = faded(color);
#ifdef __3DS__
    if (!t->ok)
        return;
    float size = (float)t->size;
    float left = (float)sx / size, right = (float)(sx + sw) / size;
    Tex3DS_SubTexture sub = { (u16)sw, (u16)sh, flip_x ? right : left, 1.0f - (float)sy / size,
                              flip_x ? left : right, 1.0f - (float)(sy + sh) / size };
    C2D_Image image = { (C3D_Tex *)&t->tex, &sub };
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, color, blend);
    C2D_DrawImageAtRotated(image, cx + s_transform.dx, cy + s_transform.dy, UI_DEPTH, angle, &tint, w / (float)sw,
                           h / (float)sh);
#else
    if (!t->pixels)
        return;
    /* The previews take square pictures: the part is copied into one (stretched back to w x h when drawn). */
    int n = sw > sh ? sw : sh;
    uint8_t *part = malloc((size_t)n * (size_t)n * 4);
    if (!part)
        return;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int px = sx + (flip_x ? (n - 1 - x) : x) * sw / n, py = sy + y * sh / n;
            memcpy(part + ((size_t)y * (size_t)n + (size_t)x) * 4, t->pixels + ((size_t)py * (size_t)t->size + (size_t)px) * 4, 4);
        }
    ui_host_pixelated(sheet >= UI_SPRITE_THEME && s_files[sheet - UI_SPRITE_THEME].sharp);
    ui_host_image(part, n, cx + s_transform.dx, cy + s_transform.dy, w, h, angle, color, blend);
    ui_host_pixelated(false);
    free(part);
#endif
}

void ui_smoke_draw(float cx, float cy, float w, float h, float angle, uint32_t color)
{
    ui_sprite(UI_SPRITE_SMOKE, cx, cy, w, h, angle, color, 1.0f);
}

/* ---- Making the sprites ------------------------------------------------------------------- */

static float sprite_hash(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

/* Smooth value noise on a grid of `cells`, wrapping. */
static float sprite_noise(float x, float y, int cells)
{
    float fx = x * (float)cells, fy = y * (float)cells;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    float tx = fx - (float)x0, ty = fy - (float)y0;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    int x1 = (x0 + 1) % cells, y1 = (y0 + 1) % cells;
    x0 %= cells;
    y0 %= cells;
    float a = sprite_hash(x0, y0), b = sprite_hash(x1, y0), c = sprite_hash(x0, y1), d = sprite_hash(x1, y1);
    return (a + (b - a) * tx) * (1.0f - ty) + (c + (d - c) * tx) * ty;
}

static float sclamp(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static float smooth_step(float e0, float e1, float x)
{
    float t = sclamp((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

static void put_pixel(uint8_t *p, float r, float g, float b, float a)
{
    p[0] = (uint8_t)(sclamp(r) * 255.0f + 0.5f);
    p[1] = (uint8_t)(sclamp(g) * 255.0f + 0.5f);
    p[2] = (uint8_t)(sclamp(b) * 255.0f + 0.5f);
    p[3] = (uint8_t)(sclamp(a) * 255.0f + 0.5f);
}

/* A white puff: wisps of noise inside a soft round edge, in the alpha. */
static float sprite_smoke(float u, float v, float dx, float dy)
{
    float n = 0.55f * sprite_noise(u, v, 4) + 0.3f * sprite_noise(u, v, 8) + 0.15f * sprite_noise(u, v, 16);
    float edge = 1.0f - (dx * dx + dy * dy);
    edge = edge < 0.0f ? 0.0f : edge * edge;
    return sclamp((n - 0.28f) * 2.4f) * edge;
}

/* A soft round light, brightest in the middle, gone at the edge. */
static float sprite_glow(float dx, float dy)
{
    float r2 = dx * dx + dy * dy;
    if (r2 >= 1.0f)
        return 0.0f;
    float k = 1.0f - r2;
    return expf(-3.5f * r2) * k * k;
}

/* A twinkle: a bright point, a glow, and two long soft rays crossing it. */
static float sprite_flare(float dx, float dy)
{
    float r2 = dx * dx + dy * dy;
    float core = expf(-60.0f * r2);
    float halo = expf(-9.0f * r2) * 0.45f;
    float ax = fabsf(dx), ay = fabsf(dy);
    float rays = expf(-900.0f * ay * ay) * (1.0f - ax) * (1.0f - ax) + expf(-900.0f * ax * ax) * (1.0f - ay) * (1.0f - ay);
    float a = core + halo + rays * 0.9f;
    return r2 < 1.0f ? sclamp(a) : sclamp(rays * 0.9f);
}

/*
 * A soap bubble: clear in the middle, a thin bright rim with a rainbow sheen
 * where the light bends, a window highlight at the top left and a small glint
 * at the bottom right. Its colours are its own (drawn with blend 0).
 */
static void sprite_bubble(uint8_t *p, float dx, float dy)
{
    float r = sqrtf(dx * dx + dy * dy) / 0.96f;
    if (r >= 1.0f) {
        put_pixel(p, 1.0f, 1.0f, 1.0f, 0.0f); /* white, so edges don't darken when filtered */
        return;
    }
    float edge = smooth_step(1.0f, 0.975f, r);
    float film = 0.05f + 0.5f * powf(r, 7.0f);                    /* thicker toward the rim */
    float rim = expf(-((r - 0.955f) * (r - 0.955f)) / 0.0009f);   /* the bright outline */
    float angle = atan2f(dy, dx);
    /* Rainbow sheen, strongest near the rim: cyan at the top left, pink and gold at the bottom right. */
    float hue = angle / 6.2832f + r * 0.6f + 0.55f;
    hue -= floorf(hue);
    float hr = sclamp(fabsf(hue * 6.0f - 3.0f) - 1.0f), hg = sclamp(2.0f - fabsf(hue * 6.0f - 2.0f)),
          hb = sclamp(2.0f - fabsf(hue * 6.0f - 4.0f));
    float sheen = powf(r, 4.0f) * 0.75f;
    float cr = 1.0f - sheen * (1.0f - (0.55f + 0.45f * hr));
    float cg = 1.0f - sheen * (1.0f - (0.55f + 0.45f * hg));
    float cb = 1.0f - sheen * (1.0f - (0.6f + 0.4f * hb));
    float a = film + rim * 0.85f;
    /* The window highlight: a soft, tilted oval near the top left. */
    float hx = (dx + 0.36f) * 0.82f + (dy + 0.42f) * 0.57f, hy = -(dx + 0.36f) * 0.57f + (dy + 0.42f) * 0.82f;
    float spot = sclamp(1.0f - (hx * hx / 0.075f + hy * hy / 0.018f));
    spot = spot * spot * (3.0f - 2.0f * spot);
    /* A small glint and a faint crescent at the bottom right. */
    float gx = dx - 0.5f, gy = dy - 0.52f;
    float glint = expf(-(gx * gx + gy * gy) / 0.0035f);
    float crescent = smooth_step(0.78f, 0.9f, r) * sclamp((dx + dy) * 1.2f) * 0.35f;
    a = a + spot * 0.9f + glint * 0.7f + crescent;
    float white = sclamp(spot + glint + rim * 0.6f);
    cr = cr + (1.0f - cr) * white;
    cg = cg + (1.0f - cg) * white;
    cb = cb + (1.0f - cb) * white;
    put_pixel(p, cr, cg, cb, sclamp(a) * edge);
}

/*
 * A black hole as photographs of simulations show it, seen from just above its
 * disc. The sprite is drawn twice as wide as it is high, so u runs -2..2 and v
 * -1..1 with equal steps on screen. Inside the shadow it is black; the disc of
 * glowing gas crosses in front of it as a thin band, and the far side of the disc,
 * bent by gravity, rises over the top of the shadow (and a little under it). A
 * thin ring of light hugs the shadow. The side turning toward us is brighter,
 * the gas whiter near the middle and blue to purple further out, streaked by
 * turbulence.
 */
#define HOLE_SHADOW 0.34f

static float hole_gas(float r, float angle01, float inner, float outer)
{
    if (r <= inner || r >= outer)
        return 0.0f;
    float f = (r - inner) / (outer - inner);
    float rise = smooth_step(0.0f, 0.06f, f);
    float fall = (1.0f - f) * (1.0f - f);
    float n = 0.65f * sprite_noise(angle01, r * 0.9f, 24) + 0.35f * sprite_noise(angle01 + 0.37f, r * 1.7f, 48);
    float streaks = 0.45f + 0.9f * n * n;
    return rise * fall * streaks;
}

static void sprite_hole(uint8_t *p, float u, float v)
{
    u *= 2.0f;
    const float k = 0.1f;                   /* how flat the disc looks: we see it nearly edge on */
    const float inner = HOLE_SHADOW * 1.55f, outer = 1.95f;
    float r = sqrtf(u * u + v * v);
    float angle01 = atan2f(v, u) / 6.2832f + 0.5f;
    /* Colour and alpha are built up front to back as premultiplied light over what is behind. */
    float cr = 0.0f, cg = 0.0f, cb = 0.0f, a = 0.0f;

    /* The flat disc: its radius at this point of the screen. */
    float vd = v / k;
    float R = sqrtf(u * u + vd * vd);
    float disc_angle01 = atan2f(vd, u) / 6.2832f + 0.5f;
    float doppler = 1.0f + 0.6f * (-u / (R > 0.01f ? R : 0.01f));
    float flat = hole_gas(R, disc_angle01, inner, outer) * doppler;

    /*
     * The far side bent over the top (and, fainter, under the bottom), hugging the shadow:
     * thick over the top, thin at the sides where it meets the flat disc.
     */
    float arch = 0.0f;
    if (r > HOLE_SHADOW) {
        float up = v < 0.0f ? -v / r : 0.0f, down = v > 0.0f ? v / r : 0.0f;
        float width = 0.1f + 0.55f * up * up + 0.12f * down * down;
        float out = (r - HOLE_SHADOW * 1.04f) / width; /* 0 at the shadow's edge, 1 at the arch's outside */
        if (out > -0.1f && out < 1.0f)
            arch = hole_gas(inner + (out > 0.0f ? out : 0.0f) * 0.85f + 0.02f, angle01, inner, inner + 0.85f) *
                   (v < 0.0f ? 1.25f : 0.6f) * (1.0f + 0.4f * (-u / (r + 0.001f)));
    }
    float ring = expf(-((r - HOLE_SHADOW * 1.04f) * (r - HOLE_SHADOW * 1.04f)) / 0.00025f) * 0.9f;

    /* Gas colour: white with a lilac tint near the middle, blue-violet, then purple further out. */
    float heat = 1.0f - sclamp((R - inner) / (outer - inner));
    float gr = 0.62f - 0.12f * heat + 0.42f * heat * heat, gg = 0.3f + 0.6f * heat * heat, gb = 1.0f;

    /* Behind: the far half of the flat disc and the bent light; the shadow covers them; the near half over all. */
    float back = (v < 0.0f ? flat : 0.0f) + arch + ring;
    back = sclamp(back * 1.3f);
    if (r < HOLE_SHADOW) {
        float edge = smooth_step(HOLE_SHADOW, HOLE_SHADOW * 0.94f, r);
        back *= 1.0f - edge;
        cr = (gr + 0.15f) * back;
        cg = (gg + 0.2f) * back;
        cb = gb * back;
        a = back + (1.0f - back) * edge;
    } else {
        cr = (gr + 0.3f * ring) * back;
        cg = (gg + 0.4f * ring) * back;
        cb = gb * back;
        a = back;
    }
    float front = v >= 0.0f ? sclamp(flat * 2.0f) : 0.0f;
    cr = gr * front + cr * (1.0f - front);
    cg = gg * front + cg * (1.0f - front);
    cb = gb * front + cb * (1.0f - front);
    a = front + a * (1.0f - front);
    /* A soft glow round it all, fading out before the sprite's edges. */
    float halo = expf(-(u * u * 0.6f + v * v * 2.2f) * 2.2f) * 0.22f * (1.0f - a);
    cr += 0.62f * halo;
    cg += 0.4f * halo;
    cb += 1.0f * halo;
    a += halo;
    if (a > 0.001f)
        put_pixel(p, cr / a, cg / a, cb / a, a);
    else
        put_pixel(p, 0.6f, 0.4f, 1.0f, 0.0f);
}

static void make_sprite(UiSprite sprite, uint8_t *rgba, int size)
{
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = ((float)x + 0.5f) / (float)size, v = ((float)y + 0.5f) / (float)size;
            float dx = u * 2.0f - 1.0f, dy = v * 2.0f - 1.0f;
            uint8_t *p = rgba + ((size_t)y * (size_t)size + (size_t)x) * 4;
            switch (sprite) {
            case UI_SPRITE_SMOKE:  put_pixel(p, 1.0f, 1.0f, 1.0f, sprite_smoke(u, v, dx, dy)); break;
            case UI_SPRITE_GLOW:   put_pixel(p, 1.0f, 1.0f, 1.0f, sprite_glow(dx, dy)); break;
            case UI_SPRITE_FLARE:  put_pixel(p, 1.0f, 1.0f, 1.0f, sprite_flare(dx, dy)); break;
            case UI_SPRITE_BUBBLE: sprite_bubble(p, dx, dy); break;
            case UI_SPRITE_HOLE:   sprite_hole(p, dx, dy); break;
            default:               put_pixel(p, 1.0f, 1.0f, 1.0f, 0.0f); break;
            }
        }
    }
}

#define PICTURE_FILE_MAX (2 * 1024 * 1024)

static uint8_t *read_picture(const char *path, size_t *size)
{
    FILE *f = path[0] ? fopen(path, "rb") : NULL;
    if (!f)
        return NULL;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);
    long length = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *data = NULL;
    if (length > 0 && length <= PICTURE_FILE_MAX && fseek(f, 0, SEEK_SET) == 0)
        data = malloc((size_t)length);
    if (data && fread(data, 1, (size_t)length, f) != (size_t)length) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *size = data ? (size_t)length : 0;
    return data;
}

/* A picture from the SD card. Made by anyone, so its size is checked before it is decoded. */
static bool fill_from_file(int i)
{
    const PictureFile *file = &s_files[i - UI_SPRITE_THEME];
    bool preview = i >= UI_SPRITE_PREVIEW;
    int size = file->size, w = 0, h = 0, channels = 0;
    size_t bytes = 0;
    uint8_t *png = read_picture(file->path, &bytes);
    uint8_t *decoded = NULL, *pixels = NULL;
    if (png && stbi_info_from_memory(png, (int)bytes, &w, &h, &channels) && w > 0 && h > 0 && w <= 512 && h <= 512 &&
        (preview || (w <= size && h <= size)))
        decoded = stbi_load_from_memory(png, (int)bytes, &w, &h, &channels, 4);
    free(png);
    if (decoded)
        pixels = calloc((size_t)size * (size_t)size, 4);
    if (pixels && preview) {
        /* Stretched over the square (it is drawn at its own shape): each pixel the average of those it covers. */
        for (int y = 0; y < size; y++) {
            int y0 = y * h / size, y1 = (y + 1) * h / size;
            for (int x = 0; x < size; x++) {
                int x0 = x * w / size, x1 = (x + 1) * w / size;
                unsigned sum[3] = { 0, 0, 0 }, n = 0;
                for (int v = y0; v < (y1 > y0 ? y1 : y0 + 1); v++)
                    for (int u = x0; u < (x1 > x0 ? x1 : x0 + 1); u++, n++)
                        for (int k = 0; k < 3; k++)
                            sum[k] += decoded[((size_t)v * (size_t)w + (size_t)u) * 4 + (size_t)k];
                uint8_t *p = pixels + ((size_t)y * (size_t)size + (size_t)x) * 4;
                for (int k = 0; k < 3; k++)
                    p[k] = (uint8_t)(sum[k] / n);
                p[3] = 0xFF;
            }
        }
    } else if (pixels) {
        for (int y = 0; y < h; y++)
            memcpy(pixels + (size_t)y * (size_t)size * 4, decoded + (size_t)y * (size_t)w * 4, (size_t)w * 4);
    }
    stbi_image_free(decoded);
    bool ok = pixels && texture_upload(&s_sprites[i], pixels);
    free(pixels);
    return ok;
}

/* Decodes or draws one sprite into its texture (made by texture_init). False if it can't be. Any thread. */
static bool fill_sprite(int i)
{
    if (i >= UI_SPRITE_THEME)
        return fill_from_file(i);
    int size = k_sprite_size[i];
    size_t bytes = 0;
    const uint8_t *png = sprite_asset((UiSprite)i, &bytes);
    bool ok = false;
    if (png) {
        /* A picture from assets/: it must be the sprite's size. */
        int w = 0, h = 0, channels = 0;
        unsigned char *decoded = stbi_load_from_memory(png, (int)bytes, &w, &h, &channels, 4);
        ok = decoded && w == size && h == size && texture_upload(&s_sprites[i], decoded);
        stbi_image_free(decoded);
    } else {
        uint8_t *pixels = malloc((size_t)size * (size_t)size * 4);
        if (pixels) {
            make_sprite((UiSprite)i, pixels, size);
            ok = texture_upload(&s_sprites[i], pixels);
        }
        free(pixels);
    }
    return ok;
}

static bool s_sprite_tried[UI_SPRITE_COUNT];

static void finish_sprite(int i, bool ok)
{
    s_sprite_tried[i] = true;
    if (!ok)
        texture_free(&s_sprites[i]);
#ifdef __3DS__
    else if (i >= UI_SPRITE_THEME && s_files[i - UI_SPRITE_THEME].sharp)
        C3D_TexSetFilter(&s_sprites[i].tex, GPU_NEAREST, GPU_NEAREST); /* pixel art: hard edges */
#endif
}

/* False when there is nothing to load (no file) or no memory for it. */
static bool sprite_room(int i)
{
    return sprite_size(i) > 0 && texture_init(&s_sprites[i], sprite_size(i));
}

static void load_sprite(int i)
{
    if (sprite_room(i))
        finish_sprite(i, fill_sprite(i));
    else
        s_sprite_tried[i] = true;
}

/*
 * Sprites are made the first time they are drawn. Decoding a big picture takes
 * a while on the 3DS, so it is done on a background thread, one at a time, and
 * the sprite is left out until it is there, except while the upper screen's
 * visualizer draws (ui_sprites_eager): its pictures must all be there. One still
 * to come keeps the screens redrawing (ui_sprites_waiting), so the picker's
 * previews fill in over a few frames without holding them up.
 */
static bool s_sprite_eager, s_sprite_waiting;
static unsigned s_put_off; /* how many times something was left out because it isn't there yet */

static void put_off(void)
{
    s_sprite_waiting = true;
    s_put_off++;
}

unsigned ui_put_off_count(void)
{
    return s_put_off;
}

#ifdef __3DS__
static int  s_sprite_loading = -1; /* being made on the pictures thread */
static bool s_sprite_filled;

static void sprite_job(void *arg)
{
    s_sprite_filled = fill_sprite((int)(intptr_t)arg);
}

static UiFont s_font_loading = UI_FONT_SYSTEM; /* being unpacked on the pictures thread (UI_FONT_SYSTEM: none) */
static void take_font(void);

static void take_sprite(void)
{
    finish_sprite(s_sprite_loading, s_sprite_filled);
    s_sprite_loading = -1;
}

/* Takes what the pictures thread has finished. True when it is free for more. */
static bool pictures_free(void)
{
    if (pictures_busy())
        return false;
    if (s_sprite_loading >= 0)
        take_sprite();
    if (s_font_loading != UI_FONT_SYSTEM)
        take_font();
    return true;
}

static const UiTexture *sprite_ready(UiSprite i)
{
    if (s_sprite_tried[i])
        return &s_sprites[i];
    if (s_sprite_loading == (int)i && s_sprite_eager)
        pictures_wait();
    bool idle = pictures_free();
    if (s_sprite_tried[i])
        return &s_sprites[i];
    if (!s_sprite_eager) {
        if (sprite_size(i) <= 0) {
            s_sprite_tried[i] = true; /* no such file */
            return &s_sprites[i];
        }
        if (idle && !sprite_room(i)) {
            s_sprite_tried[i] = true; /* no memory for it: left out for good, rather than asked for every frame */
            return &s_sprites[i];
        }
        if (idle) {
            s_sprite_loading = (int)i;
            if (!pictures_start(sprite_job, (void *)(intptr_t)i)) { /* no thread: make it here */
                sprite_job((void *)(intptr_t)i);
                take_sprite();
                return &s_sprites[i];
            }
        }
        put_off();
        return NULL;
    }
    load_sprite(i);
    return &s_sprites[i];
}
#else
static int s_sprite_loads = 1; /* the preview harness has no threads: one a frame */

static const UiTexture *sprite_ready(UiSprite i)
{
    if (!s_sprite_tried[i]) {
        if (s_sprite_loads <= 0 && !s_sprite_eager) {
            put_off();
            return NULL;
        }
        s_sprite_loads--;
        load_sprite(i);
    }
    return &s_sprites[i];
}
#endif

void ui_sprite_prepare(UiSprite sprite)
{
    if ((unsigned)sprite < UI_SPRITE_COUNT)
        sprite_ready(sprite);
}

void ui_picture_file(UiSprite sprite, const char *path, int size, bool sharp)
{
    int i = (int)sprite - UI_SPRITE_THEME;
    if (i < 0 || i >= FILE_SPRITES)
        return;
    PictureFile *f = &s_files_next[i];
    snprintf(f->path, sizeof f->path, "%s", path);
    f->size = path[0] ? size : 0;
    f->sharp = sharp;
    s_file_changed[i] = true;
}

/* At the start of a frame: the GPU has finished with the last one, so its pictures can go. */
static void take_picture_files(void)
{
    for (int i = 0; i < FILE_SPRITES; i++) {
        if (!s_file_changed[i])
            continue;
#ifdef __3DS__
        if (s_sprite_loading == UI_SPRITE_THEME + i)
            pictures_wait();
        if (!pictures_busy())
            pictures_free();
#endif
        texture_free(&s_sprites[UI_SPRITE_THEME + i]);
        s_sprite_tried[UI_SPRITE_THEME + i] = false;
        s_files[i] = s_files_next[i];
        s_file_changed[i] = false;
    }
}

void ui_sprites_eager(bool eager)
{
    s_sprite_eager = eager;
}

bool ui_sprites_waiting(void)
{
    return s_sprite_waiting;
}

static void init_textures(void)
{
    texture_init(&s_cover, COVER_TEX);
    texture_init(&s_blur, BLUR_TEX);
    if (texture_init(&s_pixel, PIXEL_TEX)) {
#ifdef __3DS__
        C3D_TexSetFilter(&s_pixel.tex, GPU_NEAREST, GPU_NEAREST); /* hard-edged blocks */
#endif
    }
    /* The small soft shapes are quick to draw and used all over: made now. */
    static const UiSprite now[] = { UI_SPRITE_SMOKE, UI_SPRITE_GLOW, UI_SPRITE_BUBBLE, UI_SPRITE_FLARE };
    for (size_t i = 0; i < sizeof now / sizeof now[0]; i++)
        load_sprite(now[i]);
}

#ifdef __3DS__
static void *s_font_unpacked; /* by the pictures thread, for s_font_loading */
static size_t s_font_unpacked_size;
#endif

static void free_textures(void)
{
#ifdef __3DS__
    pictures_wait();
    s_sprite_loading = -1;
    free(s_font_unpacked);
    s_font_unpacked = NULL;
    s_font_loading = UI_FONT_SYSTEM;
#endif
    texture_free(&s_cover);
    texture_free(&s_blur);
    texture_free(&s_pixel);
    for (int i = 0; i < UI_HOME_COVERS; i++)
        texture_free(&s_home[i]);
    for (int i = 0; i < UI_SPRITE_COUNT; i++) {
        texture_free(&s_sprites[i]);
        s_sprite_tried[i] = false;
    }
}

#ifdef __3DS__
#include "cute_font_gz.h"
#include "mono_font_gz.h"
#include "marker_font_gz.h"
#include "sans_font_gz.h"
#endif

#ifdef __3DS__
/* Unpacks a font compressed with gzip (see the Makefile): a 10-byte header, the data, then a checksum and the size. */
static void *unpack_font(const uint8_t *gz, size_t gz_size, size_t *size)
{
    if (gz_size < 18 || gz[0] != 0x1F || gz[1] != 0x8B || gz[3] != 0)
        return NULL;
    const uint8_t *end = gz + gz_size - 4;
    int n = (int)((uint32_t)end[0] | (uint32_t)end[1] << 8 | (uint32_t)end[2] << 16 | (uint32_t)end[3] << 24);
    char *out = malloc((size_t)n);
    if (out && stbi_zlib_decode_noheader_buffer(out, n, (const char *)gz + 10, (int)gz_size - 18) != n) {
        free(out);
        return NULL;
    }
    *size = (size_t)n;
    return out;
}
#endif

/*
 * `spacing`: its rows' distance apart against the system font's, or 0 for the font's own line feed.
 * `own_baseline`: its letters sit in its own rows (laid out with its own line feed) instead of on the system font's
 * baseline. A font much taller or shorter than the system font needs it, or its text lands above or below the room
 * measured for it.
 */
/* `data`: the font as it is used, unpacked (on the 3DS). */
static void load_font(UiFont which, const void *data, size_t size, float spacing, bool own_baseline)
{
    ExtraFont *f = &s_fonts[which];
    f->size = 1.0f;
    f->shift = 0.0f;
    f->font = data ? C2D_FontLoadFromMem(data, size) : NULL; /* makes its own copy, where the GPU can read it */
    if (!f->font)
        return;
    f->spacing = spacing;
#ifdef __3DS__
    C2D_FontSetFilter(f->font, GPU_LINEAR, GPU_LINEAR);
    TGLP_s *mine = C2D_FontGetInfo(f->font)->tglp, *system = fontGetGlyphInfo(NULL);
    if (mine && system && !own_baseline)
        f->shift = (float)system->baselinePos - (float)mine->baselinePos;
    /*
     * citro2d draws every font as if its cells were 30 pixels high (the
     * system font's), shrinking a bigger one (Cherry Bomb One has 48-pixel
     * cells) by that much, while text here is measured and placed from the
     * font's own widths. Drawing it bigger by the same amount puts it back at
     * its own size, so its letters fill the room they are given.
     */
    if (mine && mine->cellHeight > 0)
        f->size = (float)mine->cellHeight / 30.0f;
#endif
    if (spacing <= 0.0f) {
        FINF_s *info = C2D_FontGetInfo(f->font);
        f->spacing = info && info->lineFeed > 0 ? (float)info->lineFeed / s_line_feed : 1.0f;
    }
}

/*
 * The visualizers' fonts are loaded the first time one is chosen with ui_set_font (each is copied into memory the GPU
 * can read, Permanent Marker alone about 1.5 MB), so styles that are never shown cost nothing.
 */
static bool s_font_tried[UI_FONT_COUNT];

#ifdef __3DS__
static void unpack_job(void *arg)
{
    s_font_unpacked = NULL;
    switch ((UiFont)(intptr_t)arg) {
    case UI_FONT_CUTE:   s_font_unpacked = unpack_font(cute_font_gz, cute_font_gz_size, &s_font_unpacked_size); break;
    case UI_FONT_MONO:   s_font_unpacked = unpack_font(mono_font_gz, mono_font_gz_size, &s_font_unpacked_size); break;
    case UI_FONT_MARKER: s_font_unpacked = unpack_font(marker_font_gz, marker_font_gz_size, &s_font_unpacked_size); break;
    case UI_FONT_SANS:    s_font_unpacked = unpack_font(sans_font_gz, sans_font_gz_size, &s_font_unpacked_size); break;
    default: break;
    }
}

static void take_font(void)
{
    UiFont which = s_font_loading;
    s_font_loading = UI_FONT_SYSTEM;
    s_font_tried[which] = true;
    /* Cherry Bomb One's rows sit closer together: its letters are rounder and shorter-tailed. */
    load_font(which, s_font_unpacked, s_font_unpacked_size, which == UI_FONT_CUTE ? 0.82f : 0.0f,
              which == UI_FONT_MARKER || which == UI_FONT_SANS);
    free(s_font_unpacked);
    s_font_unpacked = NULL;
    text_cache_flush(); /* meanwhile its text was laid out in the system font */
}

/* Like the sprites: unpacked on the pictures thread (the system font stands in), or here and now while eager. */
static void ensure_font(UiFont which)
{
    if (which <= UI_FONT_SYSTEM || which >= UI_FONT_COUNT || s_font_tried[which])
        return;
    if (s_sprite_eager)
        pictures_wait();
    bool idle = pictures_free();
    if (s_font_tried[which])
        return;
    if (idle) {
        s_font_loading = which;
        if (s_sprite_eager || !pictures_start(unpack_job, (void *)(intptr_t)which)) {
            unpack_job((void *)(intptr_t)which);
            take_font();
            return;
        }
    }
    put_off();
}
#else
static void ensure_font(UiFont which)
{
    if (which <= UI_FONT_SYSTEM || which >= UI_FONT_COUNT || s_font_tried[which])
        return;
    s_font_tried[which] = true;
    /* The preview harness's stand-ins. */
    static const char names[UI_FONT_COUNT];
    load_font(which, names, (size_t)which, which == UI_FONT_CUTE ? 0.82f : 0.0f,
              which == UI_FONT_MARKER || which == UI_FONT_SANS);
}
#endif

void ui_set_font(UiFont font)
{
    ensure_font(font);
    s_font = font;
}

bool ui_init(void)
{
    if (R_FAILED(fontEnsureMapped()))
        return false;

    s_text_buf = C2D_TextBufNew(TEXT_BUF_GLYPHS);
    s_cache_buf = C2D_TextBufNew(TEXT_CACHE_GLYPHS);
    if (!s_text_buf)
        return false;

    FINF_s *info = fontGetInfo(NULL);
    if (info && info->lineFeed > 0)
        s_line_feed = (float)info->lineFeed;

    for (int i = 0; i <= CORNER_SEGMENTS; i++) {
        float angle = (UI_PI / 2.0f) * (float)i / (float)CORNER_SEGMENTS;
        s_cos[i] = cosf(angle);
        s_sin[i] = sinf(angle);
    }
    init_textures();
    return true;
}

void ui_exit(void)
{
    free_textures();
    for (int i = 0; i < UI_FONT_COUNT; i++) {
        if (s_fonts[i].font) {
            C2D_FontFree(s_fonts[i].font);
            s_fonts[i].font = NULL;
        }
        s_font_tried[i] = false;
    }
    if (s_cache_buf) {
        C2D_TextBufDelete(s_cache_buf);
        s_cache_buf = NULL;
    }
    if (s_text_buf) {
        C2D_TextBufDelete(s_text_buf);
        s_text_buf = NULL;
    }
}

void ui_begin_frame(void)
{
    C2D_TextBufClear(s_text_buf);
    take_picture_files();
#ifndef __3DS__
    s_sprite_loads = 1;
#endif
    s_sprite_waiting = false;
    s_depth = 0;
    s_transform.dx = 0.0f;
    s_transform.dy = 0.0f;
    s_transform.alpha = 1.0f;
    s_eye = 0.0f;
}

bool ui_rect_contains(UiRect r, float x, float y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

uint32_t ui_with_alpha(uint32_t color, uint8_t alpha)
{
    return (color & 0x00FFFFFFu) | ((uint32_t)alpha << 24);
}

static uint32_t lerp_color(uint32_t a, uint32_t b, float t)
{
    if (a == b || t <= 0.0f)
        return a;
    if (t >= 1.0f)
        return b;

    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        float ca = (float)((a >> shift) & 0xFF);
        float cb = (float)((b >> shift) & 0xFF);
        uint32_t c = (uint32_t)(ca + (cb - ca) * t + 0.5f);
        out |= (c & 0xFF) << shift;
    }
    return out;
}

/* ---- Shapes -------------------------------------------------------------------- */

void ui_rect(float x, float y, float w, float h, uint32_t color)
{
    prim_rect(x, y, w, h, color, color, color, color);
}

void ui_rect_vgrad(float x, float y, float w, float h, uint32_t top, uint32_t bottom)
{
    prim_rect(x, y, w, h, top, top, bottom, bottom);
}

void ui_circle(float cx, float cy, float r, uint32_t color)
{
    prim_ellipse(cx - r, cy - r, r * 2.0f, r * 2.0f, color);
}

void ui_ellipse(float x, float y, float w, float h, uint32_t color)
{
    prim_ellipse(x, y, w, h, color);
}

void ui_line(float x0, float y0, float x1, float y1, float thickness, uint32_t color)
{
    prim_line(x0, y0, x1, y1, thickness, color);
}

/* Quarter-circle fan. (sx, sy) pick the corner; colours follow the shape's vertical gradient. */
static void corner_fan(float cx, float cy, float r, float sx, float sy, int stride,
                       float y0, float h, uint32_t top, uint32_t bottom)
{
    uint32_t centre = lerp_color(top, bottom, (cy - y0) / h);
    float px = cx + sx * r;
    float py = cy;
    uint32_t pc = centre;

    for (int k = stride; k <= CORNER_SEGMENTS; k += stride) {
        float nx = cx + sx * r * s_cos[k];
        float ny = cy + sy * r * s_sin[k];
        uint32_t nc = lerp_color(top, bottom, (ny - y0) / h);
        prim_triangle(cx, cy, centre, px, py, pc, nx, ny, nc);
        px = nx;
        py = ny;
        pc = nc;
    }
}

void ui_round_rect_vgrad(float x, float y, float w, float h, float r, uint32_t top, uint32_t bottom)
{
    if (w <= 0.0f || h <= 0.0f)
        return;
    if (r > w * 0.5f)
        r = w * 0.5f;
    if (r > h * 0.5f)
        r = h * 0.5f;
    if (r < 1.0f) {
        ui_rect_vgrad(x, y, w, h, top, bottom);
        return;
    }

    /* Built from non-overlapping pieces so translucent colours blend evenly. */
    int stride = r >= 8.0f ? 1 : (r >= 4.0f ? 2 : 3);

    prim_rect(x + r, y, w - 2.0f * r, h, top, top, bottom, bottom);

    float y1 = y + r;
    float y2 = y + h - r;
    if (y2 > y1) {
        uint32_t c1 = lerp_color(top, bottom, r / h);
        uint32_t c2 = lerp_color(top, bottom, (h - r) / h);
        prim_rect(x, y1, r, y2 - y1, c1, c1, c2, c2);
        prim_rect(x + w - r, y1, r, y2 - y1, c1, c1, c2, c2);
    }

    corner_fan(x + r, y + r, r, -1.0f, -1.0f, stride, y, h, top, bottom);
    corner_fan(x + w - r, y + r, r, 1.0f, -1.0f, stride, y, h, top, bottom);
    corner_fan(x + r, y + h - r, r, -1.0f, 1.0f, stride, y, h, top, bottom);
    corner_fan(x + w - r, y + h - r, r, 1.0f, 1.0f, stride, y, h, top, bottom);
}

void ui_round_rect(float x, float y, float w, float h, float r, uint32_t color)
{
    ui_round_rect_vgrad(x, y, w, h, r, color, color);
}

void ui_gloss(float x, float y, float w, float h, float r)
{
    float gr = r > 1.0f ? r - 1.0f : 0.0f;
    ui_round_rect_vgrad(x + 2.0f, y + 1.0f, w - 4.0f, h * 0.5f, gr, COL_GLOSS_TOP, COL_GLOSS_BOTTOM);
}

void ui_panel(float x, float y, float w, float h, float r)
{
    ui_round_rect(x, y + 2.0f, w, h, r, COL_SHADOW);
    ui_round_rect(x, y, w, h, r, COL_PANEL_EDGE);
    ui_round_rect_vgrad(x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, r - 1.0f, COL_PANEL_TOP, COL_PANEL_BOTTOM);
}

float ui_button(UiRect b, UiButtonStyle style, bool pressed, bool enabled)
{
    float r = b.h * 0.32f;
    uint32_t top, bottom, edge;

    if (!enabled) {
        pressed = false;
        top = COL_DISABLED_TOP;
        bottom = COL_DISABLED_BOTTOM;
        edge = COL_DISABLED_EDGE;
    } else if (style == UI_BUTTON_PRIMARY) {
        top = pressed ? COL_PRIMARY : COL_PRIMARY_LIGHT;
        bottom = pressed ? COL_PRIMARY_PRESSED : COL_PRIMARY;
        edge = COL_PRIMARY_DARK;
    } else {
        top = pressed ? COL_CHIP_BG : COL_PANEL_TOP;
        bottom = pressed ? COL_PRESSED_ROW : COL_PANEL_BOTTOM;
        edge = COL_PANEL_EDGE;
    }

    float dy = pressed ? 1.0f : 0.0f;
    if (!pressed && enabled)
        ui_round_rect(b.x, b.y + 2.0f, b.w, b.h, r, COL_SHADOW);
    ui_round_rect(b.x, b.y + dy, b.w, b.h, r, edge);
    ui_round_rect_vgrad(b.x + 1.0f, b.y + dy + 1.0f, b.w - 2.0f, b.h - 2.0f, r - 1.0f, top, bottom);
    if (!pressed && enabled)
        ui_gloss(b.x + 1.0f, b.y + 1.0f, b.w - 2.0f, b.h - 2.0f, r - 1.0f);
    return dy;
}

/* ---- Text ------------------------------------------------------------------------ */

static const uint8_t *next_codepoint(const uint8_t *p, uint32_t *cp)
{
    ssize_t n = decode_utf8(cp, p);
    if (n <= 0) {
        *cp = '?';
        n = 1;
    }
    return p + n;
}

/* The font to draw s in: the chosen one only when it has every character of s (NULL: the system font). */
static C2D_Font font_for(const char *s)
{
    C2D_Font font = s_fonts[s_font].font;
    if (!font)
        return NULL;
    int missing = C2D_FontGetInfo(font)->alterCharIndex;
    const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        uint32_t cp;
        p = next_codepoint(p, &cp);
        if (cp != '?' && cp >= ' ' && C2D_FontGlyphIndexFromCodePoint(font, cp) == missing)
            return NULL;
    }
    return font;
}

static const ExtraFont *extra_font(C2D_Font font)
{
    for (int i = 1; i < UI_FONT_COUNT; i++)
        if (font && s_fonts[i].font == font)
            return &s_fonts[i];
    return NULL;
}

static float glyph_advance(C2D_Font font, uint32_t cp, float scale)
{
    /* Looking a letter up in the system font is slow: the common ones (Latin, Greek, Cyrillic) are remembered. */
    static uint16_t s_widths[0x500]; /* width + 1; 0: not looked up yet */
    if (!font && cp < sizeof s_widths / sizeof s_widths[0]) {
        if (!s_widths[cp]) {
            charWidthInfo_s *w = fontGetCharWidthInfo(NULL, fontGlyphIndexFromCodePoint(NULL, cp));
            s_widths[cp] = (uint16_t)((w ? w->charWidth : 0) + 1);
        }
        return (float)(s_widths[cp] - 1) * scale;
    }
    charWidthInfo_s *info = font ? C2D_FontGetCharWidthInfo(font, C2D_FontGlyphIndexFromCodePoint(font, cp))
                                 : fontGetCharWidthInfo(NULL, fontGlyphIndexFromCodePoint(NULL, cp));
    return info ? (float)info->charWidth * scale : 0.0f;
}

float ui_line_height(float scale)
{
    if (s_fonts[s_font].font)
        return s_line_feed * scale * s_fonts[s_font].spacing;
    return s_line_feed * scale;
}

/*
 * The app's own texts are drawn in the chosen language. They are known by where
 * they are: written in the code, so in the program's read-only part, where a
 * song's name or anything else from the SD card never is. Texts made from
 * parts (snprintf) are translated with T() where they are made.
 */
extern const char __start__[], __exidx_start[]; /* from the linker: the code and its constants */

static const char *shown(const char *s)
{
    return s >= __start__ && s < __exidx_start ? T(s) : s;
}

static float measure(const char *s);

/*
 * Other languages are longer. A short label made smaller to take about the
 * room its English text was given; sentences and measured rows keep their size.
 */
#define LABEL_GROWS 1.25f
#define LABEL_LEAST 0.72f

static float label_scale(const char *english, const char *text, float scale)
{
    if (text == english)
        return scale;
    float room = measure(english) * LABEL_GROWS + 16.0f / scale, width = measure(text);
    if (width <= room || room * scale > 150.0f)
        return scale;
    float k = room / width;
    return scale * (k > LABEL_LEAST ? k : LABEL_LEAST);
}

static float measure(const char *s)
{
    C2D_Font font = font_for(s);
    float width = 0.0f;
    const uint8_t *p = (const uint8_t *)s;
    while (*p && *p != '\n') {
        uint32_t cp;
        p = next_codepoint(p, &cp);
        width += glyph_advance(font, cp, 1.0f);
    }
    return width;
}

float ui_text_measure(const char *s, float scale)
{
    if (!s || !*s)
        return 0.0f;
    const char *text = shown(s);
    return measure(text) * label_scale(s, text, scale);
}

float ui_text_width(const char *s, float scale)
{
    if (!s || !*s)
        return 0.0f;
    const char *text = shown(s);
    scale = label_scale(s, text, scale);
    s = text;
    TextSlot *slot = text_cache_slot(s);
    if (!slot)
        return measure(s) * scale;
    if (!slot->measured) {
        slot->width = measure(s);
        slot->measured = true;
    }
    return slot->width * scale;
}

/* Number of leading bytes of s that fit in max_w pixels and max_bytes, on a character boundary. */
static size_t fit_bytes(const char *s, float scale, float max_w, size_t max_bytes)
{
    C2D_Font font = font_for(s);
    const uint8_t *start = (const uint8_t *)s;
    const uint8_t *p = start;
    float width = 0.0f;

    while (*p && *p != '\n') {
        uint32_t cp;
        const uint8_t *next = next_codepoint(p, &cp);
        float advance = glyph_advance(font, cp, scale);
        if (width + advance > max_w || (size_t)(next - start) > max_bytes)
            break;
        width += advance;
        p = next;
    }
    return (size_t)(p - start);
}

/* The laid-out text for s: from the cache, or parsed now (into the cache, or this frame's buffer). */
static bool layout(const char *s, C2D_Text *out)
{
    TextSlot *slot = s_cache_buf ? text_cache_slot(s) : NULL;
    if (slot && slot->parsed) {
        *out = slot->text;
        return true;
    }
    C2D_Font font = font_for(s); /* only when parsing: it looks up every character */
    if (slot) {
        /* C2D_TextParse returns where it stopped: short of the end means the glyph space ran out. */
        if (*C2D_TextFontParse(&slot->text, font, s_cache_buf, s) != '\0') {
            /* Start over (text already drawn this frame is unaffected: its vertices are already made). */
            text_cache_flush();
            slot = text_cache_slot(s);
            if (slot && *C2D_TextFontParse(&slot->text, font, s_cache_buf, s) != '\0')
                slot = NULL;
        }
        if (slot) {
            C2D_TextOptimize(&slot->text);
            slot->parsed = true;
            *out = slot->text;
            return true;
        }
    }
    C2D_TextFontParse(out, font, s_text_buf, s);
    C2D_TextOptimize(out);
    return true;
}

static void draw_string(const char *s, float x, float y, float scale, uint32_t color, UiAlign align)
{
    C2D_Text text;
    if (!layout(s, &text))
        return;

    u32 flags = C2D_WithColor;
    if (align == UI_ALIGN_CENTER)
        flags |= C2D_AlignCenter;
    else if (align == UI_ALIGN_RIGHT)
        flags |= C2D_AlignRight;
    const ExtraFont *f = extra_font(text.font);
    float shift = f ? f->shift * scale : 0.0f, size = f ? scale * f->size : scale;
    C2D_DrawText(&text, flags, x + s_transform.dx, y + s_transform.dy + shift, UI_DEPTH, size, size, faded(color));
}

void ui_text(const char *s, float x, float y, float scale, uint32_t color, UiAlign align, float max_w)
{
    if (!s || !*s)
        return;
    const char *text = shown(s);
    float full = scale;
    scale = label_scale(s, text, scale);
    y += (full - scale) * FONT_CELL_HEIGHT * 0.5f;
    s = text;
    /* A translation a little too long is drawn smaller rather than cut short. */
    if (max_w > 0.0f && lang_is_translation(s)) {
        float width = ui_text_width(s, scale), least = full * LABEL_LEAST;
        if (width > max_w && scale > least) {
            float k = scale * max_w / width * 0.995f;
            k = k > least ? k : least;
            y += (scale - k) * FONT_CELL_HEIGHT * 0.5f;
            scale = k;
        }
    }

    if (max_w > 0.0f && ui_text_width(s, scale) > max_w) {
        char buf[TEXT_MAX_BYTES];
        /* Where it is cut is kept with the text (ui_text_width just made its slot), as it is drawn every frame. */
        TextSlot *slot = text_cache_slot(s);
        size_t n;
        if (slot && slot->fit_bytes > 0 && slot->fit_scale == scale && slot->fit_max == max_w) {
            n = slot->fit_bytes;
        } else {
            float ellipsis = ui_text_width("...", scale);
            slot = text_cache_slot(s); /* measuring "..." may have started the cache over */
            n = fit_bytes(s, scale, max_w - ellipsis, sizeof buf - 4);
            if (slot && n > 0) {
                slot->fit_scale = scale;
                slot->fit_max = max_w;
                slot->fit_bytes = (uint32_t)n;
            }
        }
        while (n > 0 && s[n - 1] == ' ')
            n--;
        memcpy(buf, s, n);
        memcpy(buf + n, "...", 4);
        draw_string(buf, x, y, scale, color, align);
        return;
    }
    draw_string(s, x, y, scale, color, align);
}

void ui_text_vcenter(const char *s, float x, float y, float h, float scale, uint32_t color,
                     UiAlign align, float max_w)
{
    ui_text(s, x, y + (h - FONT_CELL_HEIGHT * scale) * 0.5f, scale, color, align, max_w);
}

/* Kana, kanji and their punctuation. */
static bool breaks_anywhere(const char *s)
{
    uint32_t cp = 0;
    next_codepoint((const uint8_t *)s, &cp);
    return (cp >= 0x3000 && cp < 0xA000) || (cp >= 0xFF00 && cp < 0xFFF0);
}

static bool closing_mark(const char *s)
{
    static const char *const marks[] = { "。", "、", "」", "）", "！", "？", "：", "・", "ー", "ょ", "ゃ", "ゅ", "っ", "ッ" };
    for (size_t i = 0; i < sizeof marks / sizeof marks[0]; i++)
        if (strncmp(s, marks[i], 3) == 0)
            return true;
    return false;
}

int ui_text_wrapped(const char *s, float x, float y, float scale, uint32_t color, float max_w,
                    int max_lines, UiAlign align)
{
    char buf[TEXT_MAX_BYTES];
    float line_h = ui_line_height(scale);
    int lines = 0;
    if (s)
        s = shown(s);
    /* A longer translation may have to be smaller to get into its lines. */
    if (s && lang_is_translation(s)) {
        float room = max_w * ((float)max_lines - 0.35f), width = ui_text_width(s, scale);
        if (max_lines > 1 && width > room)
            scale *= room / width > LABEL_LEAST ? room / width : LABEL_LEAST;
    }

    while (s && *s && lines < max_lines) {
        float ly = y + (float)lines * line_h;
        if (lines == max_lines - 1 || ui_text_width(s, scale) <= max_w) {
            ui_text(s, x, ly, scale, color, align, max_w);
            return lines + 1;
        }

        /* Break after the last whole word that fits; split a word only if it alone is too wide. */
        size_t fit = fit_bytes(s, scale, max_w, sizeof buf - 1);
        size_t cut = 0;
        for (size_t i = fit; i > 0; i--) {
            if (s[i] == ' ') {
                cut = i;
                break;
            }
        }
        /* Japanese has no spaces: it breaks anywhere, but not before a closing mark such as a full stop. */
        if (fit > 0 && (breaks_anywhere(s + fit) || cut == 0)) {
            cut = fit;
            if (closing_mark(s + cut))
                do
                    cut--;
                while (cut > 0 && ((uint8_t)s[cut] & 0xC0) == 0x80);
            if (cut == 0)
                cut = fit;
        }
        if (cut == 0) {
            uint32_t cp;
            cut = (size_t)(next_codepoint((const uint8_t *)s, &cp) - (const uint8_t *)s);
        }

        memcpy(buf, s, cut);
        buf[cut] = '\0';
        ui_text(buf, x, ly, scale, color, align, 0.0f);

        s += cut;
        while (*s == ' ')
            s++;
        lines++;
    }
    return lines;
}

#define BADGE_H 14.0f
#define CHIP_H  16.0f

float ui_key_badge_width(const char *label)
{
    float w = ui_text_width(label, TEXT_TINY) + 8.0f;
    return w < BADGE_H ? BADGE_H : w;
}

float ui_key_badge(const char *label, float x, float cy)
{
    float w = ui_key_badge_width(label);
    ui_round_rect(x, cy - BADGE_H * 0.5f, w, BADGE_H, BADGE_H * 0.5f, COL_KEY_BG);
    ui_text_vcenter(label, x + w * 0.5f, cy - BADGE_H * 0.5f, BADGE_H, TEXT_TINY, COL_TEXT_ON_PRIMARY,
                    UI_ALIGN_CENTER, 0.0f);
    return w;
}

float ui_chip_width(const char *label)
{
    return ui_text_width(label, TEXT_TINY) + 12.0f;
}

float ui_chip(const char *label, float x, float cy, uint32_t background, uint32_t ink)
{
    float w = ui_chip_width(label);
    ui_round_rect(x, cy - CHIP_H * 0.5f, w, CHIP_H, CHIP_H * 0.5f, background);
    ui_text_vcenter(label, x + w * 0.5f, cy - CHIP_H * 0.5f, CHIP_H, TEXT_TINY, ink, UI_ALIGN_CENTER, 0.0f);
    return w;
}

/* ---- Icons ------------------------------------------------------------------------ */

void ui_icon_play(float cx, float cy, float s, uint32_t color)
{
    prim_triangle(cx - s * 0.36f, cy - s * 0.5f, color,
                     cx - s * 0.36f, cy + s * 0.5f, color,
                     cx + s * 0.50f, cy, color);
}

void ui_icon_pause(float cx, float cy, float s, uint32_t color)
{
    float bar = s * 0.30f;
    float gap = s * 0.22f;
    ui_round_rect(cx - gap * 0.5f - bar, cy - s * 0.5f, bar, s, 1.5f, color);
    ui_round_rect(cx + gap * 0.5f, cy - s * 0.5f, bar, s, 1.5f, color);
}

void ui_icon_next(float cx, float cy, float s, uint32_t color)
{
    prim_triangle(cx - s * 0.42f, cy - s * 0.5f, color,
                     cx - s * 0.42f, cy + s * 0.5f, color,
                     cx + s * 0.22f, cy, color);
    ui_rect(cx + s * 0.24f, cy - s * 0.5f, s * 0.18f, s, color);
}

void ui_icon_prev(float cx, float cy, float s, uint32_t color)
{
    prim_triangle(cx + s * 0.42f, cy - s * 0.5f, color,
                     cx + s * 0.42f, cy + s * 0.5f, color,
                     cx - s * 0.22f, cy, color);
    ui_rect(cx - s * 0.42f, cy - s * 0.5f, s * 0.18f, s, color);
}

/*
 * The note's parts meet without overlapping, so a see-through note (faded,
 * or a light colour) has no darker areas where two shapes would be drawn
 * twice: the stem stops at the head's outline, a small fan fills the curve
 * between them, and the flag starts at the stem's edge.
 */
void ui_icon_note(float cx, float cy, float s, uint32_t color)
{
    float head_w = s * 0.46f;
    float head_h = s * 0.36f;
    float head_x = cx - s * 0.40f;
    float head_y = cy + s * 0.14f;
    prim_ellipse(head_x, head_y, head_w, head_h, color);

    float a = head_w * 0.5f, b = head_h * 0.5f;
    float ex = head_x + a, ey = head_y + b;
    float stem_w = s * 0.11f;
    float stem_x = head_x + head_w - stem_w;
    float stem_top = cy - s * 0.50f;

    /* Where the head's outline is under the stem's left edge: the stem ends there. */
    float u = (stem_x - ex) / a;
    float joint = ey - b * sqrtf(1.0f - u * u);
    ui_rect(stem_x, stem_top, stem_w, joint - stem_top, color);

    /* Between the stem's end and the head's curve, on the right: a fan following the curve. */
    const int steps = 5;
    float right = stem_x + stem_w;
    float px = stem_x, py = joint;
    for (int i = 1; i <= steps; i++) {
        float x = stem_x + stem_w * (float)i / (float)steps;
        float v = (x - ex) / a;
        float y = ey - b * sqrtf(v * v < 1.0f ? 1.0f - v * v : 0.0f);
        prim_triangle(right, joint, color, px, py, color, x, y, color);
        px = x;
        py = y;
    }

    /* Flag */
    prim_triangle(right, stem_top, color,
                  right, stem_top + s * 0.30f, color,
                  right + s * 0.32f, stem_top + s * 0.38f, color);
}

void ui_icon_folder(float cx, float cy, float s)
{
    float w = s * 1.20f;
    float h = s * 0.82f;
    float x = cx - w * 0.5f;
    float y = cy - h * 0.5f + s * 0.08f;
    ui_round_rect(x, y - s * 0.16f, w * 0.48f, s * 0.34f, 2.0f, COL_FOLDER_TAB);
    ui_round_rect(x, y, w, h, 2.5f, COL_FOLDER_BODY);
    ui_rect(x + 2.0f, y + 1.0f, w - 4.0f, 1.0f, ui_with_alpha(COL_WHITE, 0xA0));
}

void ui_icon_warning(float cx, float cy, float s)
{
    float h = s * 0.92f;
    prim_triangle(cx, cy - h * 0.5f, COL_WARNING,
                     cx - s * 0.56f, cy + h * 0.5f, COL_WARNING,
                     cx + s * 0.56f, cy + h * 0.5f, COL_WARNING);
    ui_rect(cx - s * 0.06f, cy - h * 0.14f, s * 0.12f, h * 0.36f, COL_INK_DARK);
    ui_rect(cx - s * 0.06f, cy + h * 0.29f, s * 0.12f, s * 0.11f, COL_INK_DARK);
}

void ui_icon_error(float cx, float cy, float s)
{
    ui_circle(cx, cy, s * 0.5f, COL_ERROR);
    ui_rect(cx - s * 0.06f, cy - s * 0.28f, s * 0.12f, s * 0.34f, COL_TEXT_ON_PRIMARY);
    ui_rect(cx - s * 0.06f, cy + s * 0.13f, s * 0.12f, s * 0.12f, COL_TEXT_ON_PRIMARY);
}

void ui_icon_info(float cx, float cy, float s)
{
    ui_circle(cx, cy, s * 0.5f, COL_PRIMARY);
    ui_rect(cx - s * 0.06f, cy - s * 0.27f, s * 0.12f, s * 0.12f, COL_TEXT_ON_PRIMARY);
    ui_rect(cx - s * 0.06f, cy - s * 0.08f, s * 0.12f, s * 0.34f, COL_TEXT_ON_PRIMARY);
}

void ui_icon_chevron(float cx, float cy, float s, bool left, uint32_t color)
{
    float dir = left ? -1.0f : 1.0f;
    float tip_x = cx + dir * s * 0.25f;
    float tail_x = cx - dir * s * 0.25f;
    float t = s * 0.2f > 1.5f ? s * 0.2f : 1.5f;
    ui_line(tail_x, cy - s * 0.5f, tip_x, cy, t, color);
    ui_line(tip_x, cy, tail_x, cy + s * 0.5f, t, color);
    ui_circle(tip_x, cy, t * 0.5f, color);
}

void ui_icon_levels(float cx, float cy, float s, uint32_t color, unsigned frame, bool animate)
{
    static const float rest[3] = { 0.55f, 1.0f, 0.75f };
    float bar = s * 0.24f;
    float gap = s * 0.14f;
    float x = cx - (3.0f * bar + 2.0f * gap) * 0.5f;
    float base = cy + s * 0.5f;

    for (int i = 0; i < 3; i++) {
        float k = rest[i];
        if (animate) {
            float t = (float)frame * (0.11f + 0.035f * (float)i) + (float)i * 1.7f;
            k = 0.35f + 0.65f * fabsf(sinf(t));
        }
        float h = s * k;
        if (h < 2.0f)
            h = 2.0f;
        ui_rect(x + (float)i * (bar + gap), base - h, bar, h, color);
    }
}

void ui_icon_battery(float x, float y, int percent, bool charging)
{
    const float w = 22.0f;
    const float h = 11.0f;
    ui_round_rect(x, y, w, h, 2.5f, COL_TEXT_MUTED);
    ui_round_rect(x + 1.5f, y + 1.5f, w - 3.0f, h - 3.0f, 1.5f, COL_PANEL_TOP);
    ui_rect(x + w, y + 3.0f, 2.0f, h - 6.0f, COL_TEXT_MUTED);

    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    uint32_t fill = charging ? COL_SUCCESS : (percent <= 20 ? COL_ERROR : COL_ICON);
    float fill_w = (w - 6.0f) * (float)percent / 100.0f;
    if (percent > 0 && fill_w < 1.5f)
        fill_w = 1.5f;
    ui_rect(x + 3.0f, y + 3.0f, fill_w, h - 6.0f, fill);

    if (charging) {
        float cx = x + w * 0.5f;
        float cy = y + h * 0.5f;
        prim_triangle(cx + 1.5f, y + 1.0f, COL_INK_DARK, cx - 3.0f, cy + 0.8f, COL_INK_DARK,
                         cx + 0.3f, cy + 0.8f, COL_INK_DARK);
        prim_triangle(cx - 0.3f, cy - 0.8f, COL_INK_DARK, cx + 3.0f, cy - 0.8f, COL_INK_DARK,
                         cx - 1.5f, y + h - 1.0f, COL_INK_DARK);
    }
}

void ui_icon_gear(float cx, float cy, float s, uint32_t color, uint32_t hole)
{
    const float body = s * 0.33f;
    const float tooth_in = s * 0.26f;
    const float tooth_out = s * 0.50f;
    const float half_w = s * 0.095f;

    for (int i = 0; i < 8; i++) {
        float angle = (float)i * (2.0f * UI_PI / 8.0f);
        float ux = cosf(angle), uy = sinf(angle); /* along the tooth */
        float px = -uy, py = ux;                    /* across it */
        float x0 = cx + ux * tooth_in, y0 = cy + uy * tooth_in;
        float x1 = cx + ux * tooth_out, y1 = cy + uy * tooth_out;
        prim_triangle(x0 + px * half_w, y0 + py * half_w, color, x0 - px * half_w, y0 - py * half_w, color,
                         x1 + px * half_w, y1 + py * half_w, color);
        prim_triangle(x0 - px * half_w, y0 - py * half_w, color, x1 - px * half_w, y1 - py * half_w, color,
                         x1 + px * half_w, y1 + py * half_w, color);
    }
    ui_circle(cx, cy, body, color);
    ui_circle(cx, cy, s * 0.14f, hole);
}

void ui_icon_search(float cx, float cy, float s, uint32_t color, uint32_t background)
{
    float r = s * 0.30f;
    float gx = cx - s * 0.10f, gy = cy - s * 0.10f; /* the glass sits up and left, the handle goes down and right */
    float d = 0.7071f;
    ui_line(gx + r * d, gy + r * d, cx + s * 0.42f, cy + s * 0.42f, s * 0.16f, color);
    ui_circle(gx, gy, r + s * 0.04f, color);
    ui_circle(gx, gy, r - s * 0.08f, background);
}

/* Points round a heart `s` wide, from the classic heart curve, centred on (cx, cy). */
#define HEART_POINTS 40
static void heart_points(float cx, float cy, float s, float *xs, float *ys)
{
    const float k = s / 32.0f; /* the curve is 32 units wide and 29 high */
    for (int i = 0; i < HEART_POINTS; i++) {
        float t = (float)i * (2.0f * UI_PI / (float)HEART_POINTS);
        float st = sinf(t);
        float x = 16.0f * st * st * st;
        float y = 13.0f * cosf(t) - 5.0f * cosf(2.0f * t) - 2.0f * cosf(3.0f * t) - cosf(4.0f * t);
        xs[i] = cx + x * k;
        ys[i] = cy - (y + 2.5f) * k;
    }
}

void ui_icon_heart(float cx, float cy, float s, uint32_t color)
{
    float xs[HEART_POINTS], ys[HEART_POINTS];
    heart_points(cx, cy, s, xs, ys);
    /* A fan from a point inside: every ray from there meets the edge once. */
    float ox = cx, oy = cy - 2.5f * s / 32.0f; /* the curve's own centre */
    for (int i = 0; i < HEART_POINTS; i++) {
        int j = (i + 1) % HEART_POINTS;
        prim_triangle(ox, oy, color, xs[i], ys[i], color, xs[j], ys[j], color);
    }
}

void ui_icon_heart_outline(float cx, float cy, float s, float thickness, uint32_t color)
{
    /* Drawn a little inside, so the outline is as big as the filled heart. */
    float xs[HEART_POINTS], ys[HEART_POINTS];
    heart_points(cx, cy, s - thickness, xs, ys);
    for (int i = 0; i < HEART_POINTS; i++) {
        int j = (i + 1) % HEART_POINTS;
        ui_line(xs[i], ys[i], xs[j], ys[j], thickness, color);
        ui_circle(xs[i], ys[i], thickness * 0.5f, color); /* round joins */
    }
}

void ui_icon_clock(float cx, float cy, float s, uint32_t color, uint32_t background)
{
    ui_circle(cx, cy, s * 0.48f, color);
    ui_circle(cx, cy, s * 0.36f, background);
    ui_line(cx, cy + s * 0.04f, cx, cy - s * 0.24f, s * 0.10f, color);
    ui_line(cx - s * 0.03f, cy, cx + s * 0.18f, cy, s * 0.10f, color);
}

void ui_icon_rising(float cx, float cy, float s, uint32_t color)
{
    static const float heights[3] = { 0.38f, 0.62f, 0.90f };
    float w = s * 0.24f, gap = s * 0.10f;
    float x = cx - (3.0f * w + 2.0f * gap) * 0.5f, base = cy + s * 0.45f;
    for (int i = 0; i < 3; i++) {
        float h = s * heights[i];
        ui_round_rect(x + (float)i * (w + gap), base - h, w, h, w * 0.3f, color);
    }
}

void ui_icon_person(float cx, float cy, float s, uint32_t color)
{
    ui_circle(cx, cy - s * 0.22f, s * 0.22f, color);
    ui_round_rect(cx - s * 0.38f, cy + s * 0.06f, s * 0.76f, s * 0.44f, s * 0.20f, color); /* shoulders */
}

void ui_icon_disc(float cx, float cy, float s, uint32_t color, uint32_t hole)
{
    ui_circle(cx, cy, s * 0.50f, color);
    ui_circle(cx - s * 0.12f, cy - s * 0.14f, s * 0.20f, ui_with_alpha(COL_WHITE, 0x50)); /* shine */
    ui_circle(cx, cy, s * 0.15f, hole);
}

void ui_icon_check(float cx, float cy, float s, uint32_t color)
{
    float t = s * 0.18f > 1.5f ? s * 0.18f : 1.5f;
    float jx = cx - s * 0.12f, jy = cy + s * 0.28f;
    ui_line(cx - s * 0.42f, cy, jx, jy, t, color);
    ui_line(jx, jy, cx + s * 0.45f, cy - s * 0.32f, t, color);
    ui_circle(jx, jy, t * 0.5f, color);
}

void ui_icon_list(float cx, float cy, float s, uint32_t color)
{
    for (int i = 0; i < 3; i++) {
        float y = cy - s * 0.36f + (float)i * s * 0.36f;
        ui_circle(cx - s * 0.40f, y, s * 0.09f, color);
        ui_round_rect(cx - s * 0.22f, y - s * 0.08f, s * 0.70f, s * 0.16f, s * 0.08f, color);
    }
}

/* A list with a small play mark on its first line (Play next) or after its last (Add to the queue). */
void ui_icon_queue(float cx, float cy, float s, bool first, uint32_t color)
{
    float h = s * 0.16f;
    for (int i = 0; i < 3; i++) {
        float y = cy - s * 0.36f + (float)i * s * 0.36f;
        bool marked = first ? i == 0 : i == 2;
        float x = marked ? cx - s * 0.02f : cx - s * 0.50f;
        ui_round_rect(x, y - h * 0.5f, cx + s * 0.50f - x, h, h * 0.5f, color);
        if (marked) {
            float tx = cx - s * 0.50f;
            prim_triangle(tx, y - s * 0.22f, color, tx, y + s * 0.22f, color, tx + s * 0.34f, y, color);
        }
    }
}

void ui_triangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t color)
{
    prim_triangle(x0, y0, color, x1, y1, color, x2, y2, color);
}

void ui_triangle_grad(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2,
                      uint32_t c2)
{
    prim_triangle(x0, y0, c0, x1, y1, c1, x2, y2, c2);
}

void ui_quad_grad(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2, uint32_t c2,
                  float x3, float y3, uint32_t c3)
{
    prim_triangle(x0, y0, c0, x1, y1, c1, x2, y2, c2);
    prim_triangle(x0, y0, c0, x2, y2, c2, x3, y3, c3);
}

void ui_sparkle(float cx, float cy, float r, uint32_t color)
{
    float w = r * 0.24f;
    prim_triangle(cx, cy - r, color, cx + w, cy, color, cx - w, cy, color);
    prim_triangle(cx, cy + r, color, cx + w, cy, color, cx - w, cy, color);
    prim_triangle(cx - r, cy, color, cx, cy - w, color, cx, cy + w, color);
    prim_triangle(cx + r, cy, color, cx, cy - w, color, cx, cy + w, color);
}

void ui_icon_plus(float cx, float cy, float s, uint32_t color)
{
    float t = s * 0.2f > 2.0f ? s * 0.2f : 2.0f;
    ui_round_rect(cx - s * 0.5f, cy - t * 0.5f, s, t, t * 0.5f, color);
    ui_round_rect(cx - t * 0.5f, cy - s * 0.5f, t, s, t * 0.5f, color);
}

void ui_icon_minus(float cx, float cy, float s, uint32_t color)
{
    float t = s * 0.2f > 2.0f ? s * 0.2f : 2.0f;
    ui_round_rect(cx - s * 0.5f, cy - t * 0.5f, s, t, t * 0.5f, color);
}

void ui_icon_arrow(float cx, float cy, float s, bool up, uint32_t color)
{
    float d = up ? -1.0f : 1.0f;
    float t = s * 0.2f > 2.0f ? s * 0.2f : 2.0f;
    ui_rect(cx - t * 0.5f, up ? cy - s * 0.1f : cy - s * 0.5f, t, s * 0.6f, color);
    prim_triangle(cx, cy + d * s * 0.5f, color, cx - s * 0.42f, cy + d * s * 0.02f, color,
                  cx + s * 0.42f, cy + d * s * 0.02f, color);
}

void ui_icon_pencil(float cx, float cy, float s, uint32_t color)
{
    float t = s * 0.26f;
    float x0 = cx - s * 0.30f, y0 = cy + s * 0.30f; /* the point */
    float x1 = cx + s * 0.40f, y1 = cy - s * 0.40f; /* the end */
    ui_line(x0 + s * 0.12f, y0 - s * 0.12f, x1, y1, t, color);
    prim_triangle(x0 - s * 0.12f, y0 + s * 0.12f, color, x0 - s * 0.04f, y0 - s * 0.16f, color,
                  x0 + s * 0.16f, y0 + s * 0.04f, color);
}

void ui_icon_trash(float cx, float cy, float s, uint32_t color, uint32_t background)
{
    ui_round_rect(cx - s * 0.46f, cy - s * 0.36f, s * 0.92f, s * 0.14f, s * 0.05f, color);
    ui_rect(cx - s * 0.14f, cy - s * 0.48f, s * 0.28f, s * 0.14f, color);
    ui_round_rect(cx - s * 0.34f, cy - s * 0.18f, s * 0.68f, s * 0.68f, s * 0.08f, color);
    for (int i = -1; i <= 1; i++)
        ui_rect(cx + (float)i * s * 0.17f - s * 0.04f, cy - s * 0.06f, s * 0.08f, s * 0.44f, background);
}

void ui_icon_export(float cx, float cy, float s, uint32_t color)
{
    /* An open tray with an arrow rising out of it. */
    float t = s * 0.14f > 1.5f ? s * 0.14f : 1.5f;
    ui_rect(cx - s * 0.48f, cy + s * 0.36f, s * 0.96f, t, color);
    ui_rect(cx - s * 0.48f, cy + s * 0.06f, t, s * 0.36f, color);
    ui_rect(cx + s * 0.48f - t, cy + s * 0.06f, t, s * 0.36f, color);
    ui_icon_arrow(cx, cy - s * 0.08f, s * 0.7f, true, color);
}

void ui_icon_copy(float cx, float cy, float s, uint32_t color, uint32_t background)
{
    float w = s * 0.62f, h = s * 0.72f;
    ui_round_rect(cx - s * 0.48f, cy - s * 0.48f, w, h, s * 0.08f, color);
    ui_round_rect(cx - s * 0.48f + s * 0.12f, cy - s * 0.48f + s * 0.12f, w - s * 0.24f, h - s * 0.24f,
                  s * 0.04f, background);
    ui_round_rect(cx - s * 0.14f, cy - s * 0.20f, w, h, s * 0.08f, color);
}



/* A small arrow head with its tip at (x, y), pointing right (dir 1) or left (dir -1). */
static void arrow_head(float x, float y, float size, float dir, uint32_t color)
{
    prim_triangle(x, y, color, x - dir * size, y - size * 0.8f, color, x - dir * size, y + size * 0.8f, color);
}

void ui_icon_shuffle(float cx, float cy, float s, uint32_t color)
{
    float t = s * 0.11f > 1.4f ? s * 0.11f : 1.4f;
    float x0 = cx - s * 0.46f, x1 = cx + s * 0.28f;
    float y0 = cy - s * 0.28f, y1 = cy + s * 0.28f;
    ui_line(x0, y1, x1, y0, t, color);
    ui_line(x0, y0, x1, y1, t, color);
    arrow_head(cx + s * 0.50f, y0, s * 0.22f, 1.0f, color);
    arrow_head(cx + s * 0.50f, y1, s * 0.22f, 1.0f, color);
}

void ui_icon_repeat(float cx, float cy, float s, bool one, uint32_t color)
{
    float t = s * 0.11f > 1.4f ? s * 0.11f : 1.4f;
    float x0 = cx - s * 0.42f, x1 = cx + s * 0.42f;
    float y0 = cy - s * 0.26f, y1 = cy + s * 0.26f;
    ui_line(x0, y0, x1 - s * 0.14f, y0, t, color);   /* top, heading right */
    ui_line(x0, y0, x0, cy + s * 0.04f, t, color);    /* left side */
    ui_line(x1, y1, x0 + s * 0.14f, y1, t, color);   /* bottom, heading left */
    ui_line(x1, y1, x1, cy - s * 0.04f, t, color);    /* right side */
    ui_circle(x0, y0, t * 0.5f, color);
    ui_circle(x1, y1, t * 0.5f, color);
    arrow_head(x1 + s * 0.06f, y0, s * 0.20f, 1.0f, color);
    arrow_head(x0 - s * 0.06f, y1, s * 0.20f, -1.0f, color);
    if (one)
        ui_text_vcenter("1", cx, cy - s * 0.30f, s * 0.60f, TEXT_TINY, color, UI_ALIGN_CENTER, 0.0f);
}

void ui_icon_moon(float cx, float cy, float s, uint32_t color, uint32_t background)
{
    ui_circle(cx, cy, s * 0.44f, color);
    ui_circle(cx + s * 0.22f, cy - s * 0.16f, s * 0.36f, background);
}

void ui_spinner(float cx, float cy, float r, uint32_t color, unsigned frame)
{
    int head = (int)((frame / 4u) % 8u);
    for (int i = 0; i < 8; i++) {
        float angle = (float)i * (2.0f * UI_PI / 8.0f) - UI_PI / 2.0f;
        int behind = (head - i + 8) % 8;
        uint8_t alpha = (uint8_t)(255 - behind * 28);
        ui_circle(cx + cosf(angle) * r, cy + sinf(angle) * r, r * 0.24f, ui_with_alpha(color, alpha));
    }
}
