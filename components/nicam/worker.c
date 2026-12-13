#include "worker.h"
#include "../diginicam/pzn.h"
#include "../../src/rtp_audio.h"
#include "../../src/iq_shift.h"
#include "../../src/decoder_monitor.h"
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
    IQShift shift;
    float second[2*BLOCK], interleaved[4*BLOCK], output[4*BLOCK];
    int16_t timeline[2][72*64*2];
} DualInput;

typedef struct {
    DualInput *dual;
    RtpAudio *rtp;
    GSocket *monitor;
    int peak[2];
    unsigned meter_frames;
    SRC_STATE *converter;
    double ratio;
    IQShift shift;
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

static long read_float_block(Receiver *r, size_t count)
{
    size_t width=r->u8 ? 2 : 4;
    size_t bytes=fread(r->raw.bytes,1,count*width,stdin);
    if (ferror(stdin) || bytes%width) r->failed=TRUE;
    size_t frames=bytes/width;
    if (r->u8) {
        for (size_t i=0;i<2*frames;i++)
            r->input[i]=(r->raw.bytes[i]-127.5f)/127.5f;
    } else src_short_to_float_array(r->raw.shorts,r->input,2*frames);
    if (r->dual) {
        memcpy(r->dual->second,r->input,2*frames*sizeof(float));
        iq_shift_process(&r->dual->shift,r->dual->second,frames);
    }
    if (r->shift.offset) iq_shift_process(&r->shift,r->input,frames);
    return frames;
}

static long read_float(void *opaque, float **samples)
{
    Receiver *r=opaque;
    long frames=read_float_block(r,BLOCK);
    *samples=r->input;
    if (r->dual) {
        for (long i=0;i<frames;i++) {
            memcpy(r->dual->interleaved+4*i,r->input+2*i,2*sizeof(float));
            memcpy(r->dual->interleaved+4*i+2,r->dual->second+2*i,2*sizeof(float));
        }
        *samples=r->dual->interleaved;
    }
    return frames;
}

static int read_iq(void *opaque, void *dest, size_t bytes)
{
    Receiver *r=opaque;
    if (r->ratio==1.0 && !r->shift.offset) {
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
        long frames=r->converter ? src_callback_read(r->converter,r->ratio,want,r->output) : read_float_block(r,want);
        if (!frames) {
            if (r->converter && src_error(r->converter)) r->failed=TRUE;
            break;
        }
        src_float_to_short_array(r->converter ? r->output : r->input,(int16_t *)dest+used/2,2*frames);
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
    if (r->monitor) {
        const int16_t *audio=pcm;
        for (size_t i=0;i<bytes/4;i++) {
            for (int ch=0;ch<2;ch++) {
                int magnitude=abs(audio[2*i+ch]);
                r->peak[ch]=MAX(r->peak[ch],magnitude);
            }
            if (++r->meter_frames==3200) {
                DecoderAudioPeak level={DECODER_MONITOR_MAGIC,DECODER_AUDIO_PEAK,
                    {r->peak[0]/32768.f,r->peak[1]/32768.f}};
                g_socket_send(r->monitor,(const char *)&level,sizeof(level),NULL,NULL);
                r->meter_frames=0;
                r->peak[0]=r->peak[1]=0;
            }
        }
    }
    rtp_audio_s16(r->rtp,pcm,bytes/4,32000,2);
    if (r->muted) return 0;
    while (SDL_GetQueuedAudioSize(r->device)>32000*4/10) SDL_Delay(2);
    if (SDL_QueueAudio(r->device,pcm,bytes)==0) return 0;
    r->failed=TRUE;
    return -1;
}

/* Indices 1..7 follow the library's pzn_modes descriptors. */
const char *const pzn_labels[PZN_MODES]={"Auto","PzN 80 QPSK","PzN 80 DX","PzN 112 QPSK",
    "PzN 112 DX","PzN 192 QPSK","PzN 192 DX","PzN 256 QPSK"};

static GSocket *decoder_monitor_open(void)
{
    const char *text=g_getenv("LINRAD_DECODER_MONITOR_PORT");
    guint64 port;
    if (!text || !g_ascii_string_to_unsigned(text,10,1,65535,&port,NULL)) return NULL;
    GInetAddress *ip=g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
    GSocketAddress *dest=g_inet_socket_address_new(ip,port);
    GSocket *socket=g_socket_new(G_SOCKET_FAMILY_IPV4,G_SOCKET_TYPE_DATAGRAM,G_SOCKET_PROTOCOL_UDP,NULL);
    if (socket && !g_socket_connect(socket,dest,NULL,NULL)) g_clear_object(&socket);
    if (socket) g_socket_set_blocking(socket,FALSE);
    g_object_unref(dest);
    g_object_unref(ip);
    return socket;
}

typedef struct {
    PznReceiver rx;
    int16_t *iq, pcm[72*64*2];
    DecoderConstellation packet;
    gint64 next_report;
    int previous_sync, previous_audio, pcm_start;
    unsigned good, bad;
    unsigned channel;
    UecpOutput *uecp;
    gboolean rt_sent;
    char sent_rt[65];
    char reported_id[9];
} PznChannel;

static void pzn_metadata(void *opaque, unsigned type, const uint8_t *data, unsigned size)
{
    PznChannel *ch=opaque;
    char *encoded=size ? g_base64_encode(data,size) : g_strdup("");
    fprintf(stderr,"[pzn-info] %u %u %s\n",ch->channel,type,encoded);
    g_free(encoded);
    if (!type) ch->rt_sent=FALSE;
    if (!ch->uecp || !ch->uecp->socket) return;
    uint8_t wire[UECP_WIRE_MAX];
    if (type==5) {
        size_t n=uecp_write_element(2,data,size,wire);
        uecp_output_send(ch->uecp,wire,n);
    } else if (type==1) {
        char rt[65];
        char *valid=g_utf8_make_valid((const char *)data,size);
        unsigned len=0;
        for (const char *p=valid; *p && len<64; p=g_utf8_next_char(p))
            rt[len++]=g_ascii_isprint(*p) ? *p : '?';
        rt[len]=0;
        g_free(valid);
        if (ch->rt_sent && !strcmp(rt,ch->sent_rt)) return;
        size_t n=uecp_write_element(10,(uint8_t *)rt,len,wire);
        if (uecp_output_send(ch->uecp,wire,n)) {
            strcpy(ch->sent_rt,rt);
            ch->rt_sent=TRUE;
        }
    }
}

static int decode_pzn(PznChannel *ch, const PznMode *selected, int samples, int rate,
                      int overlap, gboolean final, GSocket *monitor, const char *tag)
{
    PznConstellation plot;
    G_STATIC_ASSERT(PZN_PLOT_POINTS<=DECODER_POINTS);
    PznWindowInfo info;
    int bytes=pzn_receive_s16_window(&ch->rx,selected,ch->iq,samples,rate,overlap,final,(uint8_t *)ch->pcm,&info,monitor ? &plot : NULL);
    if (bytes<0) {
        fprintf(stderr,"digiNICAM: could not process IQ window\n");
        return -1;
    }
    if (monitor && (plot.count || ch->packet.count)) {
        ch->packet.type=ch->rx.lock && ch->rx.lock->dx ? DECODER_DX_SOFT_BITS : DECODER_CONSTELLATION;
        ch->packet.count=plot.count;
        memcpy(ch->packet.iq,plot.iq,2*plot.count*sizeof(float));
        g_socket_send(monitor,(const char *)&ch->packet,sizeof(ch->packet),NULL,NULL);
    }
    ch->pcm_start=info.pcm_start;
    ch->good+=info.good;
    ch->bad+=info.bad;
    int sync=info.sync ? (int)(info.sync-pzn_modes)+1 : 0;
    int audio=info.good ? sync : 0;
    gint64 now=g_get_monotonic_time();
    const char *id=ch->rx.id_positions==255 && audio ? ch->rx.station_id : "";
    if (sync!=ch->previous_sync || audio!=ch->previous_audio || strcmp(id,ch->reported_id) || now>=ch->next_report || final) {
        fprintf(stderr,"[%s] mode=%d sync=%d good=%u bad_crc=%u sequence=%u aux=%04X id=%s\n",
                tag,audio,sync,ch->good,ch->bad,info.sequence,info.header_data,id);
        g_strlcpy(ch->reported_id,id,sizeof(ch->reported_id));
        fflush(stderr);
        ch->previous_sync=sync;
        ch->previous_audio=audio;
        ch->next_report=now+500000;
    }
    return bytes;
}

static int read_dual_iq(Receiver *r, int16_t *first, int16_t *second, int wanted)
{
    int used=0;
    while (used<wanted && !r->failed) {
        int count=MIN(wanted-used,BLOCK);
        long frames;
        if (r->converter) {
            frames=src_callback_read(r->converter,r->ratio,count,r->dual->output);
            if (!frames && src_error(r->converter)) r->failed=TRUE;
            for (long i=0;i<frames;i++) {
                memcpy(r->input+2*i,r->dual->output+4*i,2*sizeof(float));
                memcpy(r->dual->second+2*i,r->dual->output+4*i+2,2*sizeof(float));
            }
        } else frames=read_float_block(r,count);
        if (!frames) break;
        src_float_to_short_array(r->input,first+2*used,2*frames);
        src_float_to_short_array(r->dual->second,second+2*used,2*frames);
        used+=frames;
    }
    return used;
}

/* Keep the eight overlapping periods in place until the next decode.
 * Each carrier has its own frame phase and can acquire or drop lock independently. */
static int play_dual_window(Receiver *r, PznChannel channels[2], const int bytes[2],
                            int samples, int period, gboolean final)
{
    int frames=samples*64/period;
    int emit=final ? frames : frames-8*64;
    for (int i=0;i<2;i++) {
        int start=MIN(channels[i].pcm_start,frames);
        int length=MIN(bytes[i]/4,frames-start);
        memcpy(r->dual->timeline[i]+2*start,channels[i].pcm,length*4);
    }
    int16_t *mixed=channels[0].pcm;
    for (int i=0;i<2*emit;i++)
        mixed[i]=(r->dual->timeline[0][i]+r->dual->timeline[1][i])/2;
    for (int i=0;i<2;i++) {
        int16_t *audio=r->dual->timeline[i];
        memmove(audio,audio+2*emit,(frames-emit)*4);
        memset(audio+2*(frames-emit),0,sizeof(r->dual->timeline[i])-(frames-emit)*4);
    }
    return play(r,mixed,emit*4);
}

static int play_pzn(Receiver *r,int mode,int rate)
{
    const PznMode *selected=mode ? &pzn_modes[mode-1] : NULL;
    int period=rate/500, overlap=0, count=r->dual ? 2 : 1;
    PznChannel *channels=g_new0(PznChannel,count);
    for (int i=0;i<count;i++) {
        channels[i].rx.metadata=pzn_metadata;
        channels[i].rx.metadata_context=&channels[i];
        channels[i].channel=i+1;
        if (!i) channels[i].uecp=&r->uecp;
        channels[i].iq=g_new(int16_t,72*period*2);
        channels[i].previous_sync=channels[i].previous_audio=-1;
        channels[i].packet.magic=DECODER_MONITOR_MAGIC;
        channels[i].packet.type=DECODER_CONSTELLATION;
    }
    pzn_codec_init();
    for (;;) {
        int start=overlap*period*2, wanted=64*period;
        int got=r->dual ? read_dual_iq(r,channels[0].iq+start,channels[1].iq+start,wanted)
                        : read_iq(r,channels[0].iq+start,4*wanted)/4;
        int samples=overlap*period+got;
        gboolean final=got<wanted;
        if (samples<6*period || r->failed) break;
        int bytes[2]={0};
        for (int i=0;i<count;i++) {
            bytes[i]=decode_pzn(&channels[i],selected,samples,rate,overlap,final,
                                i ? NULL : r->monitor,i ? "diginicam2" : "diginicam");
            if (bytes[i]<0) r->failed=TRUE;
        }
        if (r->failed) break;
        if (r->dual) {
            if (play_dual_window(r,channels,bytes,samples,period,final)) break;
        } else if (bytes[0] && play(r,channels[0].pcm,bytes[0])) break;
        if (final) break;
        overlap=8;
        for (int i=0;i<count;i++)
            memmove(channels[i].iq,channels[i].iq+2*(samples-overlap*period),overlap*period*4);
    }
    for (int i=0;i<count;i++) g_free(channels[i].iq);
    g_free(channels);
    return r->failed;
}

int nicam_worker(int argc, char **argv)
{
    gboolean digi=!strcmp(argv[0],"--decoder-worker=diginicam");
    int mode=0;
    if (digi ? (argc<4 || argc>6) : argc!=3) return 2;
    if (digi) {
        while (mode<PZN_MODES && strcmp(argv[3],pzn_labels[mode])) mode++;
        if (mode==PZN_MODES) return 2;
    }
    const char *name=digi ? "digiNICAM" : "NICAM-728";
    char *end=NULL;
    long rate=strtol(argv[1],&end,10);
    if (*end || rate<NICAM_MIN_RATE || rate>NICAM_MAX_RATE ||
        (strcmp(argv[2],"s16") && strcmp(argv[2],"u8"))) return 2;
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
#endif
    /* Use the input clock directly when the PzN window has an integral
     * number of samples per frame. Bound DSP cost at wide SDR rates. */
    int core_rate=digi && rate%500==0 && rate<=2400000 ? rate : CORE_RATE;
    Receiver r={.ratio=(double)core_rate/rate,.u8=!strcmp(argv[2],"u8"),
                .mute_path=g_getenv("LINRAD_NICAM_MUTE")};
    if (digi && argc>=5) {
        gint64 offset;
        if (!g_ascii_string_to_signed(argv[4],10,-50000000,50000000,&offset,NULL) ||
            iq_shift_init(&r.shift,rate,offset)) return 2;
    }
    if (digi && argc==6) {
        gint64 offset;
        r.dual=g_new0(DualInput,1);
        if (!g_ascii_string_to_signed(argv[5],10,-50000000,50000000,&offset,NULL) ||
            iq_shift_init(&r.dual->shift,rate,offset)) {
            g_free(r.dual);
            return 2;
        }
    }
    SDL_SetMainReady();
    SDL_AudioSpec spec={.freq=32000,.format=AUDIO_S16SYS,.channels=2,.samples=512};
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)==0)
        r.device=SDL_OpenAudioDevice(NULL,0,&spec,NULL,0);
    if (!r.device) {
        fprintf(stderr,"%s audio: %s\n",name,SDL_GetError());
        g_free(r.dual);
        SDL_Quit();
        return 1;
    }
    int error=0;
    if (r.ratio!=1.0) r.converter=src_callback_new(read_float,SRC_SINC_FASTEST,r.dual ? 4 : 2,&error,&r);
    int result=1;
    if (r.ratio==1.0 || r.converter) {
        SDL_PauseAudioDevice(r.device,0);
        NicamCoreIO io={.read=read_iq,.pcm=play,.quality=quality,.opaque=&r};
        r.monitor=decoder_monitor_open();
        r.rtp=rtp_audio_open();
        uecp_output_open(&r.uecp);
        if (r.uecp.socket) io.metadata=metadata;
        result=digi ? play_pzn(&r,mode,core_rate) : nicam_core_run(&io);
        g_clear_object(&r.monitor);
        rtp_audio_close(r.rtp);
        g_clear_object(&r.uecp.socket);
        if (!result && !r.failed)
            while (SDL_GetQueuedAudioSize(r.device)) SDL_Delay(2);
        if (r.converter) src_delete(r.converter);
    } else fprintf(stderr,"%s resampler: %s\n",name,src_strerror(error));
    if (!digi) fprintf(stderr,"NICAM-728: %u good frames, %u bad frames\n",r.good,r.bad);
    g_free(r.dual);
    SDL_CloseAudioDevice(r.device);
    SDL_Quit();
    return result || r.failed;
}
