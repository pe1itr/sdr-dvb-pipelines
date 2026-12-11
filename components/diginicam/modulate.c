#include "internal.h"
#include <math.h>

double pzn_rrc(double t) {
    const double a = .1;
    if (fabs(t) < 1e-10)
        return 1 + a * (4 / PI - 1);
    if (fabs(fabs(4 * a * t) - 1) < 1e-10)
        return a / sqrt(2) * ((1 + 2 / PI) * sin(PI / (4 * a)) + (1 - 2 / PI) * cos(PI / (4 * a)));
    return (sin(PI * t * (1 - a)) + 4 * a * t * cos(PI * t * (1 + a))) /
           (PI * t * (1 - 16 * a * a * t * t));
}
void pzn_shaper_init(PznShaper *s, const PznMode *m) {
    for (int p = 0; p < 256; p++)
        for (int j = -10; j <= 10; j++) {
            double t = p / 256. - j;
            // Gaussian smoothing of a one-symbol rectangle (BT = 0.5).
            double b = PI / sqrt(2 * log(2));
            s->taps[p][j + 10] = m->dx ? .5 * (erf(t * b) - erf((t - 1) * b)) : pzn_rrc(t) / 1.8;
        }
}
void pzn_modulate(PznShaper *s, const PznMode *m, const uint8_t *center, float complex *out) {
    static const float complex points[] = {1, -I, I, -1};
    static const int levels[] = {1, 3, -1, -3};
    int count = s->rate / 500;
    double step = (double)m->symbols / count;
    double angle = PI * (m->bitrate == 80 ? 2. / 7 : 1. / 3) * step;
    for (int i = 0; i < count; i++) {
        double pos = i * step;
        int whole = (int)pos, p = (int)((pos - whole) * 256);
        const uint8_t *sym = center + whole;
        const double *taps = s->taps[p] + 10;
        if (m->dx) {
            double level = 0;
            for (int j = -3; j <= 3; j++)
                level += levels[sym[j]] * taps[j];
            s->phase = remainder(s->phase + level * angle, 2 * PI);
            out[i] = s->amplitude * (cos(s->phase) + I * sin(s->phase));
        } else {
            double complex sample = 0;
            for (int j = -10; j <= 10; j++)
                sample += points[sym[j]] * taps[j];
            out[i] = s->amplitude * sample;
        }
    }
}
