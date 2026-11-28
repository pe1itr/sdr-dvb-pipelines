#ifndef WBFM_SPLATTER_H
#define WBFM_SPLATTER_H
#include <stddef.h>
#include "rx_limits.h"
typedef struct WbfmSplatter WbfmSplatter;
/* Channel indices -2,-1,+1,+2 denote 100 kHz steps from the dial.
 * Check both the digitized RF passband and the translated IQ spectrum. */
static inline unsigned wbfm_splatter_channels(const char *source,double rate,double offset) {
    unsigned channels=0;
    for (int channel=-2;channel<=2;channel++) {
        if (!channel) continue;
        double center=channel*100000.;
        if (rate>=2*(fabs(center)+100000) &&
            rx_bandwidth_fits(source,rate,offset+center,170000))
            channels|=1u<<(channel+2);
    }
    return channels;
}
WbfmSplatter *wbfm_splatter_create(double rate);
void wbfm_splatter_process(WbfmSplatter *s, float *iq, size_t samples,unsigned channels);
void wbfm_splatter_destroy(WbfmSplatter *s);
#endif
