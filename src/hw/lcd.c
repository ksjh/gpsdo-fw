#include "lcd.h"

#include "board.h"
#include "system.h"

#define RS 9u
#define EN 8u
#define RW 3u

static void write_nibble(uint8_t nibble)
{
    // D4..D7 = PB4..PB7: set and clear in one BSRR write
    GPIOB->BSRR = ((uint32_t)(nibble & 0xFu) << 4) | ((uint32_t)(~nibble & 0xFu) << (4 + 16));
    delay_us(1);
    pin_set(GPIOB, EN);
    delay_us(1); // EN pulse >= 450 ns
    pin_clear(GPIOB, EN);
    delay_us(1);
}

static void write_byte(uint8_t value, int is_data)
{
    pin_write(GPIOB, RS, is_data);
    write_nibble(value >> 4);
    write_nibble(value);
    delay_us(50); // most instructions take 37 us
}

static void command(uint8_t cmd) { write_byte(cmd, 0); }

void lcd_init(void)
{
    pin_clear(GPIOB, RW);
    pin_clear(GPIOB, RS);
    pin_clear(GPIOB, EN);
    delay_ms(50); // power-on

    // Reset into 8-bit mode three times, then switch to 4 bits
    write_nibble(0x3);
    delay_ms(5);
    write_nibble(0x3);
    delay_us(150);
    write_nibble(0x3);
    delay_us(150);
    write_nibble(0x2);
    delay_us(150);

    command(0x28); // 4 bits, 2 lines, 5x8 dots
    command(0x08); // display off
    lcd_clear();
    command(0x06); // increment, no shift
    command(0x0C); // display on, no cursor
}

void lcd_clear(void)
{
    command(0x01);
    delay_ms(2); // 1.52 ms
}

void lcd_print(uint8_t col, uint8_t row, const char* text, uint8_t width)
{
    command((uint8_t)(0x80u | ((row ? 0x40u : 0x00u) + col)));
    uint8_t n = 0;
    for (; n < width && text[n] != '\0'; n++) {
        write_byte((uint8_t)text[n], 1);
    }
    for (; n < width; n++) {
        write_byte(' ', 1);
    }
}

void lcd_define_char(uint8_t index, const uint8_t rows[8])
{
    command((uint8_t)(0x40u | ((index & 7u) << 3)));
    for (int i = 0; i < 8; i++) {
        write_byte(rows[i], 1);
    }
    command(0x80); // back to display RAM
}
