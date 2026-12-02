#include "vsb.h"
#include <math.h>

/* Inverse transform of a one-sided rectangular channel whose lower edge is
 * averaged over +/-750 kHz. The resulting Nyquist slope gives complementary
 * gains to the overlapping sidebands near the video carrier. */
IFFilter *amatv_vsb_create(double rate,double bandwidth,double video_limit) {
    IFFilter *f=if_filter_create(rate,bandwidth);
    if (!f) return NULL;
    IQ taps[257];
    double upper=fmin(video_limit,bandwidth*.5)/rate;
    double slope=fmin(750000,bandwidth*.5)/rate;
    for (int j=0;j<257;++j) {
        int k=j-128;
        double w=.42-.5*cos(2*PI*j/256)+.08*cos(4*PI*j/256);
        double t=2*PI*k;
        taps[j]=k ? (IQ){w*sin(t*upper)/t,w*(sin(t*slope)/(t*slope)-cos(t*upper))/t} :
                    (IQ){upper,0};
    }
    if (if_filter_set_taps(f,taps,257)) { if_filter_destroy(f); return NULL; }
    return f;
}
