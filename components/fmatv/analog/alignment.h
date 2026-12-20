#ifndef ALIGNMENT_H
#define ALIGNMENT_H
#include "atv.h"
typedef struct Alignment Alignment;
Alignment *alignment_create(double rate, double bandwidth, double deviation, int invert, size_t capacity);
/* Full-rate video branch; raw_composite bypasses the monochrome low-pass. */
Alignment *alignment_create_video(double rate, double bandwidth, double deviation, int invert, size_t capacity, int raw_composite);
/* Single caller; submit copies IQ. Exactly one outstanding block is allowed.
 * wait returns the held demodulated guide, valid until the next submit/reset. */
int alignment_submit(Alignment *a, const IQ *iq, size_t n);
/* Pipelined caller may queue one successor before consuming the preceding
 * result. After submitting a successor, previous returns its predecessor.
 * Consume the returned buffer before the next queue call reuses its slot. */
int alignment_queue(Alignment *a, const IQ *iq, size_t n);
const float *alignment_previous(Alignment *a, double *power, uint32_t *measured_at);
const float *alignment_wait(Alignment *a);
/* Latest 250 ms RF SNR estimate inside the video IF, before FM detection. */
double alignment_rf_snr(Alignment *a);
/* IQ power after the bandwidth filter, excluding DC, before FM;
 * NaN until first measurement. Independent of the FM DC-blocker setting.
 * Same single caller as submit/wait; waits for the outstanding block. */
double alignment_if_power(Alignment *a, uint32_t *measured_at);
/* Optional consumer of full-rate FM0 audio baseband on the video worker.
 * Samples are valid only during the callback, before video de-emphasis.
 * Set only from the submitting thread; waits for any outstanding block. */
void alignment_set_consumer(Alignment *a, void (*consume)(void *, const float *, size_t), void *opaque);
/* Enable linear-phase video correction after the raw audio consumer. */
int alignment_set_deemphasis(Alignment *a);
/* Optional 10 Hz IQ DC rejection before FM, after the IF power measurement.
 * Waits for the outstanding job; preserved and reinitialized by reset. */
void alignment_set_dc_block(Alignment *a,int enabled);
void alignment_set_fm_mode(Alignment *a, int mode, int invert);
void alignment_reset(Alignment *a, int invert);
void alignment_destroy(Alignment *a);
#endif
