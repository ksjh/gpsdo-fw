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

### Display and controls

Turn to switch status screens: time, date (both with state), lock history
(time locked or in holdover, number of lock losses), frequency and PWM,
time error and loop time constant, satellites and HDOP, diagnostics,
latitude, longitude, locator, altitude, calibration, version and uptime,
unit ID.

Diagnostics screen: `O` PPS samples rejected as outliers, `R` timebase
resynchronisations, `E` NMEA framing/checksum errors, `M` seconds without
PPS (all since start-up).

Click opens the menu. Main level: UTC offset, date format, contrast,
"Advanced", exit. Advanced: PPS output offset (ns, for cable and input
delays), final loop time constant, GPS baud rate, status output on/off,
recalibration, back. Click edits/applies (and saves), a long press anywhere
returns to the time screen.

## Status output on the host port

Besides the passed-through receiver sentences, the firmware sends standard
NMEA 0183 TXT sentences with talker ID ZQ ("timekeeper, quartz"). NMEA
0183 reserves `$P` + three-letter code for proprietary sentences, but the
codes are assigned by NMEA and the list is not public, so a standard
sentence is used instead:

| Text id | When | Content |
|---|---|---|
| 90 | start-up, every 60 s, on query | `ID=ksjh/gpsdo-fw;PROTO=1;FW=<version>;UID=<8 hex>` |
| 91 | every second | `S=<state>;X=<time error ns>;F=<frequency ppb>;P=<PWM>;T=<tau s>` |
| 92 | every second | `N=<satellites>;Q=<fix quality>;L=<s locked>;H=<s holdover>` |
| 93 | every 10 s | `O=<outliers>;R=<resyncs>;E=<NMEA errors>;M=<missing PPS s>` |

States: W wait for GPS, C calibrating, A acquire, T tracking, L locked,
H holdover. X is the measured time error of the local timescale against the
GPS PPS (positive: local clock ahead). F is the PLL's estimate of the
free-running OCXO offset at the calibrated PWM value.

Example:
```
$ZQTXT,01,01,90,ID=ksjh/gpsdo-fw;PROTO=1;FW=2.0-dev;UID=3A7F21C4*25
$ZQTXT,01,01,91,S=L;X=12;F=-1.234;P=50012;T=300*62
$ZQTXT,01,01,92,N=12;Q=1;L=3600;H=0*7F
$ZQTXT,01,01,93,O=3;R=0;E=7;M=42*45
```

A program should interpret 91..93 only after it has seen
`ID=ksjh/gpsdo-fw` on the same port. New keys may be added within the same
`PROTO`; `PROTO` changes when existing keys change meaning. The NMEA query
`$CCZQQ,TXT*2E` (any talker in place of `CC`) is answered with sentence 90
at once; it is not forwarded to the receiver. Everything else from the host,
including binary protocols such as UBX, still goes to the receiver.

The sentences are inserted between receiver sentences, never inside one,
and only as a whole. At 9600 baud the port carries the receiver's own output
plus about 100 bytes/s of status; with a talkative receiver configuration a
higher baud rate is advisable.

`UID` is a CRC-32 of the MCU's 96-bit unique ID, to tell units apart.

`tools/gpsdo_log.py` identifies the firmware and writes one CSV row per
second (`--query` asks for the identification instead of waiting up to 60 s;
`--selftest` checks the parser without hardware).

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
