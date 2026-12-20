#ifndef ATV_IQ_POWER_H
#define ATV_IQ_POWER_H
#include "atv.h"
#include <math.h>

/* Complex AC power: exclude the measured block's constant I/Q component.
 * Two passes avoid cancellation when a large DC offset hides a weak signal.
 * Inspect the samples without changing the demodulation/recording input. */
static inline double iq_ac_power_dbfs(const IQ *iq,size_t n)
{
    if(!n) return NAN;
    double mean_i=0,mean_q=0,power=0;
    for(size_t j=0;j<n;++j) { mean_i+=iq[j].i; mean_q+=iq[j].q; }
    mean_i/=n; mean_q/=n;
    for(size_t j=0;j<n;++j) {
        double i=iq[j].i-mean_i,q=iq[j].q-mean_q;
        power+=i*i+q*q;
    }
    return 10*log10(power/n+1e-16);
}

/* Constant-envelope FM plus circular Gaussian noise:
 * E(|IQ|^2)=S+N, E(|IQ|^4)=S^2+4SN+2N^2. Keep the carrier (no mean
 * subtraction). Sparse sampling limits cost at wide IF bandwidths. */
typedef struct {
    double second, fourth;
    uint64_t samples, elapsed;
} FmMoments;

static inline double fm_rf_snr(FmMoments *m,const IQ *iq,size_t n,double rate,double previous)
{
    for(size_t j=0;j<n;j+=17) {
        double i=iq[j].i,q=iq[j].q,p=i*i+q*q;
        m->second+=p;
        m->fourth+=p*p;
        ++m->samples;
    }
    m->elapsed+=n;
    if(m->elapsed<rate*.25) return previous;
    double total=m->second/m->samples;
    double signal2=2*total*total-m->fourth/m->samples;
    *m=(FmMoments){0};
    /* Reject noise-only fluctuations and an unresolved noise floor. */
    if(!(signal2>.04*total*total && signal2<(1-1e-8)*total*total)) return NAN;
    double signal=sqrt(signal2);
    return 10*log10(signal/(total-signal));
}
#endif
