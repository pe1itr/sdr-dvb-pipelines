#include "wbfm_splatter.h"
#include <fftw3.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Half-overlapping periodic Hann windows sum to unity. Estimate each FM
 * neighbour from its own side of the spectrum. Alternate a constant-envelope
 * FM constraint in time with the measured, uncontaminated bins in frequency
 * to extrapolate sidebands into the wanted channel. */
struct WbfmSplatter {
    int n, pos;
    double rate;
    double average_power[5], averaging;
    float *window;
    fftwf_complex *input, *output, *spectrum, *estimate, *time;
    fftwf_plan forward, inverse;
};

void wbfm_splatter_destroy(WbfmSplatter *s) {
    if (!s) return;
    if (s->forward) fftwf_destroy_plan(s->forward);
    if (s->inverse) fftwf_destroy_plan(s->inverse);
    fftwf_free(s->input); fftwf_free(s->output); fftwf_free(s->spectrum);
    fftwf_free(s->estimate); fftwf_free(s->time); free(s->window); free(s);
}

WbfmSplatter *wbfm_splatter_create(double rate) {
    WbfmSplatter *s=calloc(1,sizeof(*s));
    if (!s) return NULL;
    s->rate=rate;
    int n=256;
    while (n<rate/1200) n*=2;
    s->n=n;
    s->averaging=-expm1(-.5*n/(rate*.012));
    s->window=malloc(n*sizeof(float));
    s->input=fftwf_alloc_complex(n); s->output=fftwf_alloc_complex(n);
    s->spectrum=fftwf_alloc_complex(n); s->estimate=fftwf_alloc_complex(n);
    s->time=fftwf_alloc_complex(n);
    if (!s->window || !s->input || !s->output || !s->spectrum || !s->estimate || !s->time) goto fail;
    s->forward=fftwf_plan_dft_1d(n,s->time,s->estimate,FFTW_FORWARD,FFTW_ESTIMATE);
    s->inverse=fftwf_plan_dft_1d(n,s->estimate,s->time,FFTW_BACKWARD,FFTW_ESTIMATE);
    if (!s->forward || !s->inverse) goto fail;
    for (int i=0;i<n;i++) s->window[i]=.5-.5*cos(6.283185307179586*i/n);
    memset(s->input,0,n*sizeof(*s->input)); memset(s->output,0,n*sizeof(*s->output));
    return s;
fail:
    wbfm_splatter_destroy(s); return NULL;
}

static int bin(const WbfmSplatter *s,int hz) {
    return (int)lrint(hz*s->n/s->rate);
}

static double band_power(const WbfmSplatter *s,int center) {
    double power=0;
    for (int k=bin(s,center-32000);k<=bin(s,center+32000);k++) {
        const float *v=s->spectrum[k & (s->n-1)];
        power+=(double)v[0]*v[0]+(double)v[1]*v[1];
    }
    return power;
}

static void subtract_neighbor(WbfmSplatter *s,int center) {
    int n=s->n,sign=center<0 ? -1 : 1;
    /* Keep the outer sideband and the inner part nearest the neighbour.
     * The wanted station is at zero on both sides of this calculation. */
    int low=bin(s,abs(center)-65000),high=bin(s,abs(center)+85000);
    memset(s->estimate,0,n*sizeof(*s->estimate));
    double energy=0;
    for (int k=low;k<=high;k++) {
        int j=(sign*k)&(n-1);
        memcpy(s->estimate[j],s->spectrum[j],sizeof(*s->estimate));
        energy+=(double)s->estimate[j][0]*s->estimate[j][0]+(double)s->estimate[j][1]*s->estimate[j][1];
    }
    float amplitude=sqrt(energy/(.375*n*(double)n));
    for (int pass=0;pass<5;pass++) {
        fftwf_execute(s->inverse);
        for (int i=0;i<n;i++) {
            float re=s->time[i][0],im=s->time[i][1];
            float scale=amplitude*s->window[i]/fmaxf(sqrtf(re*re+im*im),1e-15f);
            s->time[i][0]=re*scale; s->time[i][1]=im*scale;
        }
        if (pass==4) break;
        fftwf_execute(s->forward);
        for (int k=low;k<=high;k++) {
            int j=(sign*k)&(n-1);
            memcpy(s->estimate[j],s->spectrum[j],sizeof(*s->estimate));
        }
    }
    for (int i=0;i<n;i++) for (int c=0;c<2;c++) s->output[i][c]-=s->time[i][c];
}

static void frame(WbfmSplatter *s,unsigned channels) {
    int n=s->n,half=n/2;
    memmove(s->output,s->output+half,half*sizeof(*s->output));
    memset(s->output+half,0,half*sizeof(*s->output));
    for (int i=0;i<n;i++) for (int c=0;c<2;c++) {
        s->time[i][c]=s->input[i][c]*s->window[i];
        s->output[i][c]+=s->time[i][c];
    }
    fftwf_execute(s->forward);
    memcpy(s->spectrum,s->estimate,n*sizeof(*s->estimate));
    /* Average over modulation cycles so a loud note on the wanted
     * station does not suddenly look like a new neighbour. */
    for (int channel=-2;channel<=2;channel++) {
        int center=channel*100000;
        if (channel && !(channels & (1u<<(channel+2)))) {
            s->average_power[channel+2]=0;
            continue;
        }
        double *avg=&s->average_power[channel+2];
        *avg+=s->averaging*(band_power(s,center)-*avg);
    }
    for (int side=-1;side<=1;side+=2) {
        int best=0;
        double peak=4*s->average_power[2];
        for (int channel=1;channel<=2;channel++) {
            double power=s->average_power[2+side*channel];
            if (power>peak) { peak=power; best=side*channel*100000; }
        }
        if (best) subtract_neighbor(s,best);
    }
    memcpy(s->input,s->input+half,half*sizeof(*s->input));
}

void wbfm_splatter_process(WbfmSplatter *s,float *iq,size_t samples,unsigned channels) {
    int half=s->n/2;
    while (samples) {
        size_t count=(size_t)(half-s->pos);
        if (count>samples) count=samples;
        memcpy(s->input+half+s->pos,iq,count*sizeof(*s->input));
        memcpy(iq,s->output+s->pos,count*sizeof(*s->output));
        s->pos+=(int)count; samples-=count; iq+=2*count;
        if (s->pos==half) { frame(s,channels); s->pos=0; }
    }
}
