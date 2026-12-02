#include "amatv.h"
#include "carrier.h"
#include "secam.h"
#include "vsb.h"
#include "../fmatv/fmatv.h"
#include "../fmatv/analog/pal_pipeline.h"
#include "../fmatv/analog/sound.h"
#include "../fmatv/analog/video_quality.h"
#include <SDL.h>
#include <glib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

const char *const amatv_detector_ids[]={"envelope","synchronous","hybrid"};

typedef struct { int rate,width,sound_hz,secam,u8,detector; } Settings;
typedef struct {
    Decoder raster;
    VideoQuality quality;
    Sound *sound;
    Secam *secam;
    SDL_AudioDeviceID device;
    unsigned enabled,previous_locked_lines,field_locked_lines;
    int sound_hz,secam_selected;
    int muted;
    AmCarrier carrier;
} Receiver;

unsigned amatv_detectors(double rate,double bandwidth,int sound_hz) {
    unsigned flags=FMATV_SYNC;
    if (rate>=12e6 && bandwidth>=10e6) flags|=FMATV_BURST;
    if (fmin(rate,bandwidth)>=2*(sound_hz+250000)) flags|=FMATV_MONO;
    return flags;
}
static void field(void *opaque,const uint32_t *pixels) {
    Receiver *rx=opaque;
    Decoder *d=&rx->raster;
    int h=d->hsync_updates && d->fields-d->hsync_field<=5 && d->free_period>0;
    int v=d->vsync_updates && d->tick-d->vsync_confirmed<d->rate*.1 && d->vsync_period>0;
    rx->field_locked_lines=d->pal.locked_lines-rx->previous_locked_lines;
    rx->previous_locked_lines=d->pal.locked_lines;
    FmatvFieldInfo info={.enabled=rx->enabled,.am={rx->sound_hz/100000,rx->secam_selected},.detected=h && v ? FMATV_SYNC : 0,
        .line_hz=h ? d->rate/d->free_period : NAN,.raster_hz=v ? d->rate/d->vsync_period : NAN,
        .snr_db=h && v && rx->quality.reading.valid ? rx->quality.reading.video_snr_db : NAN};
    if (rx->carrier.locked) info.detected|=AMATV_CARRIER;
    if (rx->secam) {
        uint64_t ident=secam_last_ident(rx->secam);
        if (ident && d->tick-ident<d->rate*.002) info.detected|=FMATV_BURST;
    } else if (rx->field_locked_lines>=8) info.detected|=FMATV_BURST;
    if (sound_locked(rx->sound)) info.detected|=FMATV_MONO;
    if (fwrite(&info,sizeof(info),1,stdout)!=1 || fwrite(pixels,sizeof(*pixels),WIDTH*HEIGHT,stdout)!=WIDTH*HEIGHT ||
        fflush(stdout)) exit(1);
}
static void play(void *opaque,const float *pcm,size_t n) {
    Receiver *rx=opaque;
    if (!rx->muted && SDL_GetQueuedAudioSize(rx->device)<48000*sizeof(float)/5)
        SDL_QueueAudio(rx->device,pcm,n*sizeof(float));
}
static void update_mute(Receiver *rx,const char *path) {
    char *value=NULL;
    if (path && g_file_get_contents(path,&value,NULL,NULL)) {
        rx->muted=value[0]=='1';
        if (rx->muted && rx->device) SDL_ClearQueuedAudio(rx->device);
    }
    g_free(value);
}
static int valid_settings(int width,int rate,int sound_hz,int secam) {
    return width>=FMATV_MIN_BANDWIDTH_HZ && width<=rate &&
        (sound_hz==5500000 || sound_hz==6000000 || sound_hz==6500000) && (secam==0 || secam==1);
}
static int settings_changed(Settings *s,const char *path) {
    char *value=NULL;
    if (!path || !g_file_get_contents(path,&value,NULL,NULL)) return 0;
    int width,hz,secam,detector=s->detector;
    int fields=sscanf(value,"%d %d %d %d",&width,&hz,&secam,&detector);
    int changed=fields>=3 && (detector>=AM_ENVELOPE && detector<=AM_HYBRID) &&
        valid_settings(width,s->rate,hz,secam) && (width!=s->width || hz!=s->sound_hz || secam!=s->secam || detector!=s->detector);
    if (changed) { s->width=width; s->sound_hz=hz; s->secam=secam; s->detector=detector; }
    g_free(value);
    return changed;
}
/* A 4.7 us sync tip supplies at least three full 1 us averages per line.
 * Estimate its level from sustained peaks so a single impulse cannot set
 * the gain for an entire field. Keep the original video bandwidth. */
