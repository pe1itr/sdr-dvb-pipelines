#ifndef LINRAD_FM_DEMOD_H
#define LINRAD_FM_DEMOD_H
#include <stdint.h>
#include <stddef.h>

/* Interleaved float32 I,Q, matching UHD fc32 and Soapy CF32. */
typedef struct { float i, q; } IQ;
/* Independent FM state, with output held on the original IQ sample clock. */
typedef struct {
    float pi, pq, filtered, scale, alpha;
    unsigned stride;
    uint64_t tick, previous_tick;
    int valid, mode;
    IQ history[8];
    unsigned history_pos, history_count;
    IQ direct_delay[5];
    unsigned direct_pos;
    float hybrid_filtered;
} FMDemod;
void fm_demod_init(FMDemod *d, double rate, double deviation, int invert, unsigned stride);
void fm_demod_process(FMDemod *d, const IQ *iq, float *video, size_t n);
#endif
