#ifndef PLUTO_RX_H
#define PLUTO_RX_H
#include <stddef.h>
#include <stdint.h>
typedef struct {
    const char *pluto_uri, *ref;
    unsigned channel;
    size_t iio_buffer_samples;
    double rate, bandwidth, frequency, gain;
} PlutoConfig;
typedef struct PlutoSource PlutoSource;
PlutoSource *pluto_source_open(PlutoConfig *c);
int pluto_source_tune(PlutoSource *s, double *hz, double *gain);
int pluto_source_read(PlutoSource *s, int16_t *iq, size_t n);
void pluto_source_stop(PlutoSource *s);
void pluto_source_close(PlutoSource *s);
#endif
