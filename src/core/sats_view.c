#include "sats_view.h"

#include <string.h>

void sats_view_init(sats_view_t* v) { memset(v, 0, sizeof(*v)); }

static bool fresh(const sats_view_slot_t* e, uint32_t now_ms)
{
    return e->used && now_ms - e->ms <= SATS_VIEW_MAX_AGE_MS;
}

bool sats_view_update(sats_view_t* v, const nmea_sentence_t* s, uint32_t now_ms)
{
    // $ttGSV,<messages>,<message no>,<in view>{,<sv>,<elev>,<az>,<cno>}[,<signal>]
    if (!nmea_is_type(s, "GSV") || s->count < 4) {
        return false;
    }
    int32_t n;
    if (!nmea_parse_fixed(s->field[3], 0, &n) || n < 0 || n > 255) {
        return false;
    }
    const char* talker = s->field[0];
    // Satellite blocks are 4 fields; one extra field is the signal ID
    const char signal = ((s->count - 4u) % 4u == 1u) ? s->field[s->count - 1u][0] : '\0';

    sats_view_slot_t* slot = NULL;
    for (int i = 0; i < SATS_VIEW_SLOTS && !slot; i++) {
        sats_view_slot_t* e = &v->slot[i];
        if (e->used && e->talker[0] == talker[0] && e->talker[1] == talker[1] && e->signal == signal) {
            slot = e;
        }
    }
    for (int i = 0; i < SATS_VIEW_SLOTS && !slot; i++) {
        if (!fresh(&v->slot[i], now_ms)) {
            slot = &v->slot[i]; // free or stale
        }
    }
    if (!slot) {
        return false; // more talker/signal sets than slots
    }
    slot->talker[0] = talker[0];
    slot->talker[1] = talker[1];
    slot->signal    = signal;
    slot->count     = (uint8_t)n;
    slot->ms        = now_ms;
    slot->used      = true;
    return true;
}

int sats_view_total(const sats_view_t* v, uint32_t now_ms)
{
    int  total = 0;
    bool any   = false;
    for (int i = 0; i < SATS_VIEW_SLOTS; i++) {
        const sats_view_slot_t* e = &v->slot[i];
        if (!fresh(e, now_ms)) {
            continue;
        }
        any = true;
        // Count each talker once: at its first fresh slot, take the maximum
        bool first = true;
        for (int j = 0; j < i; j++) {
            const sats_view_slot_t* f = &v->slot[j];
            if (fresh(f, now_ms) && f->talker[0] == e->talker[0] && f->talker[1] == e->talker[1]) {
                first = false;
            }
        }
        if (!first) {
            continue;
        }
        uint8_t max = e->count;
        for (int j = i + 1; j < SATS_VIEW_SLOTS; j++) {
            const sats_view_slot_t* f = &v->slot[j];
            if (fresh(f, now_ms) && f->talker[0] == e->talker[0] && f->talker[1] == e->talker[1] && f->count > max) {
                max = f->count;
            }
        }
        total += max;
    }
    return any ? total : -1;
}
