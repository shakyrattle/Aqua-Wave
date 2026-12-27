/*
 * Aqua Wave — entry point.
 *
 * Sets up the graphics and system services, then runs the frame loop:
 * read input, update the app, draw both screens.
 */

#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>

#include "app.h"
#include "audio.h"
#include "screens.h"
#include "theme.h"
#include "ui.h"

#define BATTERY_POLL_FRAMES 120
#define LID_POLL_FRAMES     10
#define IDLE_SCREEN_OFF_MS  30000   /* Settings > Battery saving > Idle screen off */
/* Shapes drawn per frame, both screens together: the visualizers draw many small ones. */
#define VISUALIZER_MAX_OBJECTS (C2D_DEFAULT_MAX_OBJECTS * 3) /* with 3D on, the upper screen counts twice */

/*
 * Lid-closed playback: while music plays the console is kept awake and the
 * screens are switched off when the lid closes; otherwise it sleeps as usual.
 */
typedef struct {
    bool have_lcd;
    bool lid_closed;
    bool backlight_off;
    bool sleep_blocked;
    /* Battery saving */
    bool can_dim;             /* the backlight level could be read, so it can be put back */
    u32  bright[2];           /* the system's levels (raw) for the upper and lower screen */
    bool dimmed;
    bool bottom_off;          /* the lower screen went dark after a while without input */
    bool swallow_touch;       /* the touch that woke it isn't a tap */
    u64  last_input_ms;
    bool resumed;       /* just back from the Home Menu or sleep */
} Power;

/*
 * The screen-light service (gsp::Lcd) and the battery one (mcu::HWC) are shared with the system: mcu::HWC takes a single
 * connection at a time, and whoever comes next waits for it. Kept open, they can make the HOME Menu wait for this app
 * while this app waits for it, which freezes the console. So: connect, use, disconnect.
 */
static bool lcd_begin(void)
{
    return R_SUCCEEDED(gspLcdInit());
}

static void light_bottom(bool on)
{
    if (!lcd_begin())
        return;
    if (on)
        GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM);
    else
        GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM);
    gspLcdExit();
}

static void light_all(bool on)
{
    if (!lcd_begin())
        return;
    if (on)
        GSPLCD_PowerOnAllBacklights();
    else
        GSPLCD_PowerOffAllBacklights();
    gspLcdExit();
}

static const u32 k_lcd_screens[2] = { GSPLCD_SCREEN_TOP, GSPLCD_SCREEN_BOTTOM };

/* Reads the screens' brightness as the system set it (New 3DS family; old models can't report it). */
static void read_brightness(Power *power)
{
    power->can_dim = power->have_lcd = lcd_begin();
    if (!power->have_lcd)
        return;
    for (int i = 0; i < 2 && power->can_dim; i++)
        if (R_FAILED(GSPLCD_GetBrightness(k_lcd_screens[i], &power->bright[i])) || power->bright[i] == 0)
            power->can_dim = false;
    gspLcdExit();
}

/* Half the system's brightness, never so dark the screen can't be read. */
static void set_dimmed(Power *power, bool dim)
{
    if (!power->can_dim || dim == power->dimmed || !lcd_begin())
        return;
    for (int i = 0; i < 2; i++) {
        u32 level = power->bright[i];
        if (dim) {
            level /= 2;
            if (level < 16)
                level = power->bright[i] < 16 ? power->bright[i] : 16;
        }
        GSPLCD_SetBrightnessRaw(k_lcd_screens[i], level);
    }
    gspLcdExit();
    power->dimmed = dim;
}

/* Leaving for the Home Menu or sleep: give the system its brightness back, and read it again on return. */
static void apt_hook(APT_HookType hook, void *param)
{
    Power *power = param;
    switch (hook) {
    case APTHOOK_ONSUSPEND:
    case APTHOOK_ONSLEEP:
    case APTHOOK_ONEXIT:
        set_dimmed(power, false);
        if (power->bottom_off)
            light_bottom(true);
        power->bottom_off = false;
        break;
    case APTHOOK_ONRESTORE:
    case APTHOOK_ONWAKEUP:
        if (!power->dimmed)
            read_brightness(power); /* the user may have changed it meanwhile */
        power->last_input_ms = osGetTime();
        power->resumed = true;
        break;
    default:
        break;
    }
}

