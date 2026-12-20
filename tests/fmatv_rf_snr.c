#include "../components/fmatv/analog/iq_power.h"
#include <assert.h>
#include <stdio.h>

static double uniform(void) {
    static uint32_t seed=831;
    seed=1664525u*seed+1013904223u;
    return (seed+.5)/4294967296.;
}

static double measure(double db,double gain) {
    IQ block[32768];
    FmMoments m={0};
    double reading=NAN;
    double carrier=pow(10,db/20);
    for (unsigned j=0;j<138;j++) {
        /* Only the samples the estimator reads need synthesising. */
        for (size_t i=0;i<32768;i+=17) {
            double phase=2*PI*uniform(),noise_phase=2*PI*uniform();
            double noise=sqrt(-log(uniform()));
            block[i]=(IQ){gain*(carrier*cos(phase)+noise*cos(noise_phase)),
                          gain*(carrier*sin(phase)+noise*sin(noise_phase))};
        }
        reading=fm_rf_snr(&m,block,32768,18e6,reading);
        if (j<137) assert(isnan(reading));
    }
    return reading;
}

int main(void) {
    double levels[]={0,5,12.5,20,30};
    for(size_t i=0;i<sizeof(levels)/sizeof(levels[0]);i++) {
        double db=levels[i],a=measure(db,.01),b=measure(db,.001);
        printf("RF SNR %.1f dB: %.2f / %.2f dB\n",db,a,b);
        assert(fabs(a-db)<.25 && fabs(b-db)<.25);
    }
    assert(isnan(measure(-INFINITY,.1)));
    assert(isnan(measure(0,0)));
}
