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

// ---------------------------------------------------------------- screens and menu items

enum {
    SCR_TIME,
    SCR_DATE,
    SCR_LOCK,
    SCR_FREQ,
    SCR_PWM,
    SCR_PHASE,
    SCR_QERR,
    SCR_GPS,
    SCR_DIAG,
    SCR_LAT,
    SCR_LON,
    SCR_LOCATOR,
    SCR_ALT,
    SCR_CAL,
    SCR_INFO,
    SCR_UID,
    SCR_COUNT
};

typedef enum {
    I_UTC,
    I_DATE,
    I_CONTRAST,
    I_ADVANCED,
    I_EXIT,
    I_PPS_OFS,
    I_TAU,
    I_BAUD,
    I_STATUS,
    I_QERR,
    I_REF,
    I_GTX,
    I_RECAL,
    I_BACK,
} item_t;

static const char* const item_names[] = {
    [I_UTC] = "UTC ofs", [I_DATE] = "Date",    [I_CONTRAST] = "Contrst", [I_ADVANCED] = "Advanced",
    [I_EXIT] = "Exit",   [I_PPS_OFS] = "PPS ofs", [I_TAU] = "Tau max", [I_BAUD] = "GPS bd",
    [I_STATUS] = "Status", [I_QERR] = "qErr", [I_REF] = "Ref", [I_GTX] = "GPS TX", [I_RECAL] = "Recal", [I_BACK] = "Back",
};

static const item_t level_main[]     = { I_UTC, I_DATE, I_CONTRAST, I_ADVANCED, I_EXIT };
static const item_t level_advanced[] = { I_PPS_OFS, I_TAU, I_BAUD, I_STATUS, I_QERR, I_REF, I_GTX, I_RECAL, I_BACK };

static const char* const date_names[5] = { "dd/mm/yy", "mm/dd/yy", "yy/mm/dd", "dd.mm.yy", "yy-mm-dd" };
static const uint16_t    tau_values[]  = { 60, 120, 300, 600, 1200, 2400, 3600 };
static const uint32_t    baud_values[] = { 9600, 19200, 38400, 57600, 115200 };

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int        screen;
static int        level;   // -1: status screens, 0: main menu, 1: advanced
static int        menu_pos; // position within the menu level
static bool       editing;
static settings_t edit;    // working copy while editing
static bool       recal_yes;
static uint32_t   last_draw_ms;
static uint32_t   last_edge;

static int wrap(int v, int n) { return ((v % n) + n) % n; }

// Screens that need receiver data are skipped with the PPS-only reference
static bool screen_visible(int scr)
{
    if (app.settings.ref_mode != REF_PPS) {
        return true;
    }
    switch (scr) {
        case SCR_DATE:
        case SCR_QERR:
        case SCR_GPS:
        case SCR_LAT:
        case SCR_LON:
        case SCR_LOCATOR:
        case SCR_ALT:
            return false;
        default:
            return true;
    }
}

// Next visible screen in direction d (one step per detent)
static int step_screen(int scr, int d)
{
    const int dir = d > 0 ? 1 : -1;
    for (int n = d > 0 ? d : -d; n > 0; n--) {
        do {
            scr = wrap(scr + dir, SCR_COUNT);
        } while (!screen_visible(scr));
    }
    return scr;
}

static item_t current_item(void) { return level == 0 ? level_main[menu_pos] : level_advanced[menu_pos]; }

static int level_size(void) { return level == 0 ? COUNT(level_main) : COUNT(level_advanced); }

void ui_init(void)
{
    screen  = SCR_TIME;
    level   = -1;
    editing = false;
    lcd_clear();
}

// ---------------------------------------------------------------- formatting

// Time error with unit: "+12n", "-3.4u", "+250m"
static void fmt_phase(char* buf, size_t size, int64_t ps)
{
    const int64_t a    = ps < 0 ? -ps : ps;
    const char    sign = ps < 0 ? '-' : '+';
    if (a < 1000000LL) {
        snprintf(buf, size, "%c%ldn", sign, (long)((a + 500) / 1000));
    } else if (a < 1000000000LL) {
        const long t = (long)((a + 50000) / 100000);
        snprintf(buf, size, "%c%ld.%ldu", sign, t / 10, t % 10);
    } else {
        snprintf(buf, size, "%c%ldm", sign, (long)((a + 500000000LL) / 1000000000LL));
    }
}

