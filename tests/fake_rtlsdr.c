/* LD_PRELOAD test double for the SoapyRTLSDR receive path. */
#include <SoapySDR/Device.h>
#include <SoapySDR/Errors.h>
#include <SoapySDR/Version.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int device, reads;
static const char *mode;
SoapySDRDevice *SoapySDRDevice_make(const SoapySDRKwargs *args) {
    const char *serial = SoapySDRKwargs_get(args, "serial");
    fprintf(stderr, "mock open %s\n", serial);
    mode = getenv(serial);
    if (!mode || !strcmp(mode,"missing")) return NULL;
    reads = 0;
    return (void *)&device;
}
int SoapySDRDevice_unmake(SoapySDRDevice *d) { return 0; }
#define SETTER(name,type) int SoapySDRDevice_set##name(SoapySDRDevice *d,int dir,size_t ch,type v) { return 0; }
SETTER(SampleRate,double)
SETTER(GainMode,bool)
SETTER(Gain,double)
SETTER(Bandwidth,double)
int SoapySDRDevice_setFrequency(SoapySDRDevice *d,int dir,size_t ch,double v,const SoapySDRKwargs *args) { return 0; }
double SoapySDRDevice_getSampleRate(const SoapySDRDevice *d,int dir,size_t ch) { return 2400000; }
double SoapySDRDevice_getGain(const SoapySDRDevice *d,int dir,size_t ch) { return 30; }
double SoapySDRDevice_getFrequency(const SoapySDRDevice *d,int dir,size_t ch) { return 144600000; }
#if SOAPY_SDR_API_VERSION >= 0x00080000
SoapySDRStream *SoapySDRDevice_setupStream(SoapySDRDevice *d,int dir,const char *fmt,
        const size_t *channels,size_t count,const SoapySDRKwargs *args) { return (void *)&device; }
#else
int SoapySDRDevice_setupStream(SoapySDRDevice *d,SoapySDRStream **s,int dir,const char *fmt,
        const size_t *channels,size_t count,const SoapySDRKwargs *args) { *s=(void *)&device; return 0; }
#endif
int SoapySDRDevice_activateStream(SoapySDRDevice *d,SoapySDRStream *s,int f,long long t,size_t n) {
    return !strcmp(mode,"busy") ? SOAPY_SDR_STREAM_ERROR : 0;
}
int SoapySDRDevice_deactivateStream(SoapySDRDevice *d,SoapySDRStream *s,int f,long long t) { return 0; }
int SoapySDRDevice_closeStream(SoapySDRDevice *d,SoapySDRStream *s) { return 0; }
int SoapySDRDevice_readStream(SoapySDRDevice *d,SoapySDRStream *s,void *const *buf,size_t n,
        int *flags,long long *t,long timeout) {
    if (!strcmp(mode,"silent")) { usleep(timeout); return SOAPY_SDR_TIMEOUT; }
    /* Simulate unplugging a working device after the first block. */
    if (reads++) return SOAPY_SDR_STREAM_ERROR;
    memset(buf[0],0,n*2);
    return n;
}
