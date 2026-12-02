#include "carrier.h"
#include <math.h>

void am_carrier_init(AmCarrier *p,double rate) {
    *p=(AmCarrier){.c=1,.step_c=1,.length=(unsigned)lround(rate*64e-6),.decimation=(unsigned)lround(rate/1e6)};
    p->fft=fftwf_plan_dft_1d(256,p->spectrum,p->spectrum,FFTW_FORWARD,FFTW_ESTIMATE);
}

/* Find a residual carrier within +/- one quarter of the decimated rate
 * (about 250 kHz). Average before decimation; the input is already VSB
 * filtered. The fine loop independently confirms phase lock. */
void am_carrier_acquire(AmCarrier *p,const IQ *iq,size_t count) {
    if (p->locked || !p->fft || count<256*p->decimation) return;
    for (unsigned k=0;k<256;k++) {
        float i=0,q=0;
        for (unsigned j=0;j<p->decimation;j++,iq++) { i+=iq->i; q+=iq->q; }
        float window=.5f-.5f*cosf((float)(2*PI*k/256));
        p->spectrum[k][0]=window*i; p->spectrum[k][1]=window*q;
    }
    fftwf_execute(p->fft);
    double sum=0,peak=0;
    int best=0;
    for (int k=-64;k<=64;k++) {
        int bin=(k+256)%256;
        double i=p->spectrum[bin][0],q=p->spectrum[bin][1],power=i*i+q*q;
        sum+=power;
        if (power>peak) { peak=power; best=k; }
    }
    if (peak<=.10*sum) return;
    p->coarse_step=2*PI*best/(256*p->decimation);
    if (fabs(p->phase_step-p->coarse_step)>PI/(256*p->decimation)) {
        p->phase_step=p->coarse_step;
        p->step_c=cos(p->phase_step); p->step_s=sin(p->phase_step);
        p->sum_i=p->sum_q=p->sum_power=0; p->count=p->good=0;
    }
}

float am_carrier_detect(AmCarrier *p,IQ sample) {
    double i=sample.i*p->c+sample.q*p->s;
    double q=sample.q*p->c-sample.i*p->s;
    p->sum_i+=i; p->sum_q+=q; p->sum_power+=i*i+q*q;
    double c=p->c*p->step_c-p->s*p->step_s;
    p->s=p->s*p->step_c+p->c*p->step_s; p->c=c;
    if (++p->count==p->length) {
        /* Estimate the phase of the carrier from a short coherent integration.
         * Reject windows dominated by noise or a deep fade. */
        double power=p->sum_i*p->sum_i+p->sum_q*p->sum_q;
        double error=atan2(p->sum_q,p->sum_i);
        int reliable=p->sum_power>1e-10*p->length && power>.25*p->length*p->sum_power;
        if (reliable) {
            double limit=1.5/p->length;
            p->phase_step=fmax(p->coarse_step-limit,fmin(p->coarse_step+limit,p->phase_step+.08*error/p->length));
            p->step_c=cos(p->phase_step); p->step_s=sin(p->phase_step);
            double phase=atan2(p->s,p->c)+.55*error;
            p->c=cos(phase); p->s=sin(phase);
        }
        if (reliable && fabs(error)<(p->locked ? .65 : .35)) {
            if (p->good<8) ++p->good;
            if (p->good==8) p->locked=1;
        } else {
            if (p->good) --p->good;
            if (!p->good || p->sum_power<=1e-10*p->length) p->locked=0;
        }
        p->sum_i=p->sum_q=p->sum_power=0; p->count=0;
    }
    return p->locked ? (float)i : sqrtf(sample.i*sample.i+sample.q*sample.q);
}
