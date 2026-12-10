#include "gnss_demux.h"

enum { IDLE, IN_LINE, SYNC2, IN_UBX };

void gnss_demux_init(gnss_demux_t* d)
{
    d->state      = IDLE;
    d->len        = 0;
    d->overflow   = false;
    d->ubx_errors = 0;
}

bool gnss_demux_idle(const gnss_demux_t* d) { return d->state == IDLE; }

static void start_line(gnss_demux_t* d, uint8_t c)
{
    d->state    = IN_LINE;
    d->len      = 0;
    d->overflow = false;
    if (c != '\r') {
        d->line[d->len++] = (char)c;
    }
}

demux_event_t gnss_demux_byte(gnss_demux_t* d, uint8_t c)
{
    switch (d->state) {
        case IN_UBX:
            switch (ubx_parser_byte(&d->ubx, c)) {
                case UBX_BUSY:
                    return DEMUX_NONE;
                case UBX_FRAME:
                    d->state = IDLE;
                    return DEMUX_UBX;
                default:
                    d->ubx_errors++;
                    d->state = IDLE;
                    return DEMUX_NONE;
            }

        case SYNC2:
            if (c == UBX_SYNC2) {
                ubx_parser_start(&d->ubx);
                d->state = IN_UBX;
                return DEMUX_NONE;
            }
            d->state = IDLE; // lone 0xB5: drop it, treat c as a fresh byte
            return gnss_demux_byte(d, c);

        case IN_LINE:
            if (c == UBX_SYNC1) {
                d->state = SYNC2; // binary frame interrupts a broken line
                return DEMUX_NONE;
            }
            if (c == '\n') {
                d->state = IDLE;
                if (d->overflow) {
                    return DEMUX_NONE;
                }
                if (d->len > 0 && d->line[d->len - 1] == '\r') {
                    d->len--;
                }
                d->line[d->len] = '\0';
                return DEMUX_LINE;
            }
            if (d->len < GNSS_LINE_MAX - 1) {
                d->line[d->len++] = (char)c;
            } else {
                d->overflow = true;
            }
            return DEMUX_NONE;

        default: // IDLE
            if (c == UBX_SYNC1) {
                d->state = SYNC2;
            } else if (c != '\n' && c != '\r') {
                start_line(d, c);
            }
            return DEMUX_NONE;
    }
}
