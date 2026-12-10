/*
 * Clock tree, SysTick millisecond clock and busy-wait delays.
 */
#ifndef SYSTEM_H
#define SYSTEM_H

#include <stdbool.h>
#include <stdint.h>

// Switches to HSE bypass (OCXO) x7 = 70 MHz. Returns false if the 10 MHz
// input is missing; the MCU then stays on the internal 8 MHz oscillator.
bool system_clock_init(void);

// SysTick at 1 kHz; `tick_hook` is called from the SysTick interrupt
void system_tick_init(void (*tick_hook)(void));

uint32_t system_ms(void);
void     delay_us(uint32_t us);
void     delay_ms(uint32_t ms);

#endif