typedef struct {
    unsigned samples_per_bin,samples,bins;
    float sum,high[3],reference;
} SyncLevel;

static float composite_sample(SyncLevel *s,float magnitude) {
    s->sum+=magnitude;
    if (++s->samples==s->samples_per_bin) {
        float mean=s->sum/s->samples;
        s->sum=0; s->samples=0;
        for (unsigned j=0;j<3;++j) {
            if (mean>s->high[j]) {
                float lower=s->high[j];
                s->high[j]=mean; mean=lower;
            }
        }
        if (++s->bins==64) {
            float tip=fmaxf(1e-6f,s->high[2]);
            s->reference=s->reference ? .9f*s->reference+.1f*tip : tip;
            memset(s->high,0,sizeof(s->high)); s->bins=0;
        }
    }
    return s->reference ? (.75f-magnitude/s->reference)*1.15f : 0;
}
static int receive(Settings *s,const char *control,const char *mute) {
    int result=-1;
    Receiver *rx=calloc(1,sizeof(*rx));
    if (!rx) return -1;
    IQ *iq=malloc(BLOCK*sizeof(*iq));
    float *video=malloc(BLOCK*sizeof(*video));
    float *guide=s->detector==AM_HYBRID ? malloc(BLOCK*sizeof(*guide)) : NULL;
    int16_t *raw=malloc(BLOCK*2*sizeof(*raw));
    double limit=fmin(s->secam ? 6e6 : 5e6,s->sound_hz-350000);
    IFFilter *filter=amatv_vsb_create(s->rate,s->width,limit);
    rx->sound_hz=s->sound_hz; rx->secam_selected=s->secam;
    rx->enabled=amatv_detectors(s->rate,s->width,s->sound_hz);
    int colour=!!(rx->enabled & FMATV_BURST);
    PalPipeline *pal=colour && !s->secam ? pal_pipeline_create() : NULL;
    rx->secam=colour && s->secam ? secam_create(s->rate) : NULL;
    if ((s->detector==AM_HYBRID && !guide) || !iq || !video || !raw || !filter || (colour && s->secam && !rx->secam)) goto done;
    if (rx->enabled & FMATV_MONO) {
        SDL_AudioSpec spec={.freq=48000,.format=AUDIO_F32SYS,.channels=1,.samples=1024};
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
            rx->device=SDL_OpenAudioDevice(NULL,0,&spec,NULL,0);
        if (rx->device) SDL_PauseAudioDevice(rx->device,0);
        else fprintf(stderr,"[am-atv] Audio output unavailable: %s\n",SDL_GetError());
        rx->sound=sound_create_atv_iq(s->rate,s->sound_hz,rx->device ? play : NULL,rx);
        if (!rx->sound) goto done;
    }
    update_mute(rx,mute);
    Decoder *d=&rx->raster;
    decoder_init(d,s->rate,1,0,field,rx);
    d->free_sync=1; d->no_guide_raster=1; d->color=colour;
    if (rx->secam) {
        d->colour_context=rx->secam; d->colour_sample=secam_sample; d->colour_pixel=secam_pixel;
    } else { pal_init(&d->pal,s->rate); d->pal.allow_weak_burst=1; }
    video_quality_init(&rx->quality,s->rate);
    fprintf(stderr,"[am-atv] %s negative VSB, FM sound +%.1f MHz %s\n",
            s->secam ? "SECAM D/K" : "PAL",s->sound_hz/1e6,rx->sound ? "enabled" : "outside bandwidth");
    if (s->detector) {
        am_carrier_init(&rx->carrier,s->rate);
        rx->enabled|=AMATV_CARRIER;
        if (guide) rx->enabled|=AMATV_HYBRID;
    }
    fprintf(stderr,"[am-atv] Video detector: %s\n",amatv_detector_ids[s->detector]);
    SyncLevel level={.samples_per_bin=(unsigned)lround(s->rate*1e-6)};
    SyncLevel guide_level=level;
    uint64_t next_report=s->rate;
    size_t bytes=s->u8 ? 2 : 4,elapsed=0;
    for (;;) {
        size_t n=fread(raw,1,BLOCK*bytes,stdin);
        if (ferror(stdin) || n%bytes) break;
        if (!n) { result=0; break; }
        n/=bytes;
        for (size_t j=0;j<n;++j) {
            unsigned char *p=(unsigned char *)raw+2*j;
            iq[j]=s->u8 ? (IQ){(p[0]-128)/128.f,(p[1]-128)/128.f} :
                          (IQ){raw[2*j]/32768.f,raw[2*j+1]/32768.f};
        }
        if (rx->sound) sound_process_iq(rx->sound,iq,n);
        if_filter_process(filter,iq,n);
        if (s->detector) am_carrier_acquire(&rx->carrier,iq,n);
        for (size_t j=0;j<n;++j) {
            float amplitude=s->detector ? am_carrier_detect(&rx->carrier,iq[j]) : sqrtf(iq[j].i*iq[j].i+iq[j].q*iq[j].q);
            if (guide) {
                float magnitude=sqrtf(iq[j].i*iq[j].i+iq[j].q*iq[j].q);
                guide[j]=composite_sample(&guide_level,magnitude);
            }
            /* Negative modulation: sync tip 100%, blanking 75%, white 12.5%. */
            video[j]=composite_sample(&level,amplitude);
            if (guide && !rx->carrier.locked) video[j]=guide[j];
        }
        uint64_t first=d->tick;
        pal_pipeline_decode(pal,d,video,guide,n);
        int sync=d->hsync_updates>=2 && d->vsync_updates && d->fields-d->hsync_field<=2 &&
                 d->tick-d->vsync_confirmed<d->rate*.060;
        video_quality_process(&rx->quality,video,n,first,sync,d->free_origin,
            d->free_period>0 ? d->free_period : d->rate/d->line_hz,d->field,
            d->vsync_period>0 ? d->vsync_period : d->rate/50);
        if (d->tick>=next_report) {
            const SyncEvidence *e=&d->sync_evidence;
            fprintf(stderr,"[am-atv] sync H=%s (%u/%u pulses), V=%s (%u groups)\n",
                    e->h_result ? e->h_result : "searching",e->h_consensus,e->h_pulses,
                    e->v_result ? e->v_result : "searching",e->v_group_length);
            if (!s->secam) fprintf(stderr,"[am-atv] PAL burst: %s, %u confirmed lines in last field, video IF %d Hz\n",
                colour ? "enabled" : "disabled by bandwidth",rx->field_locked_lines,s->width);
            if (s->detector) fprintf(stderr,"[am-atv] Picture carrier: %s\n",rx->carrier.locked ? "locked" : "acquiring (envelope)");
            next_report=d->tick+2*s->rate;
        }
        elapsed+=n;
        if (elapsed>=(size_t)s->rate/10) {
            elapsed=0;
            update_mute(rx,mute);
            if (settings_changed(s,control)) { result=1; break; }
        }
    }
done:
    if (rx->device) SDL_CloseAudioDevice(rx->device);
    if (rx->enabled & FMATV_MONO) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (rx->carrier.fft) fftwf_destroy_plan(rx->carrier.fft);
    pal_pipeline_destroy(pal); if_filter_destroy(filter); sound_destroy(rx->sound);
    free(rx->secam); free(rx); free(iq); free(raw); free(video); free(guide);
    return result;
}
int amatv_worker(int argc,char **argv) {
    if (argc!=6 && argc!=7) return 2;
    Settings s={.rate=atoi(argv[1]),.width=atoi(argv[2]),.u8=!strcmp(argv[3],"u8"),
        .sound_hz=atoi(argv[4]),.secam=!strcmp(argv[5],"secam")};
    if (argc==7) {
        for (s.detector=0;s.detector<=AM_HYBRID;++s.detector)
            if (!strcmp(argv[6],amatv_detector_ids[s.detector])) break;
        if (s.detector>AM_HYBRID) return 2;
    }
    if ((!s.u8 && strcmp(argv[3],"s16")) || (!s.secam && strcmp(argv[5],"pal")) ||
        s.rate<5e6 || s.rate>64e6 || !valid_settings(s.width,s.rate,s.sound_hz,s.secam)) return 2;
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    SDL_SetMainReady();
    int result;
    do { result=receive(&s,g_getenv("LINRAD_AMATV_CONTROL"),g_getenv("LINRAD_AMATV_MUTE")); } while(result>0);
    return result<0;
}
