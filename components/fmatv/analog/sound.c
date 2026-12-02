#include "sound.h"
#include <math.h>
#include "fm_math.h"
#include <stdlib.h>
#include <string.h>
#define PI 3.14159265358979323846
#define TAPS 257
struct Sound {
    double carrier, cutoff;
    double rate, cs, sn, c, s, output_phase;
    unsigned decimation, phase, pos, used;
    float alpha, re[4], im[4], old_re, old_im;
    float fir[TAPS], history[2*TAPS], output[256];
    double power, magnitude, frequency;
    float dc, deemphasis, gain;
    unsigned good;
    int valid, locked;
    SoundOutput sink;
    void *opaque;
};
int sound_enabled(double rate, double bandwidth)
{
    /* Leave room above 6 MHz for modulation and the video IF transition. */
    return rate>=14e6 && bandwidth>=14e6;
}
void sound_reset(Sound *s)
{
    double carrier=s->carrier, cutoff=s->cutoff;
    double rate=s->rate; SoundOutput sink=s->sink; void *opaque=s->opaque;
    memset(s,0,sizeof(*s)); s->rate=rate; s->sink=sink; s->opaque=opaque;
    s->carrier=carrier; s->cutoff=cutoff;
    s->c=1; s->cs=cos(2*PI*carrier/rate); s->sn=sin(2*PI*carrier/rate);
    s->decimation=(unsigned)floor(rate/500000);
    if(!s->decimation) s->decimation=1;
    s->alpha=1-exp(-2*PI*cutoff/rate);
    double intermediate=rate/s->decimation, sum=0;
    for(int k=0;k<TAPS;++k) {
        int x=k-TAPS/2;
        double sinc=x?sin(2*PI*16000/intermediate*x)/(PI*x):2*16000/intermediate;
        double window=.42-.5*cos(2*PI*k/(TAPS-1))+.08*cos(4*PI*k/(TAPS-1));
        s->fir[k]=sinc*window; sum+=s->fir[k];
    }
    for(int k=0;k<TAPS;++k) s->fir[k]/=sum;
}
static Sound *create_channel(double rate, double carrier, double cutoff, SoundOutput output, void *opaque)
{
    if(rate<=2*(carrier+cutoff) || !isfinite(rate)) return NULL;
    Sound *s=calloc(1,sizeof(*s));
    if(s) { s->rate=rate; s->carrier=carrier; s->cutoff=cutoff; s->sink=output; s->opaque=opaque; sound_reset(s); }
    return s;
}
void sound_process(void *opaque, const float *video, size_t n)
{
    sound_monitor(opaque,video,n,1);
}
static void process_channel(Sound *s,const float *video,const IQ *iq,size_t n,int playback)
{
    double intermediate=s->rate/s->decimation;
    const float fm_scale=intermediate/(2*PI*50000);
    const double stats=1-exp(-1/(intermediate*.020));
    for(size_t j=0;j<n;++j) {
        float v=iq ? iq[j].i : isfinite(video[j]) ? video[j] : 0;
        float re=v*s->c, im=-v*s->s;
        if(iq) { re+=iq[j].q*s->s; im+=iq[j].q*s->c; }
        double c=s->c*s->cs-s->s*s->sn;
        s->s=s->s*s->cs+s->c*s->sn; s->c=c;
        /* Four real poles per quadrature before decimation. The narrow
         * channel rejects video/chroma and the negative-frequency image. */
        for(unsigned k=0;k<4;++k) {
            s->re[k]+=s->alpha*(re-s->re[k]);
            s->im[k]+=s->alpha*(im-s->im[k]);
            re=s->re[k]; im=s->im[k];
        }
        if(++s->phase<s->decimation) continue;
        s->phase=0;
        double power=re*re+im*im;
        s->power+=stats*(power-s->power);
        s->magnitude+=stats*(sqrt(power)-s->magnitude);
        float fm=0;
        if(s->valid) fm=fm_atan2f(im*s->old_re-re*s->old_im,re*s->old_re+im*s->old_im)*fm_scale;
        s->old_re=re; s->old_im=im; s->valid=1;
        s->frequency+=stats*(fm-s->frequency);
        /* Noise has a fluctuating envelope; an FM carrier is almost constant.
         * Hysteresis prevents rapid switching near the detection threshold. */
        int present=s->power>1e-6 && s->magnitude*s->magnitude>(s->locked?.83:.90)*s->power && fabs(s->frequency)<1.5;
        if(present) { if(s->good<(unsigned)(intermediate*.020)) ++s->good; }
        else if(s->good) --s->good;
        if(s->good>=(unsigned)(intermediate*.020)) s->locked=1;
        if(!s->good) s->locked=0;
        /* Monitoring needs carrier statistics, but no PCM filtering. */
        if(!playback || !s->sink) continue;
        /* Mirror the delay line so both adjacent FIR windows are contiguous. */
        s->pos=s->pos?s->pos-1:TAPS-1;
        s->history[s->pos]=s->history[s->pos+TAPS]=fm;
        s->output_phase+=48000;
        if(s->output_phase<intermediate) continue;
        s->output_phase-=intermediate;
        /* Low-pass before resampling. Interpolate adjacent filtered instants
         * to retain an exact 48 kHz clock at arbitrary input sample rates. */
        double y=0, previous=0;
        const float *history=s->history+s->pos;
        for(unsigned k=0;k<TAPS-1;++k) {
            y+=s->fir[k]*history[k];
            previous+=s->fir[k]*history[k+1];
        }
        y+=(previous-y)*(s->output_phase/48000);
        s->dc+=.0039193f*(y-s->dc); /* 30 Hz DC blocker. */
        s->deemphasis+=.3407594f*(y-s->dc-s->deemphasis); /* 50 us. */
        /* Carrier detection is informational: keep weak signals and noise
         * audible while tuning. The playback mute remains user controlled. */
        s->gain+=.004f*(.7f-s->gain);
        s->output[s->used++]=fmaxf(-1,fminf(1,s->gain*s->deemphasis));
        if(s->used==256) {
            if(s->sink) s->sink(s->opaque,s->output,s->used);
            s->used=0;
        }
    }
    /* Do not lose the last partial audio packet at EOF or a small IQ block. */
    if(s->used && s->sink) s->sink(s->opaque,s->output,s->used);
    s->used=0;
}
void sound_monitor(Sound *s,const float *video,size_t n,int playback)
{
    process_channel(s,video,NULL,n,playback);
}
void sound_process_iq(Sound *s,const IQ *iq,size_t n)
{
    process_channel(s,NULL,iq,n,1);
}
Sound *sound_create_atv_iq(double rate,int sound_hz,SoundOutput output,void *opaque)
{
    return create_channel(rate,sound_hz,120000,output,opaque);
}
double sound_power(const Sound *s) { return s?s->power:0; }
int sound_locked(const Sound *s) { return s && s->locked; }
void sound_destroy(Sound *s) { free(s); }

