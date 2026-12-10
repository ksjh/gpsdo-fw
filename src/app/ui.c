#include "ui.h"

#include "app.h"
#include "core/fmt.h"
#include "gnss.h"
#include "hw/input.h"
#include "hw/lcd.h"
#include "hw/system.h"
#include "hw/timebase.h"

#include <stdio.h>
#include <string.h>

#define REFRESH_MS 250u

enum {
    SCR_TIME,
    SCR_DATE,
    SCR_FREQ,
    SCR_PHASE,
    SCR_GPS,
    SCR_LAT,
    SCR_LON,
    SCR_LOCATOR,
    SCR_ALT,
    SCR_CAL,
    SCR_INFO,
    SCR_COUNT
};

enum {
    ITEM_UTC,
    ITEM_DATE,
    ITEM_CONTRAST,
    ITEM_PPS_OFS,
    ITEM_TAU,
    ITEM_BAUD,
    ITEM_RECAL,
    ITEM_EXIT,
    ITEM_COUNT
};

static const char* const item_names[ITEM_COUNT] = { "UTC ofs", "Date", "Contrst", "PPS ofs",
                                                    "Tau max", "GPS bd", "Recal", "Exit" };
static const char* const date_names[5] = { "dd/mm/yy", "mm/dd/yy", "yy/mm/dd", "dd.mm.yy", "yy-mm-dd" };
static const uint16_t    tau_values[]  = { 60, 120, 300, 600, 1200, 2400, 3600 };
static const uint32_t    baud_values[] = { 9600, 19200, 38400, 57600, 115200 };

static int        screen;
static bool       in_menu;
static int        item;
static bool       editing;
static settings_t edit;        // working copy while editing
static bool       recal_yes;
static uint32_t   last_draw_ms;
static uint32_t   last_edge;

void ui_init(void)
{
    screen   = SCR_TIME;
    in_menu  = false;
    editing  = false;
    lcd_clear();
}

static int wrap(int v, int n) { return ((v % n) + n) % n; }

// ---------------------------------------------------------------- formatting

// Time error in 7 characters with unit: "+12n", "-3.4u", "+250m"
static void fmt_phase(char* buf, size_t size, int64_t ps)
{
    const int64_t a    = ps < 0 ? -ps : ps;
    const char    sign = ps < 0 ? '-' : '+';
    if (a < 1000000LL) { // < 1 us: ns
        snprintf(buf, size, "%c%ldn", sign, (long)((a + 500) / 1000));
    } else if (a < 1000000000LL) { // < 1 ms: us with one decimal
        const long t = (long)((a + 50000) / 100000);
        snprintf(buf, size, "%c%ld.%ldu", sign, t / 10, t % 10);
    } else {
        snprintf(buf, size, "%c%ldm", sign, (long)((a + 500000000LL) / 1000000000LL));
    }
}

static void state_text(char* buf, size_t size)
{
    char ph[12];
    switch (app.mode) {
        case MODE_WAIT_GPS:
            snprintf(buf, size, "%s", gnss_has_fix(5000) ? (app.pps_present ? "GPS ok" : "No PPS") : "NoFix");
            break;
        case MODE_CALIBRATING: {
            static const char stage[] = "CWFDX";
            snprintf(buf, size, "Cal%c%3lum", stage[calib_stage(&app.cal)], (unsigned long)(app.cal.elapsed_s / 60u));
            break;
        }
        case MODE_RUNNING: {
            static const char st[] = "ATLH";
            fmt_phase(ph, sizeof(ph), app.phase_ps);
            snprintf(buf, size, "%c%7s", st[pll_state(&app.pll)], ph);
            break;
        }
        default:
            snprintf(buf, size, "OCXO?");
            break;
    }
}

// ---------------------------------------------------------------- status screens

