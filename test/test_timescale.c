#include "core/timescale.h"
#include "test.h"

#include <math.h>

// Free-running 70 MHz counter with a frequency offset; GPS PPS edges at
// integer seconds plus jitter. Returns the 16-bit capture at second n.
static uint16_t capture_at(double n, double offset, double start_ticks)
{
    const double ticks = start_ticks + n * 70e6 * (1.0 + offset);
    return (uint16_t)((uint64_t)floor(ticks) & 0xFFFFu);
}

int main(void)
{
    // 70e6 mod 65536
    CHECK_EQ_INT(70000000 % 65536, 7552);

    // Exact phase deltas for offsets up to +-1 ppm and gaps up to 400 s
    const double offsets[] = { 0, 1e-6, -1e-6, 3.3e-9, -7e-7 };
    for (int i = 0; i < 5; i++) {
        for (uint32_t k = 1; k <= 400; k += 37) {
            const double   start = 12345.6;
            const uint16_t a     = capture_at(0, offsets[i], start);
            const uint16_t b     = capture_at(k, offsets[i], start);
            const double   truth = floor(start + k * 70e6 * (1 + offsets[i])) - floor(start) - k * 70e6;
            CHECK_EQ_INT(ts_phase_delta(b, a, k), (int64_t)truth);
        }
    }
    // Limit of the 16-bit range
    CHECK_EQ_INT(ts_phase_delta((uint16_t)(1000 + 7552 + 32767), 1000, 1), 32767);
    CHECK_EQ_INT(ts_phase_delta((uint16_t)(1000 + 7552 - 32768), 1000, 1), -32768);

    // Conversions
    CHECK_EQ_INT(ts_ticks_to_ps(1), 14286);
    CHECK_EQ_INT(ts_ticks_to_ps(7), 100000);
    CHECK_EQ_INT(ts_ticks_to_ps(-70000000), -1000000000000LL);
    CHECK_EQ_INT(ts_ps_to_ticks(100000), 7);
    CHECK_EQ_INT(ts_ps_to_ticks(-300000000000LL), -21000000);
    CHECK_EQ_INT(ts_ps_to_ticks(7142), 0);
    CHECK_EQ_INT(ts_ps_to_ticks(7143), 1);

    CHECK_EQ_INT(ts_wrap_second(35000000), 35000000);
    CHECK_EQ_INT(ts_wrap_second(35000001), -34999999);
    CHECK_EQ_INT(ts_wrap_second(-35000000), 35000000);
    CHECK_EQ_INT(ts_wrap_second(-1), -1);
    CHECK_EQ_INT(ts_wrap_second(140000005), 5);

    // Tracker: 1 ppm offset, absolute estimate correct
    ts_tracker_t tr;
    ts_tracker_reset(&tr);
    int64_t  phase;
    uint32_t secs;
    double   truth0 = 1234.0;
    ts_raw_t raw    = { capture_at(0, 1e-6, 5000), 1000, 1234, false };
    CHECK_EQ_INT(ts_track(&tr, &raw, &phase, &secs), TS_FIRST);
    CHECK_EQ_INT(phase, 1234);
    for (int n = 1; n <= 1000; n++) {
        const double truth = truth0 + floor(5000 + n * 70e6 * (1 + 1e-6)) - floor(5000) - n * 70e6;
        raw.cap16          = capture_at(n, 1e-6, 5000);
        raw.ms             = 1000 + (uint32_t)n * 1000 + (n % 7); // ms jitter
        raw.phase_abs_ticks = ts_wrap_second((int64_t)truth);
        const ts_result_t r = ts_track(&tr, &raw, &phase, &secs);
        if (r != TS_OK || phase != (int64_t)truth || secs != 1) {
            CHECK_EQ_INT(r, TS_OK);
            CHECK_EQ_INT(phase, (int64_t)truth);
            break;
        }
    }
    // 70000 ticks per 1000 s at 1 ppm: chain is unwrapped beyond any wrap of the abs estimate
    CHECK_EQ_INT(phase, 1234 + 70000);

    // Gap of 5 seconds
    raw.cap16  = capture_at(1005, 1e-6, 5000);
    raw.ms     = 1000 + 1005 * 1000;
    raw.phase_abs_ticks = ts_wrap_second(1234 + 70350);
    CHECK_EQ_INT(ts_track(&tr, &raw, &phase, &secs), TS_OK);
    CHECK_EQ_INT(secs, 5);
    CHECK_EQ_INT(phase, 1234 + 70350);

    // Double pulse within the same second is ignored
    raw.ms += 300;
    CHECK_EQ_INT(ts_track(&tr, &raw, &phase, &secs), TS_IGNORE);

    // Absolute estimate off by one 16-bit period (late interrupt): tolerated twice, resync on the third
    ts_tracker_reset(&tr);
    raw = (ts_raw_t){ 100, 0, 0, false };
    ts_track(&tr, &raw, &phase, &secs);
    for (int n = 1; n <= 3; n++) {
        raw.cap16           = (uint16_t)(100 + n * 7552);
        raw.ms              = (uint32_t)n * 1000;
        raw.phase_abs_ticks = 65536;
        const ts_result_t r = ts_track(&tr, &raw, &phase, &secs);
        CHECK_EQ_INT(r, n < 3 ? TS_OK : TS_FIRST);
    }
    CHECK_EQ_INT(phase, 65536);
    CHECK_EQ_INT(tr.resyncs, 1);

    // Overcapture forces a restart
    raw.overcapture = true;
    raw.ms += 1000;
    CHECK_EQ_INT(ts_track(&tr, &raw, &phase, &secs), TS_FIRST);

    // Phase step
    raw.overcapture = false;
    ts_tracker_step(&tr, -65536);
    raw.cap16 = (uint16_t)(raw.cap16 + 7552);
    raw.ms += 1000;
    raw.phase_abs_ticks = 0;
    CHECK_EQ_INT(ts_track(&tr, &raw, &phase, &secs), TS_OK);
    CHECK_EQ_INT(phase, 0);

    // Arming plan
    ts_arm_t a = ts_arm_plan(0x12345678u);
    CHECK_EQ_INT(a.wrap, 0x1234);
    CHECK_EQ_INT(a.compare, 0x5678);
    CHECK(!a.early);
    a = ts_arm_plan(0x12340010u);
    CHECK_EQ_INT(a.wrap, 0x1233);
    CHECK_EQ_INT(a.compare, 0x0010);
    CHECK(a.early);
    a = ts_arm_plan(0x00000005u); // wraps around the 16-bit period counter
    CHECK_EQ_INT(a.wrap, 0xFFFF);
    CHECK(a.early);

    return TEST_RESULT();
}