// Frequency offset in ppb, always signed (it is a deviation), with as many
// decimals as fit in 8 characters: "+1.234", "-12.34", "+1234.5", "-123456"
static void fmt_ppb(char* buf, size_t size, int32_t ppt)
{
    const uint32_t a = ppt < 0 ? 0u - (uint32_t)ppt : (uint32_t)ppt;
    unsigned       decimals;
    uint32_t       div;
    if (a <= 9999u) {
        decimals = 3, div = 1u;    // up to 9.999
    } else if (a <= 99994u) {
        decimals = 2, div = 10u;   // up to 99.99
    } else if (a <= 9999949u) {
        decimals = 1, div = 100u;  // up to 9999.9
    } else {
        decimals = 0, div = 1000u; // up to 2147484 (int32 range)
    }
    char t[16];
    fmt_fixed(t, sizeof(t), (int32_t)((a + div / 2u) / div), decimals);
    snprintf(buf, size, "%c%s", ppt < 0 ? '-' : '+', t);
}

// Duration in at most 6 characters: "59m59s", "99h59m", "999d23h"
static void fmt_duration(char* buf, size_t size, uint32_t s)
{
    if (s < 3600u) {
        snprintf(buf, size, "%lum%02lus", (unsigned long)(s / 60u), (unsigned long)(s % 60u));
    } else if (s < 100u * 3600u) {
        snprintf(buf, size, "%luh%02lum", (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u));
    } else {
        snprintf(buf, size, "%lud%02luh", (unsigned long)(s / 86400u), (unsigned long)(s / 3600u % 24u));
    }
}

static void state_text(char* buf, size_t size)
{
    char ph[12];
    switch (app.mode) {
        case MODE_WAIT_GPS:
            if (app.settings.ref_mode == REF_PPS) {
                snprintf(buf, size, "%s", app.pps_present ? "PPS ok" : "No PPS");
            } else {
                snprintf(buf, size, "%s", gnss_has_fix(5000) ? (app.pps_present ? "GPS ok" : "No PPS") : "NoFix");
            }
            break;
        case MODE_CALIBRATING: {
            static const char stage[] = "CWFDX";
            snprintf(buf, size, "Cal%c%3lum", stage[calib_stage(&app.cal)], (unsigned long)(app.cal.elapsed_s / 60u));
            break;
        }
        case MODE_RUNNING:
            if (pll_state(&app.pll) == PLL_HOLDOVER) {
                // The last time error is stale here: show how long instead
                fmt_duration(ph, sizeof(ph), app_holdover_s());
                snprintf(buf, size, "H%7s", ph);
            } else {
                fmt_phase(ph, sizeof(ph), app.phase_ps);
                snprintf(buf, size, "%c%7s", "ATLH"[pll_state(&app.pll)], ph);
            }
            break;
        default:
            snprintf(buf, size, "OCXO?");
            break;
    }
}

// ---------------------------------------------------------------- status screens

