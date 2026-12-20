#include "fmatv.h"
#include "analog/alignment.h"
#include "analog/pal_pipeline.h"
#include "analog/video_quality.h"
#include "analog/carrier_monitor.h"
#include "analog/sound.h"
#include <glib.h>
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

_Static_assert(WIDTH == FMATV_WIDTH && HEIGHT == FMATV_HEIGHT, "field dimensions");
typedef struct {
    Decoder *decoder;
    VideoQuality quality, swing;
    Alignment *video;
    uint64_t nicam_tick;
    unsigned last_good,last_bad;
    double nicam_percent;
    CarrierMonitor *audio;
    SDL_AudioDeviceID device;
    SDL_atomic_t muted;
    int channels, audio_initialized;
    unsigned enabled;
    int fm_mode;
} Receiver;

static void play(void *opaque,const float *pcm,size_t n) {
    Receiver *rx=opaque;
    if (SDL_AtomicGet(&rx->muted)) return;
    const unsigned frame_bytes=rx->channels*sizeof(float);
    unsigned queued=SDL_GetQueuedAudioSize(rx->device)/frame_bytes;
    /* Start or recover with three SDL periods in reserve. The decoder
     * supplies bursts of PCM while the device consumes 1024 frames at once. */
    if (!queued && SDL_GetAudioDeviceStatus(rx->device)==SDL_AUDIO_PLAYING)
        SDL_PauseAudioDevice(rx->device,1);
    if (queued>=48000/5 || SDL_QueueAudio(rx->device,pcm,n*frame_bytes)) return;
    if (queued<3072 && queued+n>=3072 && SDL_GetAudioDeviceStatus(rx->device)==SDL_AUDIO_PAUSED)
        SDL_PauseAudioDevice(rx->device,0);
}

static void update_mute(Receiver *rx,const char *path) {
    char *value=NULL;
    if (rx->device && path && g_file_get_contents(path,&value,NULL,NULL)) {
        SDL_AtomicSet(&rx->muted,value[0]=='1');
        if (value[0]=='1') SDL_ClearQueuedAudio(rx->device);
    }
    g_free(value);
}

static void field(void *opaque, const uint32_t *pixels) {
    Receiver *rx=opaque;
    Decoder *d=rx->decoder;
    int horizontal=d->hsync_updates && d->fields-d->hsync_field<=5 && d->free_period>0;
    int vertical=d->vsync_updates && d->tick-d->vsync_confirmed<d->rate*.1 && d->vsync_period>0;
    /* PAL sync is 0.3 V of nominal 1 V p-p. Undo the +11 dB DC gain
     * of the matched video de-emphasis to estimate LF deviation.
     * Gate on line-to-line spread as well as confidence in the mean. */
    const VideoQualityReading *q=&rx->swing.reading;
    double deviation=NAN;
    if (horizontal && vertical && q->valid && q->video_snr_db>=10 &&
        q->sync_depth_error*sqrt(q->lines)<.25*q->sync_depth)
        deviation=d->deviation*q->sync_depth/(.3*pow(10,11.0/20));
    if (d->tick-rx->nicam_tick>=d->rate*.25) {
        unsigned good,bad;
        rx->nicam_percent=NAN;
        if (carrier_monitor_frames(rx->audio,&good,&bad)) {
            unsigned valid=good-rx->last_good, total=valid+(bad-rx->last_bad);
            if (total>=100) rx->nicam_percent=100.0*valid/total;
            rx->last_good=good;
            rx->last_bad=bad;
        }
        rx->nicam_tick=d->tick;
    }
    FmatvFieldInfo info={
        .rf_snr_db=alignment_rf_snr(rx->video),
        .nicam_valid_percent=rx->nicam_percent,
        .lf_deviation_hz=deviation,
        .enabled=rx->enabled,.fm_mode=rx->fm_mode,
        .detected=carrier_monitor_detected(rx->audio),
        .line_hz=horizontal ? d->rate/d->free_period : NAN,
        .raster_hz=vertical ? d->rate/d->vsync_period : NAN,
        .snr_db=horizontal && vertical && rx->quality.reading.valid ? rx->quality.reading.video_snr_db : NAN
    };
    if (horizontal && vertical) info.detected|=FMATV_SYNC;
    if (d->pal.last_lock && d->tick-d->pal.last_lock<d->rate*.002) info.detected|=FMATV_BURST;
    if (fwrite(&info,sizeof(info),1,stdout)!=1 || fwrite(pixels,sizeof(*pixels),WIDTH*HEIGHT,stdout)!=WIDTH*HEIGHT ||
        fflush(stdout)) exit(1);
}

