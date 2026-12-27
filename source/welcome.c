#include "welcome.h"

#include <math.h>
#include <stdio.h>

#include "net.h"
#include "theme.h"
#include "ui.h"
#include "lang.h"

static float ease_out(float t)
{
    if (t <= 0.0f)
        return 0.0f;
    if (t >= 1.0f)
        return 1.0f;
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

/* ---- Layout ---------------------------------------------------------------------------------- */

#define ACCENT_COLUMNS 4

int welcome_choice_count(WelcomeStep step)
{
    switch (step) {
    case WELCOME_THEME:  return 2;
    case WELCOME_ACCENT: return theme_accent_count();
    case WELCOME_LYRICS: return 2;
    default:             return 0;
    }
}

UiRect welcome_choice_rect(WelcomeStep step, int choice)
{
    switch (step) {
    case WELCOME_THEME:
        return (UiRect){ choice == 0 ? 22.0f : 166.0f, 46.0f, 132.0f, 140.0f };
    case WELCOME_ACCENT: {
        int rows = (theme_accent_count() + ACCENT_COLUMNS - 1) / ACCENT_COLUMNS;
        float top = rows > 1 ? 52.0f : 84.0f;
        return (UiRect){ 20.0f + (float)(choice % ACCENT_COLUMNS) * 70.0f, top + (float)(choice / ACCENT_COLUMNS) * 66.0f,
                         70.0f, 62.0f };
    }
    case WELCOME_LYRICS:
        return (UiRect){ 16.0f, choice == 0 ? 100.0f : 144.0f, 288.0f, 38.0f };
    default:
        return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    }
}

int welcome_hit(const App *app, float x, float y)
{
    WelcomeStep step = (WelcomeStep)app->welcome_step;
    if (ui_rect_contains(WELCOME_NEXT_RECT, x, y))
        return WELCOME_HIT_NEXT;
    if (step > WELCOME_HELLO && ui_rect_contains(WELCOME_BACK_RECT, x, y))
        return WELCOME_HIT_BACK;
    if (step < WELCOME_DONE && ui_rect_contains(WELCOME_SKIP_RECT, x, y))
        return WELCOME_HIT_SKIP;
    for (int i = 0; i < welcome_choice_count(step); i++) {
        if (ui_rect_contains(welcome_choice_rect(step, i), x, y))
            return i;
    }
    return WELCOME_HIT_NONE;
}

bool welcome_lyrics_possible(void)
{
    return net_https_available() && net_wifi_connected();
}

/* ---- Shared pieces ---------------------------------------------------------------------------- */

static void focus_ring(UiRect r, float radius)
{
    ui_round_rect(r.x - 3.0f, r.y - 3.0f, r.w + 6.0f, r.h + 6.0f, radius + 3.0f, COL_FOCUS);
    ui_round_rect(r.x - 1.0f, r.y - 1.0f, r.w + 2.0f, r.h + 2.0f, radius + 1.0f, COL_PANEL_TOP);
}

static void nav_button(const App *app, UiRect r, int hit, const char *label, const char *key, bool primary)
{
    float dy = ui_button(r, primary ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, app->welcome_pressed == hit, true);
    float bw = ui_key_badge_width(key);
    float total = bw + 6.0f + ui_text_width(label, TEXT_SMALL);
    float bx = r.x + (r.w - total) * 0.5f;
    ui_key_badge(key, bx, r.y + r.h * 0.5f + dy);
    ui_text_vcenter(label, bx + bw + 6.0f, r.y + dy, r.h, TEXT_SMALL, primary ? COL_TEXT_ON_PRIMARY : COL_TEXT,
                    UI_ALIGN_LEFT, 0.0f);
}

/* A round logo: the accent's glossy disc with a note. */
static void logo(float cx, float cy, float r)
{
    ui_circle(cx, cy + r * 0.08f, r, COL_SHADOW);
    ui_circle(cx, cy, r, COL_PRIMARY_DARK);
    ui_circle(cx, cy, r * 0.93f, COL_PRIMARY);
    ui_ellipse(cx - r * 0.7f, cy - r * 0.86f, r * 1.4f, r * 0.8f, ui_with_alpha(COL_WHITE, 0x60));
    ui_icon_note(cx, cy + r * 0.06f, r * 1.05f, COL_WHITE);
}

static void check_badge(float cx, float cy, float r)
{
    ui_circle(cx, cy, r + 1.5f, COL_PANEL_TOP);
    ui_circle(cx, cy, r, COL_PRIMARY);
    ui_icon_check(cx, cy + 0.5f, r * 1.2f, COL_TEXT_ON_PRIMARY);
}

/* ---- Lower screen pages ----------------------------------------------------------------------- */

static void page_hello(const App *app)
{
    (void)app;
    ui_panel(8.0f, 34.0f, 304.0f, 160.0f, 12.0f);
    ui_text("Let's get you set up", BOTTOM_W * 0.5f, 46.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    ui_text_wrapped("A few quick choices, about a minute. You can change all of them later in Settings (SELECT).",
                    BOTTOM_W * 0.5f, 72.0f, TEXT_SMALL, COL_TEXT_MUTED, 270.0f, 3, UI_ALIGN_CENTER);
    static const char *const topics[] = { "Look", "Colour", "Lyrics", "Buttons", "Adding songs" };
    const int count = (int)(sizeof topics / sizeof topics[0]);
    float widths = 0.0f;
    for (int i = 0; i < count; i++)
        widths += ui_chip_width(topics[i]) + (i ? 5.0f : 0.0f);
    float x = (BOTTOM_W - widths) * 0.5f;
    for (int i = 0; i < count; i++)
        x += ui_chip(topics[i], x, 128.0f, COL_CHIP_BG, COL_PRIMARY_INK) + 5.0f;
    ui_text("Press A to start", BOTTOM_W * 0.5f, 160.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
}

/* A tiny picture of the app in one theme. */
static void theme_preview(float x, float y, float w, float h, bool dark, uint32_t accent)
{
    uint32_t bg = dark ? UI_RGBA(0x0F, 0x22, 0x30, 0xFF) : UI_RGBA(0xE4, 0xF4, 0xFB, 0xFF);
    uint32_t row = dark ? UI_RGBA(0x1D, 0x38, 0x4A, 0xFF) : UI_RGBA(0xFF, 0xFF, 0xFF, 0xFF);
    uint32_t ink = dark ? UI_RGBA(0x9F, 0xBC, 0xCC, 0xFF) : UI_RGBA(0x8A, 0xA4, 0xB2, 0xFF);
    ui_round_rect(x, y, w, h, 6.0f, bg);
    ui_round_rect(x, y, w, 14.0f, 6.0f, accent);
    ui_rect(x, y + 8.0f, w, 6.0f, accent);
    for (int i = 0; i < 3; i++) {
        float ry = y + 20.0f + (float)i * 17.0f;
        ui_round_rect(x + 6.0f, ry, w - 12.0f, 13.0f, 4.0f, i == 0 ? theme_mix(row, accent, 0.25f) : row);
        ui_circle(x + 13.0f, ry + 6.5f, 3.5f, accent);
        ui_round_rect(x + 21.0f, ry + 4.5f, (w - 40.0f) * (i == 1 ? 0.6f : 0.8f), 4.0f, 2.0f, ink);
    }
}

static void page_theme(const App *app)
{
    uint32_t accent = theme_accent_swatch(app->settings.accent);
    static const char *const names[2] = { "Light", "Dark" };
    for (int i = 0; i < 2; i++) {
        UiRect r = welcome_choice_rect(WELCOME_THEME, i);
        bool chosen = app->welcome_choice == i;
        if (chosen)
            focus_ring(r, 12.0f);
        ui_panel(r.x, r.y, r.w, r.h, 12.0f);
        theme_preview(r.x + 10.0f, r.y + 10.0f, r.w - 20.0f, 82.0f, i == 1, accent);
        if (i == 0)
            ui_circle(r.x + 30.0f, r.y + 116.0f, 6.0f, UI_RGBA(0xFF, 0xB8, 0x2E, 0xFF));
        else
            ui_icon_moon(r.x + 30.0f, r.y + 116.0f, 14.0f, COL_ICON, COL_PANEL_TOP);
        ui_text_vcenter(names[i], r.x + 44.0f, r.y + 104.0f, 24.0f, TEXT_BODY, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
        if (chosen)
            check_badge(r.x + r.w - 20.0f, r.y + 116.0f, 8.0f);
    }
}

static void page_accent(const App *app)
{
    ui_panel(8.0f, 34.0f, 304.0f, 160.0f, 12.0f);
    for (int i = 0; i < theme_accent_count(); i++) {
        UiRect r = welcome_choice_rect(WELCOME_ACCENT, i);
        float cx = r.x + r.w * 0.5f;
        float cy = r.y + 22.0f;
        const float rad = 17.0f;
        bool chosen = i == app->welcome_choice;
        if (chosen) {
            ui_circle(cx, cy, rad + 5.0f, COL_FOCUS);
            ui_circle(cx, cy, rad + 3.0f, COL_PANEL_TOP);
        } else {
            ui_circle(cx, cy + 1.5f, rad, COL_SHADOW);
        }
        ui_circle(cx, cy, rad, theme_accent_swatch(i));
        ui_ellipse(cx - rad * 0.6f, cy - rad * 0.88f, rad * 1.2f, rad * 0.62f, ui_with_alpha(COL_WHITE, 0x70));
        if (chosen)
            ui_icon_check(cx, cy + 1.0f, 15.0f, COL_WHITE);
        ui_text(theme_accent_name(i), cx, r.y + 44.0f, TEXT_TINY, chosen ? COL_TEXT : COL_TEXT_MUTED, UI_ALIGN_CENTER,
                r.w);
    }
}

static void radio_option(const App *app, int index, const char *title, const char *detail, bool enabled)
{
    UiRect r = welcome_choice_rect(WELCOME_LYRICS, index);
    bool chosen = app->welcome_choice == index;
    if (chosen)
        focus_ring(r, 10.0f);
    ui_round_rect_vgrad(r.x, r.y, r.w, r.h, 10.0f, chosen ? COL_FOCUS_SOFT : COL_PANEL_TOP,
                        chosen ? COL_FOCUS_SOFT : COL_PANEL_BOTTOM);
    float cx = r.x + 18.0f, cy = r.y + r.h * 0.5f;
    ui_circle(cx, cy, 8.0f, enabled ? COL_PRIMARY : COL_DISABLED_EDGE);
    ui_circle(cx, cy, 6.0f, COL_PANEL_TOP);
    if (chosen)
        ui_circle(cx, cy, 4.0f, COL_PRIMARY);
    uint32_t ink = enabled ? COL_TEXT : COL_TEXT_MUTED;
    ui_text(title, r.x + 34.0f, r.y + 4.0f, TEXT_SMALL, ink, UI_ALIGN_LEFT, r.w - 44.0f);
    ui_text(detail, r.x + 34.0f, r.y + 20.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, r.w - 44.0f);
}

static void page_lyrics(const App *app)
{
    ui_panel(8.0f, 34.0f, 304.0f, 160.0f, 12.0f);
    ui_text_wrapped("Lyrics show on the upper screen and can follow the song line by line, or word by word. "
                    "The 3DS can look them up online (LRCLIB, free) for songs that have none.",
                    20.0f, 42.0f, TEXT_SMALL, COL_TEXT, 280.0f, 4, UI_ALIGN_LEFT);
    bool online = net_https_available();
    bool wifi = online && net_wifi_connected();
    radio_option(app, 0, "Yes, download lyrics",
                 !online ? "This copy of the app can't go online" :
                 !wifi   ? "Connect to Wi-Fi first (System Settings)" : "In the background, while you listen",
                 wifi);
    radio_option(app, 1, "Not now", "Settings > Music > Lyrics does it any time", true);
}

static void page_buttons(const App *app)
{
    (void)app;
    typedef struct { const char *keys[2]; const char *label; } Row;
    const bool title = updater_is_title();
    const Row rows[] = {
        { { "A", NULL }, "Open or play; hold for options" },
        { { "B", NULL }, "Back one level" },
        { { "X", NULL }, "Play or pause" },
        { { "Y", NULL }, "Now Playing, or back to the library" },
        { { "L", "R" }, "Previous or next song" },
        { { "ZL", "ZR" }, "Jump back or forward in the song" },
        { { "SELECT", NULL }, "Settings" },
        { { title ? "HOME" : "START", NULL }, title ? "Go to the HOME Menu" : "Exit the app" },
    };
    ui_panel(8.0f, 34.0f, 304.0f, 160.0f, 12.0f);
    float y = 47.0f;
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++, y += 16.5f) {
        float bx = 20.0f;
        for (int k = 0; k < 2 && rows[i].keys[k]; k++)
            bx += ui_key_badge(rows[i].keys[k], bx, y) + 3.0f;
        ui_text_vcenter(rows[i].label, 84.0f, y - 8.0f, 16.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 220.0f);
    }
    ui_text("Touch: tap, swipe, or hold a row for options.", BOTTOM_W * 0.5f, y - 4.0f, TEXT_TINY, COL_TEXT_MUTED,
            UI_ALIGN_CENTER, 280.0f);
}

static void page_computer(const App *app)
{
    (void)app;
    static const char *const steps[] = {
        "Put the 3DS and the computer on the same Wi-Fi network.",
        "On the 3DS: SELECT > Computer. An address and a code appear.",
        "Type the address in the computer's web browser, then the code.",
    };
    ui_panel(8.0f, 34.0f, 304.0f, 160.0f, 12.0f);
    float y = 44.0f;
    for (int i = 0; i < 3; i++, y += 38.0f) {
        char number[4];
        snprintf(number, sizeof number, "%d", i + 1);
        ui_circle(30.0f, y + 12.0f, 10.0f, COL_PRIMARY);
        ui_text_vcenter(number, 30.0f, y + 2.0f, 20.0f, TEXT_SMALL, COL_TEXT_ON_PRIMARY, UI_ALIGN_CENTER, 0.0f);
        ui_text_wrapped(steps[i], 48.0f, y, TEXT_SMALL, COL_TEXT, 252.0f, 2, UI_ALIGN_LEFT);
    }
    ui_text_wrapped("Then add songs, folders, cover art and lyrics, or tidy up. Copying songs into the Music folder "
                    "on the SD card works too.",
                    20.0f, y - 2.0f, TEXT_TINY, COL_TEXT_MUTED, 280.0f, 2, UI_ALIGN_LEFT);
}

static void page_done(const App *app)
{
    ui_panel(8.0f, 34.0f, 304.0f, 160.0f, 12.0f);
    ui_circle(BOTTOM_W * 0.5f, 72.0f, 22.0f, COL_SUCCESS);
    ui_icon_check(BOTTOM_W * 0.5f, 73.0f, 26.0f, COL_WHITE);
    ui_text("All set!", BOTTOM_W * 0.5f, 100.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    const Library *lib = &app->library;
    char line[192];
    if (lib->scanning)
        snprintf(line, sizeof line, T("Looking for songs... %d found so far."), library_scan_found(lib));
    else if (lib->state == LIBRARY_READY && lib->count > 0)
        snprintf(line, sizeof line, TN("%d song ready to play.", "%d songs ready to play.", lib->count), lib->count);
    else
        snprintf(line, sizeof line, T("No songs yet: add some from a computer, or put them in the Music folder."));
    ui_text_wrapped(line, BOTTOM_W * 0.5f, 126.0f, TEXT_SMALL, COL_TEXT, 270.0f, 2, UI_ALIGN_CENTER);
    if (app->welcome_lyrics)
        ui_text("Lyrics will download in the background.", BOTTOM_W * 0.5f, 160.0f, TEXT_TINY, COL_TEXT_MUTED,
                UI_ALIGN_CENTER, 280.0f);
    else
        ui_text("Help (Settings) shows the buttons again.", BOTTOM_W * 0.5f, 160.0f, TEXT_TINY, COL_TEXT_MUTED,
                UI_ALIGN_CENTER, 280.0f);
    ui_text("Settings > Help & about > Welcome shows this tour again.", BOTTOM_W * 0.5f, 174.0f, TEXT_TINY, COL_TEXT_MUTED,
            UI_ALIGN_CENTER, 280.0f);
}

void welcome_draw_bottom(const App *app)
{
    WelcomeStep step = (WelcomeStep)app->welcome_step;
    float e = ease_out(app->anim.welcome);
    ui_push(0.0f, 0.0f, e);
    ui_rect(0.0f, 0.0f, BOTTOM_W, SCREEN_H, COL_BG_BOTTOM);
    ui_ellipse(-60.0f, 150.0f, 440.0f, 140.0f, COL_DECOR_SOFT);

    /* The top strip: where you are, and Skip. */
    char where[64];
    snprintf(where, sizeof where, T("Welcome  %d / %d"), (int)step + 1, (int)WELCOME_COUNT);
    ui_text_vcenter(where, 12.0f, 4.0f, 24.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 0.0f);
    if (step < WELCOME_DONE) {
        UiRect s = WELCOME_SKIP_RECT;
        bool pressed = app->welcome_pressed == WELCOME_HIT_SKIP;
        if (pressed)
            ui_round_rect(s.x, s.y, s.w, s.h, 8.0f, COL_PRESSED_ROW);
        float bw = ui_key_badge_width("START");
        float total = bw + 4.0f + ui_text_width("Skip", TEXT_SMALL);
        float bx = s.x + s.w - total - 4.0f;
        ui_key_badge("START", bx, s.y + s.h * 0.5f);
        ui_text_vcenter("Skip", bx + bw + 4.0f, s.y, s.h, TEXT_SMALL, COL_PRIMARY_INK, UI_ALIGN_LEFT, 0.0f);
    }

    /* The page slides in from the side it was reached from. */
    float t = ease_out(app->anim.welcome_turn);
    ui_push((1.0f - t) * 36.0f * (float)app->welcome_dir, 0.0f, t);
    switch (step) {
    case WELCOME_HELLO:    page_hello(app); break;
    case WELCOME_THEME:    page_theme(app); break;
    case WELCOME_ACCENT:   page_accent(app); break;
    case WELCOME_LYRICS:   page_lyrics(app); break;
    case WELCOME_BUTTONS:  page_buttons(app); break;
    case WELCOME_COMPUTER: page_computer(app); break;
    default:               page_done(app); break;
    }
    ui_pop();

    /* Progress dots between the buttons. */
    const float gap = 9.0f;
    float x0 = BOTTOM_W * 0.5f - gap * (float)(WELCOME_COUNT - 1) * 0.5f;
    for (int i = 0; i < WELCOME_COUNT; i++) {
        bool here = i == (int)step;
        ui_circle(x0 + gap * (float)i, 217.0f, here ? 3.5f : 2.5f,
                  here ? COL_PRIMARY : (i < (int)step ? COL_PRIMARY_LIGHT : COL_DIVIDER));
    }

    if (step > WELCOME_HELLO)
        nav_button(app, WELCOME_BACK_RECT, WELCOME_HIT_BACK, "Back", "B", false);
    const char *next = step == WELCOME_HELLO ? "Let's go" : step == WELCOME_DONE ? "Start" : "Next";
    nav_button(app, WELCOME_NEXT_RECT, WELCOME_HIT_NEXT, next, "A", true);
    ui_pop();
}

/* ---- Upper screen ----------------------------------------------------------------------------- */

static void art_theme(float cx, float cy, const App *app)
{
    uint32_t accent = theme_accent_swatch(app->settings.accent);
    bool dark = app->settings.theme == THEME_DARK;
    /* The chosen look in front. */
    float bx = dark ? cx - 58.0f : cx + 58.0f, fx = dark ? cx + 30.0f : cx - 30.0f;
    ui_round_rect(bx - 56.0f + 3.0f, cy - 40.0f + 4.0f, 112.0f, 80.0f, 8.0f, COL_SHADOW);
    theme_preview(bx - 56.0f, cy - 40.0f, 112.0f, 80.0f, !dark, accent);
    ui_round_rect(fx - 66.0f + 3.0f, cy - 46.0f + 5.0f, 132.0f, 92.0f, 9.0f, COL_SHADOW);
    theme_preview(fx - 66.0f, cy - 46.0f, 132.0f, 92.0f, dark, accent);
}

static void art_accent(float cx, float cy, const App *app)
{
    int n = theme_accent_count();
    for (int i = 0; i < n; i++) {
        float a = (float)i / (float)n * 6.2831853f - 1.5707963f;
        float x = cx + cosf(a) * 62.0f, y = cy + sinf(a) * 46.0f;
        ui_circle(x, y + 1.5f, 9.0f, COL_SHADOW);
        ui_circle(x, y, 9.0f, theme_accent_swatch(i));
    }
    float r = 30.0f;
    uint32_t c = theme_accent_swatch(app->settings.accent);
    ui_sprite(UI_SPRITE_GLOW, cx, cy, 130.0f, 130.0f, 0.0f, ui_with_alpha(c, 0x90), 1.0f);
    ui_circle(cx, cy + 2.0f, r, COL_SHADOW);
    ui_circle(cx, cy, r, c);
    ui_ellipse(cx - r * 0.65f, cy - r * 0.9f, r * 1.3f, r * 0.7f, ui_with_alpha(COL_WHITE, 0x70));
}

static void art_lyrics(float cx, float cy, const App *app)
{
    const float scale = 0.62f;
    ui_text("Turn the music up,", cx, cy - 46.0f, scale, COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
    /* The middle line lights up word by word. */
    const char *line = "sing along with every word";
    float w = ui_text_width(line, scale * 1.15f);
    float x = cx - w * 0.5f;
    float sweep = app_animations(app) ? fmodf((float)app->frame * 0.008f, 1.3f) : 0.62f;
    ui_text(line, cx, cy - 14.0f, scale * 1.15f, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    float lit = fminf(sweep, 1.0f) * w;
    ui_round_rect(x, cy + 14.0f, w, 4.0f, 2.0f, COL_DIVIDER);
    ui_round_rect(x, cy + 14.0f, lit, 4.0f, 2.0f, COL_PRIMARY);
    ui_text("all night long.", cx, cy + 26.0f, scale, COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
}

static void face_button(float x, float y, const char *label)
{
    ui_circle(x, y + 2.0f, 14.0f, COL_SHADOW);
    ui_circle(x, y, 14.0f, COL_PANEL_EDGE);
    ui_circle(x, y, 12.5f, COL_PANEL_TOP);
    ui_text_vcenter(label, x, y - 10.0f, 20.0f, TEXT_BODY, COL_PRIMARY_INK, UI_ALIGN_CENTER, 0.0f);
}

static void art_buttons(float cx, float cy)
{
    /* Shoulder buttons, a direction pad and four face buttons: a generic handheld, no particular one. */
    ui_round_rect(cx - 150.0f, cy - 62.0f, 70.0f, 16.0f, 8.0f, COL_PANEL_EDGE);
    ui_text_vcenter("L", cx - 115.0f, cy - 62.0f, 16.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    ui_round_rect(cx + 80.0f, cy - 62.0f, 70.0f, 16.0f, 8.0f, COL_PANEL_EDGE);
    ui_text_vcenter("R", cx + 115.0f, cy - 62.0f, 16.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    float px = cx - 90.0f, py = cy + 8.0f;
    ui_round_rect(px - 11.0f, py - 34.0f, 22.0f, 68.0f, 5.0f, COL_SHADOW);
    ui_round_rect(px - 34.0f, py - 11.0f, 68.0f, 22.0f, 5.0f, COL_SHADOW);
    ui_round_rect(px - 10.0f, py - 33.0f, 20.0f, 66.0f, 5.0f, COL_ICON);
    ui_round_rect(px - 33.0f, py - 10.0f, 66.0f, 20.0f, 5.0f, COL_ICON);
    float fx = cx + 90.0f, fy = cy + 8.0f;
    face_button(fx, fy - 26.0f, "X");
    face_button(fx - 26.0f, fy, "Y");
    face_button(fx + 26.0f, fy, "A");
    face_button(fx, fy + 26.0f, "B");
}

static void art_computer(float cx, float cy, const App *app)
{
    /* A laptop, and songs travelling over Wi-Fi to a handheld. */
    float lx = cx - 70.0f;
    ui_round_rect(lx - 62.0f, cy - 50.0f, 124.0f, 80.0f, 7.0f, COL_INK_DARK);
    ui_round_rect(lx - 56.0f, cy - 44.0f, 112.0f, 68.0f, 4.0f, COL_BG_TOP_HIGH);
    ui_rect(lx - 56.0f, cy - 44.0f, 112.0f, 11.0f, COL_PRIMARY);
    for (int i = 0; i < 3; i++) {
        float ry = cy - 28.0f + (float)i * 16.0f;
        ui_round_rect(lx - 50.0f, ry, 100.0f, 12.0f, 3.0f, COL_PANEL_TOP);
        ui_circle(lx - 43.0f, ry + 6.0f, 3.0f, COL_PRIMARY);
        ui_round_rect(lx - 36.0f, ry + 4.0f, 52.0f - (float)i * 8.0f, 4.0f, 2.0f, COL_DIVIDER);
    }
    ui_triangle(lx - 76.0f, cy + 40.0f, lx + 76.0f, cy + 40.0f, lx + 62.0f, cy + 30.0f, COL_PANEL_EDGE);
    ui_triangle(lx - 76.0f, cy + 40.0f, lx + 62.0f, cy + 30.0f, lx - 62.0f, cy + 30.0f, COL_PANEL_EDGE);
    /* The handheld: two screens on a hinge. */
    float hx = cx + 110.0f;
    ui_round_rect(hx - 30.0f, cy - 46.0f, 60.0f, 40.0f, 6.0f, COL_INK_DARK);
    ui_round_rect(hx - 25.0f, cy - 41.0f, 50.0f, 30.0f, 3.0f, COL_PRIMARY_LIGHT);
    ui_round_rect(hx - 30.0f, cy - 4.0f, 60.0f, 42.0f, 6.0f, COL_PANEL_EDGE);
    ui_round_rect(hx - 18.0f, cy + 1.0f, 36.0f, 27.0f, 3.0f, COL_BG_TOP_HIGH);
    /* Notes on their way. */
    float t = app_animations(app) ? fmodf((float)app->frame * 0.012f, 1.0f) : 0.5f;
    for (int i = 0; i < 3; i++) {
        float p = fmodf(t + (float)i / 3.0f, 1.0f);
        float x = lx + 66.0f + p * (hx - 36.0f - lx - 66.0f);
        float y = cy - 12.0f - sinf(p * 3.14159f) * 18.0f;
        float a = sinf(p * 3.14159f);
        ui_icon_note(x, y, 14.0f, ui_with_alpha(COL_PRIMARY, (uint8_t)(255.0f * a)));
    }
}

static void art_done(float cx, float cy, const App *app)
{
    ui_sprite(UI_SPRITE_GLOW, cx, cy, 170.0f, 170.0f, 0.0f, ui_with_alpha(COL_SUCCESS, 0x80), 1.0f);
    ui_circle(cx, cy + 3.0f, 38.0f, COL_SHADOW);
    ui_circle(cx, cy, 38.0f, COL_SUCCESS);
    ui_ellipse(cx - 26.0f, cy - 34.0f, 52.0f, 26.0f, ui_with_alpha(COL_WHITE, 0x50));
    ui_icon_check(cx, cy + 2.0f, 44.0f, COL_WHITE);
    float spin = app_animations(app) ? (float)app->frame * 0.02f : 0.0f;
    for (int i = 0; i < 5; i++) {
        float a = spin + (float)i * 1.2566f;
        ui_sparkle(cx + cosf(a) * 62.0f, cy + sinf(a) * 48.0f, 4.0f + 2.0f * (float)(i % 2),
                   ui_with_alpha(COL_PRIMARY, 0xD0));
    }
}

void welcome_draw_top(const App *app)
{
    static const char *const titles[WELCOME_COUNT] = {
        "Welcome to Aqua Wave!", "Light or dark?", "Pick a colour", "Lyrics", "The buttons", "Songs from a computer",
        "You're all set",
    };
    static const char *const lines[WELCOME_COUNT] = {
        "Your music, on both screens. Let's make it yours.",
        "Choose the look you like. It changes right away.",
        "Used for highlights, buttons and the music bar.",
        "Sing along: lyrics can follow the song as it plays.",
        "Everything works with the buttons or the stylus.",
        "Add and organise songs from a web browser, over Wi-Fi.",
        "Enjoy your music!",
    };
    WelcomeStep step = (WelcomeStep)app->welcome_step;
    float e = ease_out(app->anim.welcome);
    ui_push(0.0f, 0.0f, e);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, COL_BG_TOP_HIGH, COL_BG_TOP_LOW);
    float drift = app_animations(app) ? sinf((float)app->frame * 0.006f) * 14.0f : 0.0f;
    ui_ellipse(-80.0f + drift, 176.0f, 560.0f, 150.0f, COL_DECOR_SOFT);
    ui_ellipse(-40.0f - drift * 1.6f, 196.0f, 300.0f, 110.0f, COL_DECOR_TINT);
    /* A few bubbles rising slowly. */
    for (int i = 0; i < 7; i++) {
        float speed = 0.15f + 0.05f * (float)(i % 3);
        float t = app_animations(app) ? (float)app->frame * speed : 40.0f * (float)i;
        float y = SCREEN_H + 30.0f - fmodf(t + (float)i * 53.0f, SCREEN_H + 60.0f);
        float x = 30.0f + (float)i * 57.0f + sinf(t * 0.02f + (float)i) * 8.0f;
        float size = 14.0f + (float)((i * 7) % 4) * 6.0f;
        ui_sprite(UI_SPRITE_BUBBLE, x, y, size, size, 0.0f, ui_with_alpha(COL_WHITE, 0x90), 0.0f);
    }

    float t = ease_out(app->anim.welcome_turn);
    ui_push((1.0f - t) * 30.0f * (float)app->welcome_dir, 0.0f, t);
    const float cx = TOP_W * 0.5f, cy = 88.0f;
    switch (step) {
    case WELCOME_HELLO:
        ui_sprite(UI_SPRITE_GLOW, cx, cy, 190.0f, 190.0f, 0.0f, ui_with_alpha(COL_PRIMARY_LIGHT, 0xA0), 1.0f);
        logo(cx, cy, 44.0f);
        break;
    case WELCOME_THEME:    art_theme(cx, cy, app); break;
    case WELCOME_ACCENT:   art_accent(cx, cy, app); break;
    case WELCOME_LYRICS:   art_lyrics(cx, cy, app); break;
    case WELCOME_BUTTONS:  art_buttons(cx, cy); break;
    case WELCOME_COMPUTER: art_computer(cx, cy, app); break;
    default:               art_done(cx, cy, app); break;
    }
    ui_text(titles[step], cx, 158.0f, 0.82f, COL_TEXT, UI_ALIGN_CENTER, 380.0f);
    ui_text_wrapped(lines[step], cx, 192.0f, TEXT_BODY, COL_TEXT_MUTED, 360.0f, 2, UI_ALIGN_CENTER);
    ui_pop();
    ui_pop();
}