static void draw_status(void)
{
    const gnss_status_t* g = gnss_status();
    char                 r0[24] = "", r1[24] = "", t[16];

    switch (screen) {
        case SCR_TIME:
            if (app.settings.ref_mode == REF_PPS) {
                snprintf(r0, sizeof(r0), "PPS only"); // no time of day without a receiver
            } else {
                snprintf(r0, sizeof(r0), "%s", g->time[0] ? g->time : "--:--:--");
            }
            state_text(r1, sizeof(r1));
            break;
        case SCR_DATE:
            snprintf(r0, sizeof(r0), "%s", g->date[0] ? g->date : "--/--/--");
            state_text(r1, sizeof(r1));
            break;
        case SCR_LOCK:
            if (app.locked) {
                fmt_duration(t, sizeof(t), app_locked_s());
                snprintf(r0, sizeof(r0), "L %s", t);
            } else if (app.holdover) {
                fmt_duration(t, sizeof(t), app_holdover_s());
                snprintf(r0, sizeof(r0), "H %s", t);
            } else {
                snprintf(r0, sizeof(r0), "Unlocked");
            }
            snprintf(r1, sizeof(r1), "Lost%4lu", (unsigned long)app.lock_losses);
            break;
        case SCR_FREQ:
            // Integrator frequency: the OCXO's free-running offset at pwm0
            snprintf(r0, sizeof(r0), "f ppb");
            if (app.mode == MODE_RUNNING) {
                fmt_ppb(r1, sizeof(r1), pll_frequency_ppt(&app.pll));
            } else {
                snprintf(r1, sizeof(r1), "-");
            }
            break;
        case SCR_PWM:
            snprintf(r0, sizeof(r0), "EFC PWM");
            snprintf(r1, sizeof(r1), "%u", app.pwm);
            break;
        case SCR_PHASE:
            fmt_phase(t, sizeof(t), app.phase_ps);
            snprintf(r0, sizeof(r0), "x%s", t);
            if (app.mode == MODE_RUNNING) {
                snprintf(r1, sizeof(r1), "T%us", pll_tau(&app.pll));
            } else {
                snprintf(r1, sizeof(r1), "T-");
            }
            break;
        case SCR_QERR: {
            // u-blox TIM-TP granularity: last qErr in ns, sign in use
            // (S0 = still detecting / not helping), T = timing firmware
            const qerr_t* q      = gnss_qerr();
            const bool    recent = g->tim_tp > 0 && system_ms() - g->last_tim_tp_ms < 3000u;
            if (recent) {
                int32_t v = q->last_q_ps / 100; // 0.1 ns
                if (v > 999) v = 999;
                if (v < -999) v = -999;
                fmt_fixed(t, sizeof(t), v, 1);
                snprintf(r0, sizeof(r0), "q%sns", t);
            } else {
                snprintf(r0, sizeof(r0), "qErr -");
            }
            if (app.settings.qerr_mode == QERR_MODE_OFF) {
                snprintf(r1, sizeof(r1), "Off");
            } else if (!recent) {
                snprintf(r1, sizeof(r1), "no TP");
            } else {
                snprintf(r1, sizeof(r1), "S%+d%s%s", q->sign, q->pairing_suspect ? "?" : "", g->ubx_timing ? " T" : "");
            }
            break;
        }
        case SCR_GPS: {
            // Satellites used (GGA) / in view (GSV), fix quality, HDOP
            int view = gnss_sats_in_view(), used = gnss_sats_used();
            if (view > 999) view = 999;
            if (used > 999) used = 999;
            if (view < 0) {
                snprintf(r0, sizeof(r0), "Sat%2d/-", used);
            } else if (view <= 99 && used <= 99) {
                snprintf(r0, sizeof(r0), "Sat%2d/%d", used, view);
            } else {
                snprintf(r0, sizeof(r0), "S%d/%d", used, view); // "S45/120"
            }
            if (g->hdop_valid) {
                // two decimals below 10, one above: "Q1 H0.92", "Q1 H12.3"
                if (g->hdop_centi < 1000) {
                    fmt_fixed(t, sizeof(t), g->hdop_centi, 2);
                } else {
                    fmt_fixed(t, sizeof(t), (g->hdop_centi + 5) / 10, 1);
                }
                snprintf(r1, sizeof(r1), "Q%u H%s", g->fix_quality, t);
            } else {
                snprintf(r1, sizeof(r1), "Q%u H-", g->fix_quality);
            }
            break;
        }
        case SCR_DIAG:
            // O PPS outliers, R timebase resyncs, E NMEA errors, M missing PPS seconds
            snprintf(r0, sizeof(r0), "O%lu R%lu", (unsigned long)app.pll.outliers_total, (unsigned long)app.timebase_resyncs);
            snprintf(r1, sizeof(r1), "E%lu M%lu", (unsigned long)g->errors, (unsigned long)app.missing_pps);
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
                fmt_fixed(t, sizeof(t), app.settings.k_e15 / 10, 2);
                snprintf(r0, sizeof(r0), "K%sp", t);
                snprintf(r1, sizeof(r1), "S%us E%d", app.settings.cal_settle_s, (int)app.last_cal_error);
            } else {
                snprintf(r0, sizeof(r0), "No cal");
                snprintf(r1, sizeof(r1), "E%d", (int)app.last_cal_error);
            }
            break;
        case SCR_INFO:
            snprintf(r0, sizeof(r0), "v%s", FIRMWARE_VERSION);
            fmt_duration(t, sizeof(t), app.uptime_s);
            snprintf(r1, sizeof(r1), "Up %s", t);
            break;
        case SCR_UID:
            snprintf(r0, sizeof(r0), "Unit ID");
            snprintf(r1, sizeof(r1), "%08lX", (unsigned long)app.uid);
            break;
    }
    lcd_print(0, 0, r0, LCD_COLS);
    lcd_print(0, 1, r1, LCD_COLS);
}

// ---------------------------------------------------------------- menu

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

static bool editable(item_t it) { return it != I_ADVANCED && it != I_EXIT && it != I_BACK; }

