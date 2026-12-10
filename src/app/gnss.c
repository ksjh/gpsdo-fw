#include "gnss.h"

#include "core/display_clock.h"
#include "core/fmt.h"
#include "core/host_filter.h"
#include "core/locator.h"
#include "core/nmea.h"
#include "core/status_nmea.h"
#include "hw/system.h"
#include "hw/uart.h"

#include <string.h>

#define LINE_MAX         128 // NMEA allows 82 characters
#define RECONFIGURE_MS   10000u

static gnss_status_t   st;
static display_clock_t clock;
static int8_t          utc_offset_h;
static uint8_t         date_format;
static uint32_t        baud_rate;
static char            line[LINE_MAX];
static uint16_t        line_len;
static bool            line_overflow;
static uint32_t        last_reconfigure_ms;

// Sentences of our own for the host, inserted between receiver sentences
#define HOST_QUEUE 6
static char          host_queue[HOST_QUEUE][STATUS_SENTENCE_MAX];
static uint8_t       host_queue_head, host_queue_count;
static bool          host_at_line_start = true; // last byte forwarded to the host was '\n'
static host_filter_t host_filter;
static bool          id_query;

void gnss_init(uint32_t baud)
{
    memset(&st, 0, sizeof(st));
    memset(&clock, 0, sizeof(clock));
    baud_rate = baud;
    uart_init(UART_GPS, baud);
    uart_init(UART_HOST, baud);
    last_reconfigure_ms = system_ms();
    host_filter_init(&host_filter);
}

bool gnss_host_send(const char* sentence)
{
    if (host_queue_count == HOST_QUEUE || strlen(sentence) >= STATUS_SENTENCE_MAX) {
        return false;
    }
    strcpy(host_queue[(host_queue_head + host_queue_count) % HOST_QUEUE], sentence);
    host_queue_count++;
    return true;
}

bool gnss_take_id_query(void)
{
    const bool q = id_query;
    id_query     = false;
    return q;
}

static void flush_host_queue(void)
{
    while (host_queue_count > 0 && host_at_line_start) {
        const char*  sentence = host_queue[host_queue_head];
        const size_t len      = strlen(sentence);
        if (uart_tx_free(UART_HOST) < len) {
            return; // whole sentences only; try again later
        }
        uart_write(UART_HOST, (const uint8_t*)sentence, len);
        host_queue_head = (uint8_t)((host_queue_head + 1u) % HOST_QUEUE);
        host_queue_count--;
    }
}

const gnss_status_t* gnss_status(void) { return &st; }

bool gnss_has_fix(uint32_t max_age_ms)
{
    return st.last_fix_ms != 0 && system_ms() - st.last_fix_ms <= max_age_ms;
}

void gnss_set_display(int8_t offset_h, uint8_t format)
{
    utc_offset_h = offset_h;
    date_format  = format;
}

const char* gnss_model_name(gnss_model_t m)
{
    switch (m) {
        case GNSS_MODEL_ATGM336H: return "ATGM336H";
        case GNSS_MODEL_NEO6M:    return "NEO-6M";
        case GNSS_MODEL_NEOM9N:   return "NEO-M9N";
        default:                  return "unknown";
    }
}

static void put2(char* dst, unsigned v)
{
    dst[0] = (char)('0' + v / 10u % 10u);
    dst[1] = (char)('0' + v % 10u);
}

// Formats 0..4 as in the original firmware: dd/mm/yy, mm/dd/yy, yy/mm/dd, dd.mm.yy, yy-mm-dd
static void format_date(const civil_time_t* t)
{
    const unsigned yy = (unsigned)(t->year % 100);
    unsigned       a, b, c;
    char           sep = '/';
    switch (date_format) {
        case 1:  a = t->month; b = t->day;   c = yy;     break;
        case 2:  a = yy;       b = t->month; c = t->day; break;
        case 3:  a = t->day;   b = t->month; c = yy;     sep = '.'; break;
        case 4:  a = yy;       b = t->month; c = t->day; sep = '-'; break;
        default: a = t->day;   b = t->month; c = yy;     break;
    }
    put2(st.date, a);
    st.date[2] = sep;
    put2(st.date + 3, b);
    st.date[5] = sep;
    put2(st.date + 6, c);
    st.date[8] = '\0';
}

static void update_clock(const nmea_time_t* t)
{
    civil_time_t local;
    bool         date_valid;
    if (!display_clock_next_pps(&clock, t, (int32_t)utc_offset_h * 3600, &local, &date_valid)) {
        return;
    }
    put2(st.time, local.hour);
    st.time[2] = ':';
    put2(st.time + 3, local.minute);
    st.time[5] = ':';
    put2(st.time + 6, local.second);
    st.time[8] = '\0';
    if (date_valid) {
        format_date(&local);
    }
}