/*
 * Battery saving: dimmed screens, and the lower screen's light off after a
 * while without input while music plays. Any button or touch lights it again
 * (the touch that does it isn't passed on as a tap).
 */
static void update_battery_saving(Power *power, const App *app, AppInput *input)
{
    set_dimmed(power, app->settings.dim && !power->backlight_off);

    bool active = input->down != 0 || input->touching;
    if (active)
        power->last_input_ms = input->now_ms;
    if (power->bottom_off && active) {
        light_bottom(true);
        power->bottom_off = false;
        power->swallow_touch = input->touching;
        input->down = 0;
        input->held &= ~KEY_TOUCH;
        input->touching = false;
    }
    if (power->swallow_touch) {
        if (input->touching) {
            input->held &= ~KEY_TOUCH;
            input->touching = false;
        } else {
            power->swallow_touch = false;
        }
    }

    bool idle = input->now_ms - power->last_input_ms >= IDLE_SCREEN_OFF_MS;
    bool want_off = power->have_lcd && app->settings.screen_off && app_is_playing(app) && idle &&
                    !power->backlight_off;
    if (want_off && !power->bottom_off) {
        light_bottom(false);
        power->bottom_off = true;
    } else if (!want_off && power->bottom_off && !power->backlight_off) {
        light_bottom(true);
        power->bottom_off = false;
    }
}

static void update_power(Power *power, const App *app, bool have_ptmu)
{
    if (have_ptmu && app_every(app, LID_POLL_FRAMES)) {
        u8 shell = 1;
        if (R_SUCCEEDED(PTMU_GetShellState(&shell)))
            power->lid_closed = shell == 0;
    }

    bool keep_awake = power->have_lcd && app_keeps_awake(app);
    if (keep_awake != power->sleep_blocked) {
        power->sleep_blocked = keep_awake;
        aptSetSleepAllowed(!keep_awake);
        if (!keep_awake && power->lid_closed)
            APT_SleepIfShellClosed(); /* music stopped with the lid shut: sleep now */
    }

    bool screens_off = power->lid_closed && power->sleep_blocked;
    if (screens_off != power->backlight_off && power->have_lcd) {
        light_all(!screens_off);
        power->backlight_off = screens_off;
        power->bottom_off = false;
    }
}

/* Last-resort message on the text console when graphics cannot start. */
static void fatal_screen(const char *message)
{
    consoleInit(GFX_TOP, NULL);
    printf("\n  Aqua Wave could not start.\n\n  %s\n\n  Press START to exit.\n", message);
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
}

/*
 * The charge level comes from ptm:u (0-5). The exact percentage comes from the
 * MCU through mcu::HWC (as 3DSident does), when the system lets the app use it.
 */
static void poll_battery(App *app, bool have_ptmu)
{
    u8 level = 0;
    u8 charging = 0;
    u8 percent = 0;
    bool known = have_ptmu &&
                 R_SUCCEEDED(PTMU_GetBatteryLevel(&level)) &&
                 R_SUCCEEDED(PTMU_GetBatteryChargeState(&charging));
    bool exact = false;
    if (R_SUCCEEDED(mcuHwcInit())) {
        exact = R_SUCCEEDED(MCUHWC_GetBatteryLevel(&percent)) && percent <= 100;
        mcuHwcExit(); /* never kept open: see lcd_begin */
    }
    app_set_battery(app, known || exact, level, exact ? percent : -1, charging != 0);
}

/*
 * Screens are drawn at twice the width and height, then the GPU averages each
 * 2x2 block when copying to the display (GX_TRANSFER_SCALE_XY). This is the
 * 3DS's own anti-aliasing: edges, curves and text come out smooth instead of
 * stair-stepped. Drawing keeps using screen coordinates (see begin_scene).
 *
 * That is four times the pixels to fill, so the render targets have no depth
 * buffer: everything is drawn flat, in order, and reading and writing depth for
 * every pixel would only cost memory bandwidth (and video memory).
 */
