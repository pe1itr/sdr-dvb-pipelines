#ifndef PZN_INTERNAL_H
#define PZN_INTERNAL_H
#include "pzn.h"
#include <stdio.h>
#define PI 3.14159265358979323846
// levels start at the first payload symbol, in canonical DX polarity.
void pzn_channel_decode_metrics(const PznMode *mode, const uint8_t *symbols, const float *levels,
                                uint8_t *frame, PznSoftSymbol *points, int (*forward)[64]);
void pzn_mer_dx(PznMer *mer, double level, int symbol);
void pzn_mer_qpsk(PznMer *mer, float complex point);
extern const uint32_t pzn_sync_word;
double pzn_rrc(double t);
typedef struct Pluto Pluto;
Pluto *pluto_open(const char *uri, long long lo, int rate, double gain);
int pluto_write(Pluto *p, const float complex *samples, int n);
int pluto_close(Pluto *p);
#endif