static void handle_gga(const nmea_gga_t* g)
{
    update_clock(&g->time);
    st.fix_quality = g->fix_quality;
    st.sats        = g->num_sats;
    st.hdop_valid  = g->hdop_valid;
    st.hdop_centi  = g->hdop_centi;
    st.position_valid = g->position_valid;
    if (g->position_valid) {
        st.lat_e7 = g->lat_e7;
        st.lon_e7 = g->lon_e7;
        maidenhead_locator(g->lat_e7, g->lon_e7, st.locator);
    } else {
        st.locator[0] = '\0';
    }
    st.altitude_valid = g->altitude_valid;
    st.altitude_dm    = g->altitude_dm;
    if (g->fix_quality > 0) {
        st.last_fix_ms = system_ms();
    }
}

static void detect_model(const char* text)
{
    if (st.model != GNSS_MODEL_UNKNOWN) return;
    if (strstr(text, "AT6558F-5N")) st.model = GNSS_MODEL_ATGM336H;
    else if (strstr(text, "HW UBX-G")) st.model = GNSS_MODEL_NEO6M;
    else if (strstr(text, "HW UBX 9")) st.model = GNSS_MODEL_NEOM9N;
}

static void parse_line(void)
{
    nmea_sentence_t s;
    if (nmea_split(line, &s) != NMEA_OK) {
        st.errors++;
        return;
    }
    st.sentences++;
    st.last_sentence_ms = system_ms();

    nmea_gga_t  gga;
    nmea_rmc_t  rmc;
    const char* text;
    if (nmea_parse_gga(&s, &gga)) {
        handle_gga(&gga);
    } else if (nmea_parse_rmc(&s, &rmc)) {
        display_clock_set_date(&clock, &rmc.date, &rmc.time);
        update_clock(&rmc.time);
    } else if ((text = nmea_txt_text(&s)) != NULL) {
        detect_model(text);
    }
}

void gnss_poll(void)
{
    uint8_t buf[64];
    size_t  n;

    // Receiver -> parser and host
    while ((n = uart_read(UART_GPS, buf, sizeof(buf))) > 0) {
        uart_write(UART_HOST, buf, n);
        host_at_line_start = (buf[n - 1] == '\n');
        for (size_t i = 0; i < n; i++) {
            const char c = (char)buf[i];
            if (c == '\n') {
                if (!line_overflow) {
                    line[line_len] = '\0';
                    parse_line();
                }
                line_len      = 0;
                line_overflow = false;
            } else if (line_len < LINE_MAX - 1) {
                line[line_len++] = c;
            } else {
                line_overflow = true;
            }
        }
    }
    flush_host_queue();

    // Host -> receiver (configuration tools), except queries addressed to us
    char           fwd[HOST_FILTER_LINE_MAX + 1];
    const uint32_t now_ms = system_ms();
    while ((n = uart_read(UART_HOST, buf, sizeof(buf))) > 0) {
        for (size_t i = 0; i < n; i++) {
            const char*  query;
            const size_t k = host_filter_byte(&host_filter, (char)buf[i], now_ms, fwd, &query);
            uart_write(UART_GPS, (const uint8_t*)fwd, k);
            if (query && status_is_id_query(query)) {
                id_query = true;
            }
        }
    }
    n = host_filter_poll(&host_filter, now_ms, fwd);
    uart_write(UART_GPS, (const uint8_t*)fwd, n);
    uart_poll(UART_GPS);
    uart_poll(UART_HOST);

    // No valid sentence for a while: restart the UARTs at the configured rate
    const uint32_t now  = system_ms();
    const uint32_t last = st.last_sentence_ms > last_reconfigure_ms ? st.last_sentence_ms : last_reconfigure_ms;
    if (now - last > RECONFIGURE_MS) {
        uart_init(UART_GPS, baud_rate);
        uart_init(UART_HOST, baud_rate);
        last_reconfigure_ms = now;
    }
}

void gnss_set_baud(uint32_t baud)
{
    // ATGM336H: $PCAS01,n with n = 1..5 for 9600..115200, then save ($PCAS00)
    static const struct {
        uint32_t    baud;
        const char* cmd;
    } atgm[] = {
        { 9600, "$PCAS01,1*1D\r\n" },  { 19200, "$PCAS01,2*1E\r\n" },  { 38400, "$PCAS01,3*1F\r\n" },
        { 57600, "$PCAS01,4*18\r\n" }, { 115200, "$PCAS01,5*19\r\n" },
    };
    if (st.model == GNSS_MODEL_ATGM336H) {
        for (unsigned i = 0; i < sizeof(atgm) / sizeof(atgm[0]); i++) {
            if (atgm[i].baud == baud) {
                uart_write(UART_GPS, (const uint8_t*)atgm[i].cmd, strlen(atgm[i].cmd));
                while (!uart_tx_idle(UART_GPS)) uart_poll(UART_GPS);
                delay_ms(50); // let the module switch before the save command
                uart_set_baud(UART_GPS, baud);
                uart_write(UART_GPS, (const uint8_t*)"$PCAS00*01\r\n", 12);
                while (!uart_tx_idle(UART_GPS)) uart_poll(UART_GPS);
                break;
            }
        }
    }
    baud_rate = baud;
    uart_set_baud(UART_GPS, baud);
    uart_set_baud(UART_HOST, baud);
}
