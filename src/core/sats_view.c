#include "sats_view.h"

#include <string.h>

void sats_view_init(sats_view_t* v) { memset(v, 0, sizeof(*v)); }

// Moves the window forward to now: current becomes previous (or both are
// cleared after a longer gap)
static void advance(sats_view_t* v, uint32_t now_ms)
{
    const uint32_t epoch = now_ms / SATS_WINDOW_MS;
    if (!v->started) {
        v->started = true;
        v->epoch   = epoch;
        return;
    }
    const uint32_t gap = epoch - v->epoch;
    if (gap == 0) {
        return;
    }
    sats_set_t* sets[2] = { &v->view, &v->used };
    for (int k = 0; k < 2; k++) {
        sats_set_t* s = sets[k];
        if (gap == 1) {
            memcpy(s->bits[1], s->bits[0], sizeof(s->bits[0]));
            s->any[1] = s->any[0];
        } else {
            memset(s->bits[1], 0, sizeof(s->bits[1]));
            s->any[1] = false;
        }
        memset(s->bits[0], 0, sizeof(s->bits[0]));
        s->any[0] = false;
    }
    v->epoch = epoch;
}

static int system_of_talker(const char* t)
{
    if (t[0] == 'G' && t[1] == 'P') return SATS_GPS;
    if (t[0] == 'G' && t[1] == 'L') return SATS_GLONASS;
    if (t[0] == 'G' && t[1] == 'A') return SATS_GALILEO;
    if ((t[0] == 'G' && t[1] == 'B') || (t[0] == 'B' && t[1] == 'D')) return SATS_BEIDOU;
    if (t[0] == 'G' && t[1] == 'Q') return SATS_QZSS;
    if (t[0] == 'G' && t[1] == 'I') return SATS_NAVIC;
    return SATS_UNKNOWN; // GN and others
}

// NMEA 4.10+ system ID (GSA field 18): 1 GPS, 2 GLONASS, 3 Galileo,
// 4 BeiDou, 5 QZSS, 6 NavIC
static int system_of_id(int32_t id)
{
    static const int map[] = { SATS_UNKNOWN, SATS_GPS,  SATS_GLONASS, SATS_GALILEO,
                               SATS_BEIDOU,  SATS_QZSS, SATS_NAVIC };
    return (id >= 1 && id <= 6) ? map[id] : SATS_UNKNOWN;
}

static void mark(sats_set_t* s, int sys, const char* field)
{
    int32_t id;
    if (field[0] && nmea_parse_fixed(field, 0, &id) && id >= 1 && id <= 511) {
        s->bits[0][sys][id >> 5] |= 1u << (id & 31);
    }
}

bool sats_view_update(sats_view_t* v, const nmea_sentence_t* s, uint32_t now_ms)
{
    if (nmea_is_type(s, "GSV") && s->count >= 4) {
        // $ttGSV,<msgs>,<msg>,<in view>{,<sv>,<elev>,<az>,<cno>}[,<signal>]
        advance(v, now_ms);
        const int sys = system_of_talker(s->field[0]);
        for (unsigned f = 4; f + 3 < s->count; f += 4) {
            mark(&v->view, sys, s->field[f]);
        }
        v->view.any[0] = true;
        return true;
    }
    if (nmea_is_type(s, "GSA") && s->count >= 15) {
        // $ttGSA,<mode>,<fix>,<sv1>..<sv12>,<pdop>,<hdop>,<vdop>[,<system id>]
        advance(v, now_ms);
        int     sys = system_of_talker(s->field[0]);
        int32_t id;
        if (s->count >= 19 && nmea_parse_fixed(s->field[18], 0, &id)) {
            sys = system_of_id(id);
        }
        for (unsigned f = 3; f < 15; f++) {
            mark(&v->used, sys, s->field[f]);
        }
        v->used.any[0] = true;
        return true;
    }
    return false;
}

static int popcount32(uint32_t x)
{
    int n = 0;
    for (; x; x &= x - 1u) n++;
    return n;
}

static int count_system(const sats_set_t* s, int sys)
{
    int n = 0;
    for (int w = 0; w < 16; w++) {
        n += popcount32(s->bits[0][sys][w] | s->bits[1][sys][w]);
    }
    return n;
}

static int count(sats_view_t* v, sats_set_t* s, uint32_t now_ms)
{
    advance(v, now_ms);
    if (!s->any[0] && !s->any[1]) {
        return -1;
    }
    int known = 0;
    for (int sys = 0; sys < SATS_UNKNOWN; sys++) {
        known += count_system(s, sys);
    }
    // Satellites without a constellation (talker GN) only if nothing else
    // is known, as they are the same satellites again otherwise
    return known > 0 ? known : count_system(s, SATS_UNKNOWN);
}

int sats_view_total(sats_view_t* v, uint32_t now_ms) { return count(v, &v->view, now_ms); }

int sats_view_used(sats_view_t* v, uint32_t now_ms) { return count(v, &v->used, now_ms); }
