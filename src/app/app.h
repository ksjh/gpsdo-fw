/*
 * Application state shared between the disciplining logic (main.c) and
 * the user interface (ui.c).
 */
#ifndef APP_H
#define APP_H

#include "core/calibration.h"
#include "core/pll.h"
#include "core/settings.h"
#include <stdbool.h>
#include <stdint.h>

#define FIRMWARE_VERSION "2.0-dev"

typedef enum {
    MODE_NO_CLOCK,    // no 10 MHz from the OCXO: nothing works
    MODE_WAIT_GPS,    // waiting for fix and PPS
    MODE_CALIBRATING,
    MODE_RUNNING,     // PLL active (includes holdover)
} app_mode_t;

typedef struct {
    app_mode_t    mode;
    settings_t    settings;
    calib_t       cal;
    calib_error_t last_cal_error; // of the last failed calibration
    pll_t         pll;
    uint16_t      pwm;
    bool          pps_present;    // GPS PPS seen within the last 2 s
    int64_t       phase_ps;       // last measured time error
    uint32_t      uptime_s;
    uint32_t      timebase_resyncs;
} app_t;

extern app_t app;

// Requests from the UI
void app_settings_changed(void); // apply and save
void app_recalibrate(void);

#endif
