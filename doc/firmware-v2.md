# Firmware v2 (`gpsdo2`)

New firmware built on CMSIS headers and own drivers, without the STM32 HAL.
The old firmware (`gpsdo`) is still built until v2 has been verified on
hardware. **v2 has not run on real hardware yet** – see "First test" below.

## Structure

```
src/core/   hardware-independent, host-tested (test/)
  nmea, civil_time, display_clock, locator, fmt   NMEA and time display
  linfit        least-squares frequency from phase
  calibration   EFC sensitivity K and PWM0
  pll           PI phase-locked loop
  timescale     phase from 16-bit captures, output arming plan
  quadrature    encoder decoding
  settings      CRC records in two flash pages
src/hw/     CMSIS drivers: system (clock, SysTick), gpio, timebase,
            uart, flash, lcd, input
src/app/    main (state machine), gnss, ui
test/       host tests and the OCXO/GPS simulation model
```

## Operation

1. Boot: 10 MHz present? Otherwise "NO 10MHz / OCXO?".
2. Wait for GPS fix and PPS for 10 s ("NoFix", "No PPS", "GPS ok").
3. Without a stored calibration: calibration (state "Cal" + stage C/W/F +
   minutes; typically 7–15 min, longer while the OCXO warms up).
   Errors are shown on the calibration screen as `E<n>`
   (1 no PPS, 2 no response, 3 out of range, 4 no convergence,
   5 warm-up timeout, 6 noisy, 7 EFC not settling); it then retries.
4. PLL: state A (acquire), T (tracking), L (locked), H (holdover) plus the
   time error. The frequency lock output (PA1) is active in L.

Settings menu (click): UTC offset, date format, contrast, PPS output
offset (ns, for cable and input delays), final loop time constant,
GPS baud rate, recalibration.

## Hardware assumptions to check

- **Timer trigger connections**: TIM3 started by TIM1 via ITR0, TIM2
  clocked by TIM3 overflows via ITR2 (RM0008 internal trigger table).
  Clone MCUs (GD32, CKS32, APM32) on "blue pill" type boards may differ.
- **TIM1 to TIM3 offset**: TIM3 starts a few cycles after TIM1. This and
  the input synchroniser delay appear as a constant PPS output offset,
  which the "PPS ofs" setting compensates.
- **Encoder direction**: `BOARD_ENCODER_REVERSE` in `src/hw/board.h`.
  One detent = one full quadrature cycle (as in the old firmware).
- **LCD**: 8x2 assumed (the old firmware never wrote more than 8
  characters per line).
- **Flash**: settings in the last two 1 KB pages (0x0800F800). Erasing
  stalls the CPU for ~20–40 ms; writes happen right after a PPS output edge.
  The millisecond clock loses that time (harmless: second counts between
  PPS edges tolerate +-500 ms).

## First test

1. Flash `gpsdo2.bin`, without OCXO lock expectations: the display should
   show the time screen, the LED should blink at 0.5 Hz (toggles per edge).
2. Scope: PB1 (PPS out) 100 ms pulses at 1 Hz; PA9 PWM ~1.07 kHz.
3. With GPS: "GPS ok" after the fix, then "Cal C..." – watch the PWM screen
   change during calibration.
4. Compare PPS out with the GPS PPS (PA8) once locked; set "PPS ofs" to
   remove the constant offset.
