#include "carrier_monitor.h"
#include "../fmatv.h"
#include "sound.h"
#include <SDL.h>
#include "nicam.h"
#include <stdlib.h>
#include <string.h>

enum { AUDIO_BLOCKS=8 };
typedef struct {
    size_t count;
    float samples[BLOCK];
} AudioBlock;

struct CarrierMonitor {
    SDL_Thread *audio_thread;
    SDL_sem *empty, *ready;
    AudioBlock queue[AUDIO_BLOCKS];
    unsigned write_index;
    double rate;
    Sound *mono;
    Nicam *nicam;
    StereoSound *pair;
    SoundOutput output;
    void *opaque;
    SDL_atomic_t mono_lock, pair_flags;
    StereoSound *stereo;
    float *samples;
    size_t window, interval, position;
    SDL_Thread *thread;
    SDL_sem *work;
    SDL_atomic_t busy, stop, detected;
    int skip, continuous_mono;
};

/* Each scan covers a discontinuous sample window. Acquire fresh frame
 * lock and drain the entire window before publishing the result. */
static int nicam_frame_lock(const float *samples,size_t n,double rate) {
    Nicam *decoder=nicam_create(rate,NULL,NULL);
    if (!decoder) return 0;
    int locked=0;
    if (nicam_select(decoder,1)==0) {
        nicam_process(decoder,samples,n,0);
        nicam_finish(decoder);
        locked=nicam_locked(decoder);
    }
    nicam_destroy(decoder);
    return locked;
}

static int scan(void *opaque) {
    CarrierMonitor *m=opaque;
    for (;;) {
        SDL_SemWait(m->work);
        if (SDL_AtomicGet(&m->stop)) break;
        unsigned flags=0;
        if (!m->continuous_mono) {
            sound_reset(m->mono);
            sound_monitor(m->mono,m->samples,m->window,0);
            if (sound_locked(m->mono)) flags|=FMATV_MONO;
        }
        if (!m->nicam && nicam_frame_lock(m->samples,m->window,m->rate)) flags|=FMATV_NICAM;
        if (m->stereo) {
            stereo_sound_reset(m->stereo,0,0);
            stereo_sound_monitor(m->stereo,m->samples,m->window,0);
            flags|=stereo_sound_detected(m->stereo)*FMATV_AUDIO_702;
        }
        SDL_AtomicSet(&m->detected,flags);
        SDL_AtomicSet(&m->busy,0);
    }
    return 0;
}

static void play_locked(void *opaque,const float *pcm,size_t n) {
    CarrierMonitor *m=opaque;
    /* Keep the 48 kHz timeline intact while the carrier lock flickers. */
    static const float silence[256]={0};
    if (sound_locked(m->mono)) m->output(m->opaque,pcm,n);
    else while (n) {
        size_t chunk=n<256 ? n : 256;
        m->output(m->opaque,silence,chunk);
        n-=chunk;
    }
}

static void process_audio(CarrierMonitor *m,const float *samples,size_t n);

static int audio_worker(void *opaque) {
    CarrierMonitor *m=opaque;
    unsigned read_index=0;
    for (;;) {
        SDL_SemWait(m->ready);
        AudioBlock *block=&m->queue[read_index++ % AUDIO_BLOCKS];
        if (!block->count) break;
        process_audio(m,block->samples,block->count);
        SDL_SemPost(m->empty);
    }
    return 0;
}

CarrierMonitor *carrier_monitor_create(double rate,int stereo,int source,SoundOutput output,void *opaque) {
    CarrierMonitor *m=calloc(1,sizeof(*m));
    if (!m) return NULL;
    m->rate=rate; m->window=(size_t)(rate*.160); m->interval=(size_t)(rate*2);
    m->output=output; m->opaque=opaque;
    m->continuous_mono=source==FM_SOUND_6;
    m->mono=sound_create(rate,m->continuous_mono && output ? play_locked : NULL,m);
    if (source==FM_SOUND_NICAM) {
        m->nicam=nicam_create(rate,output,opaque);
        if (!m->nicam || nicam_select(m->nicam,1)) goto fail;
    } else if (stereo && output && (source==FM_SOUND_PAIR1 || source==FM_SOUND_PAIR2)) {
        m->pair=stereo_sound_create(rate,output,opaque);
        if (!m->pair) goto fail;
        stereo_sound_reset(m->pair,source==FM_SOUND_PAIR2,0);
    }
    if (stereo && !m->pair) m->stereo=stereo_sound_create(rate,NULL,NULL);
    m->samples=malloc(m->window*sizeof(float));
    m->work=SDL_CreateSemaphore(0);
    if (m->samples && m->work && m->mono && (!stereo || m->stereo || m->pair))
        m->thread=SDL_CreateThread(scan,"PAL audio scan",m);
    if (m->thread) {
        if (m->continuous_mono || m->pair || m->nicam) {
            m->empty=SDL_CreateSemaphore(AUDIO_BLOCKS);
            m->ready=SDL_CreateSemaphore(0);
            if (m->empty && m->ready)
                m->audio_thread=SDL_CreateThread(audio_worker,"FM-ATV audio",m);
        }
        /* Synchronous fallback if the audio thread is unavailable. */
        return m;
    }
fail:
    carrier_monitor_destroy(m);
    return NULL;
}