Sound *sound_create(double rate, SoundOutput output, void *opaque)
{
    return create_channel(rate,6e6,160000,output,opaque);
}
struct StereoSound {
    Sound *channels[4];
    SoundOutput sink;
    void *opaque;
    float left_pcm[256];
    int swap, upper_pair;
    size_t monitor_position;
    unsigned detected;
};
static void capture_left(void *opaque, const float *pcm, size_t n)
{
    StereoSound *s=opaque;
    memcpy(s->left_pcm,pcm,n*sizeof(float));
}
static void capture_right(void *opaque, const float *pcm, size_t n)
{
    StereoSound *s=opaque;
    float stereo[512];
    for(size_t k=0;k<n;++k) {
        stereo[2*k+s->swap]=s->left_pcm[k];
        stereo[2*k+1-s->swap]=pcm[k];
    }
    if(s->sink) s->sink(s->opaque,stereo,n);
}
int stereo_sound_enabled(double rate, double bandwidth)
{
    return rate>=16e6 && bandwidth>=16e6;
}
StereoSound *stereo_sound_create(double rate, SoundOutput output, void *opaque)
{
    if(!stereo_sound_enabled(rate,rate)) return NULL;
    StereoSound *s=calloc(1,sizeof(*s));
    if(!s) return NULL;
    s->sink=output; s->opaque=opaque;
    /* Narrower filters separate the carriers spaced only 180-200 kHz apart. */
    const double carriers[]={7.02e6,7.22e6,7.38e6,7.56e6};
    for(int k=0;k<4;++k) {
        s->channels[k]=create_channel(rate,carriers[k],55000,NULL,s);
        if(!s->channels[k]) { stereo_sound_destroy(s); return NULL; }
    }
    return s;
}
void stereo_sound_reset(StereoSound *s, int upper_pair, int swap)
{
    if(!s) return;
    for(int k=0;k<4;++k) sound_reset(s->channels[k]);
    s->upper_pair=!!upper_pair; s->swap=!!swap;
    s->monitor_position=0; s->detected=0;
}
void stereo_sound_process(StereoSound *s, const float *samples, size_t n)
{
    stereo_sound_monitor(s,samples,n,1);
}
void stereo_sound_monitor(StereoSound *s, const float *samples, size_t n, int playback)
{
    if(!s) return;
    int pair=2*s->upper_pair;
    for(int k=0;k<4;++k)
        s->channels[k]->sink=playback && k==pair?capture_left:
            playback && k==pair+1?capture_right:NULL;
    /* Scan for 160 ms every two seconds. Hold the completed result between
     * scans; the selected playback pair keeps running continuously. */
    size_t window=(size_t)(s->channels[0]->rate*.160);
    size_t interval=(size_t)(s->channels[0]->rate*2);
    while(n) {
        int scanning=s->monitor_position<window;
        if(!s->monitor_position) {
            /* Discontinuous monitoring blocks need fresh filter/lock state.
             * Leave audible channels untouched. */
            for(int k=0;k<4;++k)
                if(!playback || k/2!=s->upper_pair) sound_reset(s->channels[k]);
        }
        size_t chunk=n<4096?n:4096;
        size_t remaining=(scanning?window:interval)-s->monitor_position;
        if(chunk>remaining) chunk=remaining;
        /* Matching playback channel clocks; the left packet is ready before
         * the right callback runs. Inactive channels do no PCM filtering. */
        for(int k=0;k<4;++k)
            if(scanning || (playback && k/2==s->upper_pair))
                sound_process(s->channels[k],samples,chunk);
        s->monitor_position+=chunk;
        if(scanning && s->monitor_position==window) {
            s->detected=0;
            for(int k=0;k<4;++k)
                if(sound_locked(s->channels[k])) s->detected|=1u<<k;
        }
        if(s->monitor_position==interval) s->monitor_position=0;
        samples+=chunk; n-=chunk;
    }
}
int stereo_sound_locked(const StereoSound *s)
{
    return s && sound_locked(s->channels[2*s->upper_pair]) && sound_locked(s->channels[2*s->upper_pair+1]);
}
unsigned stereo_sound_detected(const StereoSound *s)
{
    return s?s->detected:0;
}
void stereo_sound_destroy(StereoSound *s)
{
    if(s) { for(int k=0;k<4;++k) sound_destroy(s->channels[k]); free(s); }
}
