#ifndef AMATV_CARRIER_H
#define AMATV_CARRIER_H
#include "../fmatv/analog/atv.h"
#include <fftw3.h>

/* Track the residual picture carrier, independently of the colour subcarrier. */
typedef struct {
    double c,s,step_c,step_s,phase_step,coarse_step;
    double sum_i,sum_q,sum_power;
    unsigned length,count,good;
    int locked;
    unsigned decimation;
    fftwf_complex spectrum[256];
    fftwf_plan fft;
} AmCarrier;
void am_carrier_init(AmCarrier *p,double rate);
void am_carrier_acquire(AmCarrier *p,const IQ *iq,size_t count);
float am_carrier_detect(AmCarrier *p,IQ sample);
#endif