static void draw_status(void)
{
    const gnss_status_t* g = gnss_status();
    char                 r0[24] = "", r1[24] = "";

    switch (screen) {
        case SCR_TIME:
            snprintf(r0, sizeof(r0), "%s", g->time[0] ? g->time : "--:--:--");
            state_text(r1, sizeof(r1));
            break;
        case SCR_DATE:
            snprintf(r0, sizeof(r0), "%s", g->date[0] ? g->date : "--/--/--");
            state_text(r1, sizeof(r1));
            break;
        case SCR_FREQ: {
            // Integrator frequency: the OCXO's offset at pwm0, in ppb
            char f[12] = "-";
            if (app.mode == MODE_RUNNING) {
                fmt_fixed(f, sizeof(f), pll_frequency_ppt(&app.pll), 3);
            }
            snprintf(r0, sizeof(r0), "F%s", f);
            snprintf(r1, sizeof(r1), "P%u", app.pwm);
            break;
        }
        case SCR_PHASE: {
            char ph[12];
            fmt_phase(ph, sizeof(ph), app.phase_ps);
            snprintf(r0, sizeof(r0), "x%s", ph);
            if (app.mode == MODE_RUNNING) {
                snprintf(r1, sizeof(r1), "T%us", pll_tau(&app.pll));
            } else {
                snprintf(r1, sizeof(r1), "T-");
            }
            break;
        }
        case SCR_GPS:
            snprintf(r0, sizeof(r0), "Sat%2u F%u", g->sats, g->fix_quality);
            if (g->hdop_valid) {
                char h[10];
                fmt_fixed(h, sizeof(h), g->hdop_centi, 2);
                snprintf(r1, sizeof(r1), "HDOP%s", h);
            } else {
                snprintf(r1, sizeof(r1), "HDOP -");
            }
            break;
        case SCR_LAT:
        case SCR_LON:
            snprintf(r0, sizeof(r0), "%s", screen == SCR_LAT ? "Lat" : "Lon");
            if (g->position_valid) {
                fmt_fixed(r1, sizeof(r1), (screen == SCR_LAT ? g->lat_e7 : g->lon_e7) / 1000, 4);
            } else {
                snprintf(r1, sizeof(r1), "-");
            }
            break;
        case SCR_LOCATOR:
            snprintf(r0, sizeof(r0), "Locator");
            snprintf(r1, sizeof(r1), "%s", g->locator[0] ? g->locator : "-");
            break;
        case SCR_ALT:
            snprintf(r0, sizeof(r0), "Alt m");
            if (g->altitude_valid) {
                fmt_fixed(r1, sizeof(r1), g->altitude_dm, 1);
            } else {
                snprintf(r1, sizeof(r1), "-");
            }
            break;
        case SCR_CAL:
            if (app.settings.cal_valid) {
                // K in ppt per PWM step with two decimals: k_e15 / 10
                char k[12];
                fmt_fixed(k, sizeof(k), app.settings.k_e15 / 10, 2);
                snprintf(r0, sizeof(r0), "K%sp", k);
                snprintf(r1, sizeof(r1), "S%us E%d", app.settings.cal_settle_s, (int)app.last_cal_error);
            } else {
                snprintf(r0, sizeof(r0), "No cal");
                snprintf(r1, sizeof(r1), "E%d", (int)app.last_cal_error);
            }
            break;
        case SCR_INFO:
            snprintf(r0, sizeof(r0), "v%s", FIRMWARE_VERSION);
            snprintf(r1, sizeof(r1), "%lus", (unsigned long)app.uptime_s);
            break;
    }
    lcd_print(0, 0, r0, LCD_COLS);
    lcd_print(0, 1, r1, LCD_COLS);
}

// ---------------------------------------------------------------- settings menu

static int index_of_u16(const uint16_t* v, int n, uint16_t x)
{
    for (int i = 0; i < n; i++) if (v[i] == x) return i;
    return 0;
}

static int index_of_u32(const uint32_t* v, int n, uint32_t x)
{
    for (int i = 0; i < n; i++) if (v[i] == x) return i;
    return 0;
}

static void edit_value(int d)
{
    switch (item) {
        case ITEM_UTC:
            edit.utc_offset_h = (int8_t)(wrap(edit.utc_offset_h + 14 + d, 29) - 14);
            break;
        case ITEM_DATE:
            edit.date_format = (uint8_t)wrap(edit.date_format + d, 5);
            break;
        case ITEM_CONTRAST: {
            int c = edit.contrast + 5 * d;
            edit.contrast = (uint8_t)(c < 0 ? 0 : c > 100 ? 100 : c);
            timebase_set_contrast(edit.contrast); // live preview
            break;
        }
        case ITEM_PPS_OFS: {
            // 1 ns per detent, faster when turned quickly
            const int step = (d > 2 || d < -2) ? d * 10 : d;
            int32_t   v    = edit.pps_offset_ns + step;
            edit.pps_offset_ns = v > 999999 ? 999999 : v < -999999 ? -999999 : v;
            break;
        }
        case ITEM_TAU: {
            const int n = (int)(sizeof(tau_values) / sizeof(tau_values[0]));
            edit.tau_max_s = tau_values[wrap(index_of_u16(tau_values, n, edit.tau_max_s) + d, n)];
            break;
        }
        case ITEM_BAUD: {
            const int n = (int)(sizeof(baud_values) / sizeof(baud_values[0]));
            edit.gps_baud = baud_values[wrap(index_of_u32(baud_values, n, edit.gps_baud) + d, n)];
            break;
        }
        case ITEM_RECAL:
            recal_yes = !recal_yes;
            break;
        default:
            break;
    }
}

