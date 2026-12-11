/*
 * Satellites in view, from GSV sentences.
 *
 * Each talker (GP, GL, GA, GB/BD, GQ, ...) reports its satellites in view
 * in its own GSV set; field 3 is the total of that set. Since NMEA 4.10 a
 * talker sends one GSV set per signal (e.g. L1 and L5) with a signal ID as
 * last field, each with its own total, so the same satellite can appear in
 * several sets. The count per talker is therefore the maximum over its
 * signals, and the total is the sum over talkers. Entries older than
 * SATS_VIEW_MAX_AGE_MS are ignored (talker no longer reported).
 */
#ifndef SATS_VIEW_H
#define SATS_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "nmea.h"

#define SATS_VIEW_SLOTS      12
#define SATS_VIEW_MAX_AGE_MS 5000u

typedef struct {
    char     talker[2];
    char     signal;  // signal ID character, '\0' before NMEA 4.10
    uint8_t  count;   // satellites in view in this set
    uint32_t ms;      // when it was last reported
    bool     used;
} sats_view_slot_t;

typedef struct {
    sats_view_slot_t slot[SATS_VIEW_SLOTS];
} sats_view_t;

void sats_view_init(sats_view_t* v);

// Takes a GSV sentence (other sentences are ignored); returns true if used
bool sats_view_update(sats_view_t* v, const nmea_sentence_t* s, uint32_t now_ms);

// Satellites in view over all talkers; -1 if no GSV within the max age
int sats_view_total(const sats_view_t* v, uint32_t now_ms);

#endif
