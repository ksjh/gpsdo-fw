#include "core/sats_view.h"
#include "test.h"

#include <stdio.h>

// Builds a sentence with a valid checksum and feeds it
static bool feed(sats_view_t* v, const char* body, uint32_t ms)
{
    char    line[128];
    uint8_t ck = 0;
    for (const char* p = body; *p; p++) ck ^= (uint8_t)*p;
    snprintf(line, sizeof(line), "$%s*%02X", body, ck);
    nmea_sentence_t s;
    CHECK(nmea_split(line, &s) == NMEA_OK);
    return sats_view_update(v, &s, ms);
}

int main(void)
{
    sats_view_t v;
    sats_view_init(&v);
    CHECK_EQ_INT(sats_view_total(&v, 0), -1);

    // NMEA 4.0 style: no signal ID; second message of a set repeats the total
    CHECK(feed(&v, "GPGSV,3,1,11,02,45,123,40,05,30,200,38,07,10,050,,09,60,300,45", 1000));
    CHECK(feed(&v, "GPGSV,3,2,11,13,20,100,30,15,15,250,,18,70,010,42,20,05,180,", 1000));
    CHECK(feed(&v, "GLGSV,2,1,07,65,40,100,35,66,20,150,30,72,10,300,,74,50,060,41", 1000));
    CHECK(feed(&v, "GAGSV,1,1,04,02,30,090,33,11,45,200,40,12,15,330,,25,60,010,44", 1000));
    CHECK_EQ_INT(sats_view_total(&v, 1000), 11 + 7 + 4);

    // Not a GSV sentence: ignored
    CHECK(!feed(&v, "GNGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,", 1000));

    // NMEA 4.10 style with signal IDs: GPS L1 (1) 11, L5 (8) 6 -> max 11
    sats_view_init(&v);
    CHECK(feed(&v, "GPGSV,1,1,11,02,45,123,40,05,30,200,38,07,10,050,,09,60,300,45,1", 2000));
    CHECK(feed(&v, "GPGSV,1,1,06,02,45,123,40,05,30,200,38,09,60,300,45,13,20,100,30,8", 2000));
    CHECK(feed(&v, "GAGSV,1,1,05,02,30,090,33,11,45,200,40,12,15,330,,25,60,010,44,7", 2000));
    CHECK(feed(&v, "GAGSV,1,1,04,02,30,090,33,11,45,200,40,12,15,330,,25,60,010,44,1", 2000));
    CHECK_EQ_INT(sats_view_total(&v, 2000), 11 + 5);

    // A talker that stops reporting ages out
    CHECK(feed(&v, "GPGSV,1,1,12,02,45,123,40,05,30,200,38,07,10,050,,09,60,300,45,1", 6000));
    CHECK(feed(&v, "GPGSV,1,1,07,02,45,123,40,05,30,200,38,09,60,300,45,13,20,100,30,8", 6000));
    CHECK_EQ_INT(sats_view_total(&v, 6000), 12 + 5); // Galileo still 4 s old
    CHECK_EQ_INT(sats_view_total(&v, 7500), 12);     // Galileo 5.5 s old: gone
    CHECK_EQ_INT(sats_view_total(&v, 20000), -1);

    // Empty GSV (no satellites in view) counts as 0, not as unknown
    sats_view_init(&v);
    CHECK(feed(&v, "GPGSV,1,1,00", 100));
    CHECK_EQ_INT(sats_view_total(&v, 100), 0);

    return TEST_RESULT();
}
