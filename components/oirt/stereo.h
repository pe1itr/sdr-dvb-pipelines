#ifndef LINRAD_OIRT_STEREO_H
#define LINRAD_OIRT_STEREO_H

/* Polar stereo multiplex at 240 kHz. One oscillator period table is shared
   by the in-phase and quadrature detectors (125 cycles per 960 samples). */
typedef struct {
    double sine[960];
    unsigned phase;
    double i, q, filtered_i, filtered_q;
    double dc, shelf;
} OirtStereo;

void oirt_stereo_init(OirtStereo *s);
double oirt_difference(OirtStereo *s, double multiplex, double *blend);
#endif