static void decode(Receiver *rx, PalPipeline *pal,const float *video,const float *guide,size_t n) {
    Decoder *d=rx->decoder;
    uint64_t first=d->tick;
    pal_pipeline_decode(pal,d,video,guide,n);
    int synced=d->hsync_updates>=2 && d->vsync_updates && d->fields-d->hsync_field<=2 &&
        d->tick-d->vsync_confirmed<d->rate*.060;
    video_quality_process(&rx->quality,video,n,first,synced,d->free_origin,
        d->free_period>0 ? d->free_period : d->rate/d->line_hz,
        (double)d->field,d->vsync_period>0 ? d->vsync_period : d->rate/50);
    /* Move the measurement gates 0.5 us earlier to avoid sampling the
     * active picture edge with the guide detector delay. Keep SNR intact. */
    video_quality_process(&rx->swing,video,n,first,synced,d->free_origin-.5e-6*d->rate,
        d->free_period>0 ? d->free_period : d->rate/d->line_hz,
        (double)d->field,d->vsync_period>0 ? d->vsync_period : d->rate/50);
}

unsigned fmatv_detectors(double rate,double bandwidth) {
    unsigned flags=FMATV_SYNC;
    if (rate>=12000000 && bandwidth>=10000000) flags|=FMATV_BURST;
    if (sound_enabled(rate,bandwidth)) flags|=FMATV_MONO|FMATV_NICAM;
    if (stereo_sound_enabled(rate,bandwidth)) flags|=FMATV_AUDIO_702|FMATV_AUDIO_722|FMATV_AUDIO_738|FMATV_AUDIO_756;
    return flags;
}

typedef struct { int bandwidth, fm_mode, source; } Settings;

