#include "worker.h"
#include "../../src/rtp_audio.h"
#include "../uecp/output.h"
#include "../fmatv/analog/nicam_core/core.h"
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <glib.h>
#include <samplerate.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

enum { BLOCK = 4096, CORE_RATE = 1456000 };
typedef struct {
    RtpAudio *rtp;
    SRC_STATE *converter;
    double ratio;
    gboolean u8, failed, muted;
    const char *mute_path;
    gint64 next_check;
    SDL_AudioDeviceID device;
    float input[2*BLOCK], output[2*BLOCK];
    union { uint8_t bytes[4*BLOCK]; int16_t shorts[2*BLOCK]; } raw;
    unsigned good, bad;
    UecpOutput uecp;
    NicamRtDecoder metadata;
    gboolean have_sent;
    char sent[65];
} Receiver;

static long read_float(void *opaque, float **samples)
{
    Receiver *r=opaque;
    size_t width=r->u8 ? 2 : 4;
    size_t bytes=fread(r->raw.bytes,1,BLOCK*width,stdin);
    if (ferror(stdin) || bytes%width) r->failed=TRUE;
    size_t frames=bytes/width;
    if (r->u8) {
        for (size_t i=0;i<2*frames;i++)
            r->input[i]=(r->raw.bytes[i]-127.5f)/127.5f;
    } else src_short_to_float_array(r->raw.shorts,r->input,2*frames);
    *samples=r->input;
    return frames;
}

static int read_iq(void *opaque, void *dest, size_t bytes)
{
    Receiver *r=opaque;
    if (r->ratio==1.0) {
        size_t requested=r->u8 ? bytes/2 : bytes;
        size_t got=fread(dest,1,requested,stdin);
        size_t width=r->u8 ? 2 : 4;
        if (ferror(stdin) || got%width) r->failed=TRUE;
        got-=got%width;
        if (!r->u8) return got;
        /* Expand in place from the end so unread I/Q bytes survive. */
        for (size_t i=got;i>0;i--)
            ((int16_t *)dest)[i-1]=(int)((uint8_t *)dest)[i-1]*257-32768;
        return got*2;
    }
    size_t used=0;
    while (used<bytes && !r->failed) {
        long want=MIN((bytes-used)/4,BLOCK);
        long frames=src_callback_read(r->converter,r->ratio,want,r->output);
        if (!frames) {
            if (src_error(r->converter)) r->failed=TRUE;
            break;
        }
        src_float_to_short_array(r->output,(int16_t *)dest+used/2,2*frames);
        used+=4*frames;
    }
    return used;
}

static void quality(void *opaque, int valid)
{
    Receiver *r=opaque;
    if (valid) r->good++;
    else r->bad++;
}

static void metadata(void *opaque, int ad)
{
    Receiver *r=opaque;
    if (ad<0) {
        r->metadata.used=0;
        return;
    }
    size_t n=nicam_rt_feed(&r->metadata,ad);
    if (n && (!r->have_sent || strcmp(r->sent,r->metadata.text)) &&
        uecp_output_send(&r->uecp,r->metadata.packet,n)) {
        strcpy(r->sent,r->metadata.text);
        r->have_sent=TRUE;
    }
}

static int play(void *opaque, const void *pcm, size_t bytes)
{
    Receiver *r=opaque;
    gint64 now=g_get_monotonic_time();
    if (r->mute_path && now>=r->next_check) {
        char *value=NULL;
        if (g_file_get_contents(r->mute_path,&value,NULL,NULL)) r->muted=value[0]=='1';
        g_free(value);
        r->next_check=now+100000;
    }
    rtp_audio_s16(r->rtp,pcm,bytes/4,32000,2);
    if (r->muted) return 0;
    while (SDL_GetQueuedAudioSize(r->device)>32000*4/10) SDL_Delay(2);
    if (SDL_QueueAudio(r->device,pcm,bytes)==0) return 0;
    r->failed=TRUE;
    return -1;
}

int nicam_worker(int argc, char **argv)
{
    if (argc!=3) return 2;
    char *end=NULL;
    long rate=strtol(argv[1],&end,10);
    if (*end || rate<NICAM_MIN_RATE || rate>NICAM_MAX_RATE ||
        (strcmp(argv[2],"s16") && strcmp(argv[2],"u8"))) return 2;
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
#endif
    Receiver r={.ratio=(double)CORE_RATE/rate,.u8=!strcmp(argv[2],"u8"),
                .mute_path=g_getenv("LINRAD_NICAM_MUTE")};
    SDL_SetMainReady();
    SDL_AudioSpec spec={.freq=32000,.format=AUDIO_S16SYS,.channels=2,.samples=512};
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)==0)
        r.device=SDL_OpenAudioDevice(NULL,0,&spec,NULL,0);
    if (!r.device) {
        fprintf(stderr,"NICAM-728 audio: %s\n",SDL_GetError());
        SDL_Quit();
        return 1;
    }
    int error=0;
    if (r.ratio!=1.0) r.converter=src_callback_new(read_float,SRC_SINC_FASTEST,2,&error,&r);
    int result=1;
    if (r.ratio==1.0 || r.converter) {
        SDL_PauseAudioDevice(r.device,0);
        NicamCoreIO io={.read=read_iq,.pcm=play,.quality=quality,.opaque=&r};
        r.rtp=rtp_audio_open();
        uecp_output_open(&r.uecp);
        if (r.uecp.socket) io.metadata=metadata;
        result=nicam_core_run(&io);
        rtp_audio_close(r.rtp);
        g_clear_object(&r.uecp.socket);
        if (!result && !r.failed)
            while (SDL_GetQueuedAudioSize(r.device)) SDL_Delay(2);
        if (r.converter) src_delete(r.converter);
    } else fprintf(stderr,"NICAM-728 resampler: %s\n",src_strerror(error));
    fprintf(stderr,"NICAM-728: %u good frames, %u bad frames\n",r.good,r.bad);
    SDL_CloseAudioDevice(r.device);
    SDL_Quit();
    return result || r.failed;
}
