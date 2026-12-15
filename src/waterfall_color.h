#ifndef WATERFALL_COLOR_H
#define WATERFALL_COLOR_H
#include <glib.h>
#include <stdint.h>

static inline int waterfall_compare_power(const void *a,const void *b) {
    float x=*(const float *)a, y=*(const float *)b;
    return (x>y)-(x<y);
}

static inline uint32_t waterfall_color(double level) {
    double t=CLAMP(level,0.,1.);
    unsigned r=255*CLAMP(3*t-1.5,0.,1.);
    unsigned g=255*CLAMP(3*t-.5,0.,1.);
    unsigned b=255*CLAMP(3*t,0.,1.)*(1-CLAMP(3*t-2,0.,1.));
    return (r<<16)|(g<<8)|b;
}
#endif