/* Copy FM0 before video de-emphasis reuses the buffer. A bounded FIFO
 * lets video continue while the sound demodulator processes the last
 * block. Never discard an audio block to catch up with the picture. */
void carrier_monitor_feed(void *opaque,const float *samples,size_t n) {
    CarrierMonitor *m=opaque;
    if (m->audio_thread) {
        while (n) {
            SDL_SemWait(m->empty);
            AudioBlock *block=&m->queue[m->write_index++ % AUDIO_BLOCKS];
            size_t chunk=n<BLOCK ? n : BLOCK;
            memcpy(block->samples,samples,chunk*sizeof(float));
            block->count=chunk;
            SDL_SemPost(m->ready);
            samples+=chunk;
            n-=chunk;
        }
    } else process_audio(m,samples,n);
}

static void process_audio(CarrierMonitor *m,const float *samples,size_t n) {
    /* Keep selected audio continuous across the gaps between scans. */
    if (m->nicam) {
        unsigned before=nicam_overflows(m->nicam);
        nicam_process(m->nicam,samples,n,0);
        if (nicam_overflows(m->nicam)!=before) nicam_reset(m->nicam);
    }
    if (m->pair) {
        stereo_sound_process(m->pair,samples,n);
        SDL_AtomicSet(&m->pair_flags,stereo_sound_detected(m->pair)*FMATV_AUDIO_702);
    }
    if (m->continuous_mono) {
        sound_process(m->mono,samples,n);
        SDL_AtomicSet(&m->mono_lock,sound_locked(m->mono));
    }
    while (n) {
        if (!m->position) {
            m->skip=SDL_AtomicGet(&m->busy);
            if (m->skip) SDL_AtomicSet(&m->detected,0);
        }
        int collect=!m->skip && m->position<m->window;
        size_t end=collect ? m->window : m->interval;
        size_t chunk=end-m->position;
        if (chunk>n) chunk=n;
        if (collect) memcpy(m->samples+m->position,samples,chunk*sizeof(float));
        m->position+=chunk; samples+=chunk; n-=chunk;
        if (collect && m->position==m->window) {
            SDL_AtomicSet(&m->busy,1); SDL_SemPost(m->work);
        }
        if (m->position==m->interval) m->position=0;
    }
}
unsigned carrier_monitor_detected(CarrierMonitor *m) {
    if (!m) return 0;
    return (unsigned)SDL_AtomicGet(&m->detected) | (unsigned)SDL_AtomicGet(&m->pair_flags) |
        (SDL_AtomicGet(&m->mono_lock) ? FMATV_MONO : 0) |
        (m->nicam && nicam_locked(m->nicam) ? FMATV_NICAM : 0);
}
int carrier_monitor_frames(CarrierMonitor *m,unsigned *good,unsigned *bad) {
    if (!m || !m->nicam) return 0;
    NicamStats stats;
    nicam_stats(m->nicam,&stats);
    *good=stats.good_frames;
    *bad=stats.bad_frames;
    return 1;
}

void carrier_monitor_destroy(CarrierMonitor *m) {
    if (!m) return;
    if (m->audio_thread) {
        /* Video producer has stopped. Drain queued audio before teardown. */
        SDL_SemWait(m->empty);
        m->queue[m->write_index % AUDIO_BLOCKS].count=0;
        SDL_SemPost(m->ready);
        SDL_WaitThread(m->audio_thread,NULL);
    }
    if (m->empty) SDL_DestroySemaphore(m->empty);
    if (m->ready) SDL_DestroySemaphore(m->ready);
    if (m->thread) {
        SDL_AtomicSet(&m->stop,1); SDL_SemPost(m->work); SDL_WaitThread(m->thread,NULL);
    }
    if (m->work) SDL_DestroySemaphore(m->work);
    nicam_destroy(m->nicam); stereo_sound_destroy(m->pair);
    sound_destroy(m->mono); stereo_sound_destroy(m->stereo);
    free(m->samples); free(m);
}
