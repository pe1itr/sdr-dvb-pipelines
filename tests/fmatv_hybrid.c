/* Exercise the full-rate video discriminators without the separate sync IF. */
#include "../components/fmatv/analog/fm_demod.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

#define N 131072
static IQ input[N];
static float reference[N], output[N], split[N];
static const double tau=6.283185307179586;
static unsigned seed=17;

static double uniform(void)
{
    seed=1664525u*seed+1013904223u;
    return (seed+.5)/4294967296.;
}

static void generate(double noise)
{
    double phase=0;
    for(int j=0;j<N;++j) {
        reference[j]=.15*cos(tau*4433618.75*j/16e6)+.20*sin(tau*500000*j/16e6);
        phase+=reference[j]*tau/4;
        double radius=noise*sqrt(-log(uniform())), angle=tau*uniform();
        input[j]=(IQ){cos(phase)+radius*cos(angle),sin(phase)+radius*sin(angle)};
    }
}

static double measure(int mode)
{
    FMDemod d;
    fm_demod_init(&d,16e6,4e6,0,1);
    d.mode=mode;
    d.alpha=1; /* isolate the discriminator, before video filtering */
    FMDemod chunked=d;
    fm_demod_process(&d,input,output,N);
    for(int j=0;j<N;) {
        int n=1+j%31;
        if(n>N-j) n=N-j;
        fm_demod_process(&chunked,input+j,split+j,n);
        j+=n;
    }
    double sum=0;
    for(int j=0;j<N;++j) {
        assert(isfinite(output[j]) && fabs(output[j]-split[j])<1e-5);
        if(j<16) continue;
        double error=output[j]-reference[j-(mode ? 4 : 0)];
        sum+=error*error;
    }
    return sqrt(sum/(N-16));
}

int main(void)
{
    for(int i=0;i<4;++i) {
        double noise=(double[]){0,.25,.5,1}[i];
        generate(noise);
        double direct=measure(0), fft=measure(1), hybrid=measure(2);
        printf("IQ noise RMS %.2f   FM0 %.6f   FM1 %.6f   FM2 %.6f\n",noise,direct,fft,hybrid);
        if(!i) assert(hybrid<1e-5 && fft>.05);
        else assert(hybrid<direct);
    }
}
