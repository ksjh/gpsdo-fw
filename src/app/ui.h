/*
 * User interface on the 8x2 LCD with rotary encoder.
 *
 * Status screens (turn to switch):
 *   time + state, date + state, lock history, frequency + PWM,
 *   time error + loop time constant, satellites + HDOP, diagnostics,
 *   latitude, longitude, locator, altitude, calibration, version + uptime,
 *   unit ID.
 * State field: L(ocked), T(racking), A(cquiring), H(oldover) with the time
 * error; "Cal" + stage (C/W/F) + minutes during calibration; "NoFix",
 * "No PPS", "GPS ok" while waiting for the receiver.
 *
 * Click opens the menu: turn to select, click to edit, turn to change,
 * click to apply and save. Main level: UTC offset, date format, contrast,
 * "Advanced", exit. Advanced: PPS offset, final loop time constant, GPS baud
 * rate, status output on/off, recalibration, back.
 * A long press anywhere returns to the time screen (an edit is discarded).
 */
#ifndef UI_H
#define UI_H

void ui_init(void);
void ui_update(void); // call from the main loop

#endif