/* A positive return requests reconfiguration after draining the pending block. */
static int receive_band(int rate,Settings *settings,int u8,int hackrf,const char *control) {
    const char *mute=g_getenv("LINRAD_FMATV_MUTE");
    int bandwidth=settings->bandwidth, mode=settings->fm_mode;
    Decoder *d = calloc(1,sizeof(*d));
    IQ *iq = malloc(BLOCK*sizeof(*iq));
    int16_t *raw = malloc(BLOCK*2*sizeof(*raw));
    const double deviation = 4000000, guide_bw = fmin(3200000,bandwidth);
    unsigned enabled=fmatv_detectors(rate,bandwidth);
    int color = !!(enabled & FMATV_BURST);
    Alignment *video = alignment_create_video(rate,bandwidth,deviation,0,BLOCK,color);
    Alignment *guide = alignment_create(rate,guide_bw,deviation,0,BLOCK);
    PalPipeline *pal = color ? pal_pipeline_create() : NULL;
    Receiver rx={.decoder=d,.video=video,.nicam_percent=NAN,.enabled=enabled,.fm_mode=mode};
    int result = -1;
    if (!d || !iq || !raw || !video || !guide || alignment_set_deemphasis(video)) {
        fprintf(stderr,"[fm-atv] Cannot initialize PAL receiver\n");
        goto done;
    }
    /* The selector affects only the wide video channel. Use full-rate
     * FFT demodulation for the narrow timing reference in every mode. */
    alignment_set_fm_mode(video,mode,0);
    alignment_set_fm_mode(guide,1,0);
    alignment_set_dc_block(video,hackrf);
    alignment_set_dc_block(guide,hackrf);
    if (enabled & FMATV_MONO) {
        int stereo=!!(enabled & FMATV_AUDIO_702);
        int source=settings->source;
        if (source!=FM_SOUND_OFF && (source<=FM_SOUND_NICAM || stereo)) {
            rx.channels=source==FM_SOUND_6 ? 1 : 2;
            SDL_AudioSpec spec={.freq=48000,.format=AUDIO_F32SYS,.channels=rx.channels,.samples=1024};
            rx.audio_initialized=SDL_InitSubSystem(SDL_INIT_AUDIO)==0;
            if (rx.audio_initialized)
                rx.device=SDL_OpenAudioDevice(NULL,0,&spec,NULL,0);
            if (rx.device) {
                update_mute(&rx,mute);
                fprintf(stderr,"[fm-atv] Audio source %d, %d channel(s) at 48 kHz\n",source,rx.channels);
            } else fprintf(stderr,"[fm-atv] Audio output unavailable: %s\n",SDL_GetError());
        }
        rx.audio=carrier_monitor_create(rate,stereo,source,rx.device ? play : NULL,&rx);
        if (!rx.audio) { fprintf(stderr,"[fm-atv] Cannot start audio carrier monitor\n"); goto done; }
        alignment_set_consumer(video,carrier_monitor_feed,rx.audio);
    }
    video_quality_init(&rx.quality,rate);
    video_quality_init(&rx.swing,rate);
    decoder_init(d,rate,deviation,0,field,&rx);
    d->adaptive_sync = 1;
    d->sync_threshold = -.15f;
    d->free_sync = 1; /* Adaptive H/V clock, with no independent free-run preview. */
    d->guide_stride = (unsigned)fmax(1,floor(rate/fmax(4e6,2*guide_bw)));
    d->no_guide_raster = 1;
    d->video_deemphasis = 1;
    d->color = color;
    pal_init(&d->pal,rate);
    fprintf(stderr,"[fm-atv] FM%d, adaptive sync, PAL de-emphasis, %d Hz video IF, burst detector %s\n",
            mode,bandwidth,color ? "on" : "off (monochrome bandwidth)");
    size_t pending = 0, bytes = u8 ? 2 : 4;
    size_t until_check=rate/10;
    for (;;) {
        size_t n = fread(raw,1,BLOCK*bytes,stdin);
        if (ferror(stdin) || n%bytes) goto done;
        if (!n) { result=0; break; }
        n /= bytes;
        for (size_t i=0; i<n; ++i) {
            if (u8) {
                unsigned char *p = (unsigned char *)raw + 2*i;
                iq[i] = (IQ){(p[0]-128)/128.f,(p[1]-128)/128.f};
            } else iq[i] = (IQ){raw[2*i]/32768.f,raw[2*i+1]/32768.f};
        }
        if (alignment_queue(video,iq,n) || alignment_queue(guide,iq,n)) goto done;
        if (pending) decode(&rx,pal,alignment_previous(video,NULL,NULL),
                                         alignment_previous(guide,NULL,NULL),pending);
        pending = n;
        if (n>=until_check) {
            char *contents=NULL;
            until_check=rate/10;
            update_mute(&rx,mute);
            if (control && g_file_get_contents(control,&contents,NULL,NULL)) {
                gchar **parts=g_strsplit(contents," ",3);
                gint64 width,detector,source=settings->source;
                gboolean valid=parts[0] && parts[1] &&
                    g_ascii_string_to_signed(parts[0],10,FMATV_MIN_BANDWIDTH_HZ,rate,&width,NULL) &&
                    g_ascii_string_to_signed(parts[1],10,0,2,&detector,NULL) &&
                    (!parts[2] || g_ascii_string_to_signed(parts[2],10,0,FM_SOUND_OFF,&source,NULL));
                g_strfreev(parts);
                g_free(contents);
                if (valid && (width!=bandwidth || detector!=mode || source!=settings->source)) {
                    *settings=(Settings){(int)width,(int)detector,(int)source};
                    result=1;
                    break;
                }
            }
        } else until_check-=n;
    }
    if (pending) decode(&rx,pal,alignment_wait(video),alignment_wait(guide),pending);
done:
    alignment_destroy(guide);
    alignment_destroy(video);
    carrier_monitor_destroy(rx.audio);
    if (rx.device) SDL_CloseAudioDevice(rx.device);
    if (rx.audio_initialized) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    pal_pipeline_destroy(pal);
    free(raw); free(iq); free(d);
    return result;
}

int fmatv_worker(int argc, char **argv) {
    if (argc < 5 || argc > 7) return 2;
    gint64 mode=0,source=FM_SOUND_OFF;
    if (argc==7 && !g_ascii_string_to_signed(argv[6],10,0,FM_SOUND_OFF,&source,NULL)) return 2;
    if (argc>=6 && !g_ascii_string_to_signed(argv[5],10,0,2,&mode,NULL)) return 2;
    int rate = atoi(argv[1]), bandwidth = atoi(argv[2]);
    int u8 = !strcmp(argv[3], "u8");
    if (rate < 5000000 || rate > 64000000 || bandwidth < FMATV_MIN_BANDWIDTH_HZ || bandwidth > rate ||
        (!u8 && strcmp(argv[3],"s16"))) return 2;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    SDL_SetMainReady();
    const char *control=g_getenv("LINRAD_FMATV_CONTROL");
    Settings settings={bandwidth,(int)mode,(int)source};
    int result;
    do {
        result=receive_band(rate,&settings,u8,!strcmp(argv[4],"hackrf"),control);
    } while (result>0);
    return result<0;
}