#define AA_TRANSFER_FLAGS                                                                          \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |              \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_XY))

typedef struct {
    C3D_RenderTarget *target;
    int               height;  /* the screen's width in pixels: 400 (top) or 320 (bottom) */
} Screen;

static Screen make_screen(gfxScreen_t which, gfx3dSide_t side, bool smooth)
{
    Screen screen = { NULL, which == GFX_TOP ? 400 : 320 };
    if (smooth) {
        screen.target = C3D_RenderTargetCreate(240 * 2, screen.height * 2, GPU_RB_RGBA8, -1 /* no depth buffer */);
        if (screen.target)
            C3D_RenderTargetSetOutput(screen.target, which, side, AA_TRANSFER_FLAGS);
    }
    if (!screen.target)
        screen.target = C2D_CreateScreenTarget(which, side); /* off, or not enough video memory */
    return screen;
}

static void begin_scene(const Screen *screen, uint32_t clear)
{
    if (screen->target->frameBuf.depthBuf) {
        C2D_TargetClear(screen->target, clear);
    } else {
        /* C2D_TargetClear would clear a depth buffer too, and these targets have none. */
        C2D_Flush();
        C3D_FrameSplit(0);
        C3D_FrameBufClear(&screen->target->frameBuf, C3D_CLEAR_COLOR, __builtin_bswap32(clear), 0);
    }
    C2D_SceneBegin(screen->target);
    C2D_SceneSize(240, (u32)screen->height, true); /* screen coordinates, whatever the buffer size */
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR); /* drawn in order: no depth reads or writes */
}

/*
 * Stereoscopic 3D. The right eye's target is only made once the slider goes up
 * (it takes 1.5 MB of video memory). Returns how far up the slider is, or 0
 * when the upper screen is to be drawn once.
 */
static float update_3d(Screen *right, bool smooth)
{
    static bool on, failed;
    float slider = osGet3DSliderState();
    if (slider < 0.02f || failed)
        slider = 0.0f;
    if (slider > 0.0f && !right->target) {
        *right = make_screen(GFX_TOP, GFX_RIGHT, smooth);
        if (!right->target) {
            failed = true; /* no room for it */
            slider = 0.0f;
        }
    }
    if (on != (slider > 0.0f)) {
        on = slider > 0.0f;
        gfxSet3D(on);
    }
    return slider;
}

