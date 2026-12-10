/*
 * User interface on the 8x2 LCD with rotary encoder.
 *
 * Status screens (turn to switch):
 *   time + state, date + state, frequency + PWM, phase + loop time constant,
 *   satellites + HDOP, latitude, longitude, locator, altitude,
 *   calibration (K, settling time), version + uptime.
 * Click opens the settings menu: turn to select, click to edit, turn to
 * change, click to apply and save. A long press leaves edit/menu.
 * The state field shows: L(ocked), T(racking), A(cquiring), H(oldover) with
 * the time error, "Cal" + stage (C/W/F) + minutes during calibration,
 * "NoFix" while waiting for the receiver.
 */
#ifndef UI_H
#define UI_H

void ui_init(void);
void ui_update(void); // call from the main loop

#endif
