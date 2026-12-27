#include "splash.h"

#include <math.h>
#include <stdio.h>

#include "app.h"
#include "theme.h"
#include "ui.h"
#include "lang.h"

#define WAVE_STEP 16.0f

/* Water with a moving surface, from `y` down to the bottom of the screen. */
static void water(float width, float y, float height, float length, float speed, float t, uint32_t top, uint32_t bottom)
{
    float last = y + sinf(t * speed) * height;
    for (float x = 0.0f; x < width; x += WAVE_STEP) {
        float next = y + sinf((x + WAVE_STEP) / length + t * speed) * height;
        ui_quad_grad(x, last, top, x + WAVE_STEP, next, top, x + WAVE_STEP, SCREEN_H, bottom, x, SCREEN_H, bottom);
        last = next;
    }
}

static void bubbles(float width, float t, int count, float phase)
{
    for (int i = 0; i < count; i++) {
        float f = (float)i + phase;
        float speed = 16.0f + fmodf(f * 7.3f, 14.0f), r = 3.0f + fmodf(f * 3.7f, 7.0f);
        float travel = SCREEN_H + 40.0f;
        float y = SCREEN_H + 20.0f - fmodf(t * speed + f * 61.0f, travel);
        float x = fmodf(f * 83.0f, width) + sinf(t * 0.9f + f) * 6.0f;
        ui_circle(x, y, r, ui_with_alpha(COL_WHITE, 0x34));
        ui_circle(x, y, r - 1.2f, ui_with_alpha(COL_PRIMARY, 0x50));
        ui_circle(x - r * 0.32f, y - r * 0.36f, r * 0.24f, ui_with_alpha(COL_WHITE, 0xB0));
    }
}

static void backdrop(const App *app, float width, float surface, int count, float phase)
{
    float t = app->settings.animations ? (float)(app->frame % 216000u) / 60.0f : 2.0f;
    ui_rect_vgrad(0.0f, 0.0f, width, SCREEN_H, COL_HEADER_TOP, COL_HEADER_BOTTOM);
    ui_ellipse(-width * 0.2f, -150.0f, width * 1.4f, 220.0f, ui_with_alpha(COL_WHITE, 0x24)); /* the glass sheen */
    water(width, surface, 7.0f, 46.0f, 1.1f, t, ui_with_alpha(COL_WHITE, 0x2C), ui_with_alpha(COL_PRIMARY_DARK, 0x60));
    water(width, surface + 16.0f, 6.0f, 34.0f, -1.5f, t, ui_with_alpha(COL_WHITE, 0x30),
          ui_with_alpha(COL_PRIMARY_DARK, 0x90));
    bubbles(width, t, count, phase);
}

void splash_draw_top(const App *app)
{
    float e = app->anim.splash;
    ui_push(0.0f, 0.0f, e);
    backdrop(app, TOP_W, 168.0f, 12, 0.0f);
    const float cx = TOP_W * 0.5f, cy = 84.0f, r = 38.0f;
    ui_circle(cx, cy + 3.0f, r, COL_SHADOW);
    ui_circle(cx, cy, r, COL_WHITE);
    ui_circle(cx, cy, r - 2.5f, COL_PRIMARY_DARK);
    ui_circle(cx, cy, r - 4.5f, COL_PRIMARY);
    ui_ellipse(cx - r * 0.66f, cy - r * 0.84f, r * 1.32f, r * 0.76f, ui_with_alpha(COL_WHITE, 0x60));
    ui_icon_note(cx, cy + 2.0f, r, COL_WHITE);
    ui_text("Aqua Wave", cx + 1.0f, 137.0f, 1.05f, ui_with_alpha(COL_INK_DARK, 0x70), UI_ALIGN_CENTER, 0.0f);
    ui_text("Aqua Wave", cx, 135.0f, 1.05f, COL_WHITE, UI_ALIGN_CENTER, 0.0f);
    ui_pop();
}

void splash_draw_bottom(const App *app)
{
    float e = app->anim.splash;
    ui_push(0.0f, 0.0f, e);
    backdrop(app, BOTTOM_W, 150.0f, 9, 3.4f);
    const float w = 180.0f, h = 12.0f, x = (BOTTOM_W - w) * 0.5f, y = 100.0f;
    const Library *lib = &app->library;
    char text[192];
    snprintf(text, sizeof text, "%s", T("Getting ready..."));
    if (lib->state == LIBRARY_READY)
        snprintf(text, sizeof text, TN("%d song", "%d songs", lib->count), lib->count);
    else if (lib->scanning)
        snprintf(text, sizeof text, T("Looking for songs... %d"), library_scan_found(lib));
    ui_text_vcenter(text, BOTTOM_W * 0.5f + 1.0f, y - 25.0f, 18.0f, TEXT_BODY, ui_with_alpha(COL_INK_DARK, 0x70),
                    UI_ALIGN_CENTER, 0.0f);
    ui_text_vcenter(text, BOTTOM_W * 0.5f, y - 26.0f, 18.0f, TEXT_BODY, COL_WHITE, UI_ALIGN_CENTER, 0.0f);
    ui_round_rect(x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, h * 0.5f + 2.0f, ui_with_alpha(COL_WHITE, 0xC0));
    ui_round_rect(x, y, w, h, h * 0.5f, COL_PRIMARY_DARK);
    float fill = h + (w - h) * app->anim.splash_progress;
    ui_round_rect_vgrad(x, y, fill, h, h * 0.5f, COL_WHITE, COL_PRIMARY_LIGHT);
    ui_gloss(x, y, fill, h, h * 0.5f);
    ui_pop();
}