static void draw_menu(void)
{
    char r1[24] = "";
    const settings_t* s = editing ? &edit : &app.settings;
    switch (item) {
        case ITEM_UTC:      snprintf(r1, sizeof(r1), "%+dh", s->utc_offset_h); break;
        case ITEM_DATE:     snprintf(r1, sizeof(r1), "%s", date_names[s->date_format % 5]); break;
        case ITEM_CONTRAST: snprintf(r1, sizeof(r1), "%u%%", s->contrast); break;
        case ITEM_PPS_OFS:  snprintf(r1, sizeof(r1), "%ldns", (long)s->pps_offset_ns); break;
        case ITEM_TAU:      snprintf(r1, sizeof(r1), "%us", s->tau_max_s); break;
        case ITEM_BAUD:     snprintf(r1, sizeof(r1), "%lu", (unsigned long)s->gps_baud); break;
        case ITEM_RECAL:    snprintf(r1, sizeof(r1), "%s", editing ? (recal_yes ? "Yes?" : "No") : ""); break;
        default:            break;
    }
    char r0[16];
    snprintf(r0, sizeof(r0), "%s%c", item_names[item], editing ? '?' : ' ');
    lcd_print(0, 0, r0, LCD_COLS);
    lcd_print(0, 1, r1, LCD_COLS);
}

static void apply_edit(void)
{
    if (item == ITEM_RECAL) {
        if (recal_yes) {
            app_recalibrate();
        }
        return;
    }
    const uint32_t old_baud = app.settings.gps_baud;
    const uint16_t old_tau  = app.settings.tau_max_s;
    app.settings            = edit;
    if (app.settings.gps_baud != old_baud) {
        gnss_set_baud(app.settings.gps_baud);
    }
    if (app.settings.tau_max_s != old_tau && app.mode == MODE_RUNNING) {
        app.pll.cfg.tau_max_s = app.settings.tau_max_s; // takes effect at the next gear change
        if (app.pll.tau > app.settings.tau_max_s) {
            app.pll.tau = app.settings.tau_max_s;
        }
    }
    app_settings_changed();
}

static void handle_input(void)
{
    const int            d = input_rotation();
    const input_button_t b = input_button();
    if (!d && b == INPUT_NONE) {
        return;
    }
    if (!in_menu) {
        if (d) screen = wrap(screen + d, SCR_COUNT);
        if (b == INPUT_CLICK) {
            in_menu = true;
            item    = 0;
            editing = false;
        }
    } else if (!editing) {
        if (d) item = wrap(item + d, ITEM_COUNT);
        if (b == INPUT_CLICK) {
            if (item == ITEM_EXIT) {
                in_menu = false;
            } else {
                editing   = true;
                edit      = app.settings;
                recal_yes = false;
            }
        } else if (b == INPUT_LONG) {
            in_menu = false;
        }
    } else {
        if (d) edit_value(d);
        if (b == INPUT_CLICK) {
            apply_edit();
            editing = false;
        } else if (b == INPUT_LONG) {
            timebase_set_contrast(app.settings.contrast); // undo preview
            editing = false;
        }
    }
    last_draw_ms = 0; // redraw now
}

// ---------------------------------------------------------------- main entry

void ui_update(void)
{
    if (app.mode == MODE_NO_CLOCK) {
        lcd_print(0, 0, "NO 10MHz", LCD_COLS);
        lcd_print(0, 1, "OCXO?", LCD_COLS);
        return;
    }
    handle_input();

    // Redraw on every output edge (the time string belongs to it) and periodically
    const uint32_t now  = system_ms();
    const uint32_t edge = timebase_edge_count();
    if (edge == last_edge && last_draw_ms != 0 && now - last_draw_ms < REFRESH_MS) {
        return;
    }
    last_edge    = edge;
    last_draw_ms = now ? now : 1;
    if (in_menu) {
        draw_menu();
    } else {
        draw_status();
    }
}
