#include "stereo.h"
#include <math.h>

void oirt_stereo_init(OirtStereo *s) {
    *s=(OirtStereo){0};
    for (unsigned k=0;k<960;k++) s->sine[k]=sin(6.283185307179586*k/960);
}

double oirt_difference(OirtStereo *s,double multiplex,double *blend) {
    unsigned phase=s->phase;
    s->phase=(phase+125)%960;
    double sn=s->sine[phase], cs=s->sine[(phase+240)%960];
    /* Isolate the residual carrier from the two audio sidebands. */
    const double beta=.0004;
    s->i+=beta*(multiplex*sn-s->i);
    s->q+=beta*(multiplex*cs-s->q);
    s->filtered_i+=beta*(s->i-s->filtered_i);
    s->filtered_q+=beta*(s->q-s->filtered_q);
    double power=s->filtered_i*s->filtered_i+s->filtered_q*s->filtered_q;
    *blend=fmin(1.,fmax(0.,(power-.0001)/.0003));
    double carrier=(sn*s->filtered_i+cs*s->filtered_q)/sqrt(fmax(power,1e-12));
    double difference=2*multiplex*carrier;
    /* Remove the demodulated carrier, then invert ITU-R BS.450-4 K(f).
       1/K = 1 + 4/(1+j*0.0064*f_Hz), a shelf with a 156.25 Hz pole. */
    s->dc+=.00008*(difference-s->dc);
    difference-=s->dc;
    s->shelf+=.00408226*(difference-s->shelf);
    return *blend*(difference+4*s->shelf);
}
