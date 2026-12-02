#include "secam.h"
#include "../fmatv/analog/atv.h"
#include "../fmatv/analog/fm_math.h"
#include <stdlib.h>
#include <math.h>

struct Secam {
    double rate,c,s,dc,ds;
    float alpha,i[4],q[4],last_i,last_q,luma,y_alpha;
    float lf_alpha,lf_state,difference,last[2][WIDTH];
    double ident_sum;
    unsigned ident_count, streak;
    int channel,previous,classified;
    uint64_t line,last_ident;
};

Secam *secam_create(double rate) {
    Secam *s=calloc(1,sizeof(*s));
    if (!s) return NULL;
    s->rate=rate; s->c=1; s->previous=-1;
    double step=2*PI*4328125/rate;
    s->dc=cos(step); s->ds=sin(step);
    s->alpha=1-exp(-2*PI*1.35e6/rate);
    s->y_alpha=1-exp(-2*PI*1.4e6/rate);
    s->lf_alpha=1-exp(-2*PI*85000/rate);
    return s;
}

void secam_sample(void *opaque,float sample,uint64_t tick,uint64_t line,int have_line) {
    Secam *s=opaque;
    double c=s->c;
    float i=sample*c,q=-sample*s->s;
    s->c=c*s->dc-s->s*s->ds;
    s->s=s->s*s->dc+c*s->ds;
    s->luma+=s->y_alpha*(sample-s->luma);
    for (int k=0;k<4;k++) {
        s->i[k]+=s->alpha*(i-s->i[k]); s->q[k]+=s->alpha*(q-s->q[k]);
        i=s->i[k]; q=s->q[k];
    }
    float hz=fm_atan2f(q*s->last_i-i*s->last_q,i*s->last_i+q*s->last_q)*(s->rate/(2*PI));
    s->last_i=i; s->last_q=q;
    if (!have_line) return;
    if (line!=s->line) {
        s->previous=s->classified ? s->channel : -1;
        s->classified=0; s->ident_sum=0; s->ident_count=0; s->line=line;
    }
    double t=(tick-line)/s->rate;
    if (t>=6.8e-6 && t<9.5e-6 && i*i+q*q>1e-5) {
        s->ident_sum+=hz; ++s->ident_count;
    } else if (t>=9.5e-6 && !s->classified && s->ident_count) {
        double mean=s->ident_sum/s->ident_count;
        s->ident_count=0;
        if (fabs(fabs(mean)-78125)<55000) {
            s->channel=mean>0; /* Db 4.250 MHz, Dr 4.40625 MHz. */
            s->streak=s->previous==1-s->channel ? s->streak+1 : 1;
            s->classified=1;
            if (s->streak>=4) s->last_ident=tick;
        } else s->streak=0;
    }
    float deviation=s->channel ? (hz-78125)/(-280000.f*1.902f) :
                                 (hz+78125)/(230000.f*1.505f);
    s->lf_state+=s->lf_alpha*(deviation-s->lf_state);
    s->difference=s->lf_state+(deviation-s->lf_state)/3;
}
static unsigned component(float v) { return (unsigned)lrintf(fminf(1,fmaxf(0,v))*255); }

uint32_t secam_pixel(void *opaque,unsigned x) {
    Secam *s=opaque;
    float y=s->luma/.7f,r=0,b=0;
    if (s->classified) {
        s->last[s->channel][x]=s->difference;
        if (s->streak>=4) { r=s->last[1][x]; b=s->last[0][x]; }
    }
    return 0xff000000u | component(y+r)<<16 | component(y-(.299f*r+.114f*b)/.587f)<<8 | component(y+b);
}
uint64_t secam_last_ident(const Secam *s) { return s->last_ident; }
