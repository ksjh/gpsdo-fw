/*
 * Splits the receiver's byte stream into NMEA lines and UBX frames, which
 * u-blox receivers interleave on one port. A 0xB5 0x62 sync starts a UBX
 * frame (also inside a broken NMEA line, which is then dropped); anything
 * else is collected as a line up to '\n'.
 *
 * gnss_demux_idle() tells whether the stream is between messages, i.e.
 * where sentences of our own may be inserted into the passthrough without
 * splitting a receiver message.
 */
#ifndef GNSS_DEMUX_H
#define GNSS_DEMUX_H

#include "ubx.h"
#include <stdbool.h>
#include <stdint.h>

#define GNSS_LINE_MAX 128

typedef enum {
    DEMUX_NONE,
    DEMUX_LINE, // d->line holds a complete line (without CR/LF)
    DEMUX_UBX,  // d->ubx holds a valid frame
} demux_event_t;

typedef struct {
    uint8_t      state;
    char         line[GNSS_LINE_MAX];
    uint16_t     len;
    bool         overflow;
    ubx_parser_t ubx;
    uint32_t     ubx_errors;
} gnss_demux_t;

void          gnss_demux_init(gnss_demux_t* d);
demux_event_t gnss_demux_byte(gnss_demux_t* d, uint8_t c);
bool          gnss_demux_idle(const gnss_demux_t* d);

#endif