int main(int argc, char *argv[])
{
    const u64 started_ms = osGetTime();
    gfxInitDefault();
    osSetSpeedupEnable(true); /* faster CPU mode on New 3DS models; ignored elsewhere */

    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2)) {
        fatal_screen("The graphics system failed to start.");
        gfxExit();
        return 1;
    }
    if (!C2D_Init(VISUALIZER_MAX_OBJECTS)) {
        C3D_Fini();
        fatal_screen("The 2D renderer failed to start.");
        gfxExit();
        return 1;
    }
    C2D_Prepare();

    /* Settings aren't read yet: start smooth and switch once they are (below). */
    bool smooth = true;
    Screen top = make_screen(GFX_TOP, GFX_LEFT, smooth);
    Screen bottom = make_screen(GFX_BOTTOM, GFX_LEFT, smooth);
    Screen right = { NULL, 400 };
    float slider_drawn = 0.0f;
    App *app = calloc(1, sizeof *app);

    if (!top.target || !bottom.target || !app || !ui_init()) {
        C2D_Fini();
        C3D_Fini();
        fatal_screen(app ? "The system font could not be loaded." : "Not enough memory.");
        free(app);
        gfxExit();
        return 1;
    }

    bool have_ptmu = R_SUCCEEDED(ptmuInit());
    Power power = { .last_input_ms = osGetTime() };
    read_brightness(&power);
    aptHookCookie apt_cookie;
    aptHook(&apt_cookie, apt_hook, &power);
    app->perf_started_ms = started_ms;
    updater_init(argc, argv);
    bool audio_ok = audio_init();
    app_init(app, audio_ok);
    app->can_dim = power.can_dim;
    poll_battery(app, have_ptmu);

    bool drew_last = false; /* 30 frames/sec: draw every other refresh */
    while (aptMainLoop() && !app->quit) {
        hidScanInput();

        touchPosition touch;
        hidTouchRead(&touch);

        AppInput input = {
            .down = hidKeysDown(),
            .held = hidKeysHeld(),
            .touching = (hidKeysHeld() & KEY_TOUCH) != 0,
            .touch_x = touch.px,
            .touch_y = touch.py,
            .now_ms = osGetTime(),
        };

        if (app_every(app, BATTERY_POLL_FRAMES))
            poll_battery(app, have_ptmu);

        app->perf_skip |= power.resumed; /* the time spent away isn't a slow frame */
        power.resumed = false;
        update_battery_saving(&power, app, &input);
        app_update(app, &input);
        uint64_t updated_ms = osGetTime();
        app->perf_update = (uint32_t)(updated_ms - input.now_ms);
        app->perf_wait = app->perf_draw = app->perf_top = 0;
        app->perf_visualizer = player_current(&app->player) ? app_visualizer(app) : -1;
        update_power(&power, app, have_ptmu);
        app->can_dim = power.can_dim;

        /*
         * Skip drawing when there is nothing to see (lid shut), when nothing
         * changed and animations are off (the screens keep the last frame), and
         * every other frame with Battery saving > 30 frames/sec. A picture still
         * to be made (ui_sprites_waiting) keeps it drawing until it is there.
         */
        float slider = update_3d(&right, smooth);
        bool skip_frame = app->settings.half_rate && drew_last;
        if (power.backlight_off || skip_frame ||
            !(app_needs_redraw(app) || ui_sprites_waiting() || slider != slider_drawn)) {
            drew_last = false;
            gspWaitForVBlank();
            continue;
        }
        drew_last = true;
        slider_drawn = slider;

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        uint64_t began_ms = osGetTime();
        app->perf_wait = (uint32_t)(began_ms - updated_ms);
        ui_begin_frame();

        ui_set_eye(-slider);
        begin_scene(&top, COL_BG_TOP_LOW);
        screen_draw_top(app);
        if (slider > 0.0f) {
            ui_set_eye(slider);
            begin_scene(&right, COL_BG_TOP_LOW);
            screen_draw_top(app);
        }
        ui_set_eye(0.0f);
        app->perf_top = (uint32_t)(osGetTime() - began_ms);

        if (!power.bottom_off) { /* dark: nothing to see */
            begin_scene(&bottom, COL_BG_BOTTOM);
            screen_draw_bottom(app);
        }

        C3D_FrameEnd(0);
        app->perf_draw = (uint32_t)(osGetTime() - began_ms);
        app_drawn(app);
        app_set_perf(app, C3D_GetProcessingTime(), C3D_GetDrawingTime());

        /* Settings > Smooth edges: rebuild the screens' render targets between frames. */
        if (app->settings.smooth != smooth) {
            smooth = app->settings.smooth;
            C3D_RenderTargetDelete(top.target);
            C3D_RenderTargetDelete(bottom.target);
            if (right.target)
                C3D_RenderTargetDelete(right.target);
            right.target = NULL; /* made again when it is needed */
            top = make_screen(GFX_TOP, GFX_LEFT, smooth);
            bottom = make_screen(GFX_BOTTOM, GFX_LEFT, smooth);
        }
    }

    audio_exit();
    bool restart = app->panel.restart;
    app_exit(app);
    free(app);
    if (restart)
        updater_prepare_restart();
    aptUnhook(&apt_cookie);
    set_dimmed(&power, false);
    if (power.backlight_off || power.bottom_off)
        light_all(true);
    if (power.sleep_blocked)
        aptSetSleepAllowed(true);
    if (have_ptmu)
        ptmuExit();
    ui_exit();
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