static void edit_value(int d)
{
    switch (current_item()) {
        case I_UTC:
            edit.utc_offset_h = (int8_t)(wrap(edit.utc_offset_h + 14 + d, 29) - 14);
            break;
        case I_DATE:
            edit.date_format = (uint8_t)wrap(edit.date_format + d, 5);
            break;
        case I_CONTRAST: {
            const int c   = edit.contrast + 5 * d;
            edit.contrast = (uint8_t)(c < 0 ? 0 : c > 100 ? 100 : c);
            timebase_set_contrast(edit.contrast); // live preview
            break;
        }
        case I_PPS_OFS: {
            // 1 ns per detent, 10 ns per detent when turned quickly
            const int     step = (d > 2 || d < -2) ? d * 10 : d;
            const int32_t v    = edit.pps_offset_ns + step;
            edit.pps_offset_ns = v > 999999 ? 999999 : v < -999999 ? -999999 : v;
            break;
        }
        case I_TAU:
            edit.tau_max_s = tau_values[wrap(index_of_u16(tau_values, COUNT(tau_values), edit.tau_max_s) + d, COUNT(tau_values))];
            break;
        case I_BAUD:
            edit.gps_baud = baud_values[wrap(index_of_u32(baud_values, COUNT(baud_values), edit.gps_baud) + d, COUNT(baud_values))];
            break;
        case I_STATUS:
            edit.status_output = !edit.status_output;
            break;
        case I_QERR:
            edit.qerr_mode = edit.qerr_mode == QERR_MODE_AUTO ? QERR_MODE_OFF : QERR_MODE_AUTO;
            break;
        case I_REF:
            edit.ref_mode = edit.ref_mode == REF_GNSS ? REF_PPS : REF_GNSS;
            break;
        case I_GTX:
            edit.gnss_tx = edit.gnss_tx == GNSS_TX_AUTO ? GNSS_TX_OFF : GNSS_TX_AUTO;
            break;
        case I_RECAL:
            recal_yes = !recal_yes;
            break;
        default:
            break;
    }
}

static void draw_menu(void)
{
    const item_t      it = current_item();
    const settings_t* s  = editing ? &edit : &app.settings;
    char              r0[16], r1[24] = "";
    switch (it) {
        case I_UTC:      snprintf(r1, sizeof(r1), "%+dh", s->utc_offset_h); break;
        case I_DATE:     snprintf(r1, sizeof(r1), "%s", date_names[s->date_format % 5]); break;
        case I_CONTRAST: snprintf(r1, sizeof(r1), "%u%%", s->contrast); break;
        case I_PPS_OFS:  snprintf(r1, sizeof(r1), "%ldns", (long)s->pps_offset_ns); break;
        case I_TAU:      snprintf(r1, sizeof(r1), "%us", s->tau_max_s); break;
        case I_BAUD:     snprintf(r1, sizeof(r1), "%lu", (unsigned long)s->gps_baud); break;
        case I_STATUS:   snprintf(r1, sizeof(r1), "%s", s->status_output ? "On" : "Off"); break;
        case I_QERR:     snprintf(r1, sizeof(r1), "%s", s->qerr_mode == QERR_MODE_AUTO ? "Auto" : "Off"); break;
        case I_REF:      snprintf(r1, sizeof(r1), "%s", s->ref_mode == REF_PPS ? "PPS" : "GNSS"); break;
        case I_GTX:      snprintf(r1, sizeof(r1), "%s", s->gnss_tx == GNSS_TX_OFF ? "Listen" : "Auto"); break;
        case I_RECAL:    snprintf(r1, sizeof(r1), "%s", editing ? (recal_yes ? "Yes?" : "No") : ""); break;
        case I_ADVANCED: snprintf(r1, sizeof(r1), ">"); break;
        default:         break;
    }
    snprintf(r0, sizeof(r0), "%s%s", item_names[it], editing ? "?" : "");
    lcd_print(0, 0, r0, LCD_COLS);
    lcd_print(0, 1, r1, LCD_COLS);
}

static void apply_edit(void)
{
    const item_t it = current_item();
    if (it == I_RECAL) {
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

static void leave_to_main_screen(void)
{
    if (editing) {
        timebase_set_contrast(app.settings.contrast); // discard a contrast preview
    }
    editing = false;
    level   = -1;
    screen  = SCR_TIME;
}

static void handle_input(void)
{
    const int            d = input_rotation();
    const input_button_t b = input_button();
    if (!d && b == INPUT_NONE) {
        return;
    }
    last_draw_ms = 0; // redraw now

    if (b == INPUT_LONG) {
        leave_to_main_screen();
        return;
    }
    if (level < 0) {
        if (d) screen = step_screen(screen, d);
        if (b == INPUT_CLICK) {
            level = 0;
            menu_pos = 0;
        }
        return;
    }
    if (editing) {
        if (d) edit_value(d);
        if (b == INPUT_CLICK) {
            apply_edit();
            editing = false;
        }
        return;
    }
    if (d) menu_pos = wrap(menu_pos + d, level_size());
    if (b == INPUT_CLICK) {
        const item_t it = current_item();
        if (it == I_EXIT) {
            level = -1;
        } else if (it == I_ADVANCED) {
            level = 1;
            menu_pos = 0;
        } else if (it == I_BACK) {
            level = 0;
            menu_pos = 3; // "Advanced"
        } else if (editable(it)) {
            editing   = true;
            edit      = app.settings;
            recal_yes = false;
        }
    }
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
    if (level >= 0) {
        draw_menu();
    } else {
        draw_status();
    }
}
