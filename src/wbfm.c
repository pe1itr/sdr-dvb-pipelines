#include "wbfm.h"
#include "../components/uecp/output.h"
#include "rtp_audio.h"
#include "../components/fmatv/analog/fm_demod.h"
#include "../components/oirt/stereo.h"
#include "decoder_monitor.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <glib.h>
#include <samplerate.h>
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

enum { MPX_RATE=RDS_MPX_RATE, AUDIO_RATE=48000, PERIOD=240, MAX_TAPS=641, BLOCK=4096 };
typedef struct {
    float previous_i,previous_q;
    double pilot_s,pilot_c,filtered_s,filtered_c,dc;
    double sine[PERIOD];
    float taps[MAX_TAPS],sum[2*MAX_TAPS],difference[2*MAX_TAPS];
    OirtStereo polar;
    int oirt,tap_count;
    int phase,pos,decimation;
    float audio_peak[2];
    double audio[2],alpha,blend_sum,iq_power_sum,iq_power_squared_sum;
    double mpx_peak, mpx_square_sum, mpx_seconds[60];
    unsigned mpx_samples, mpx_slot, mpx_seconds_ready;
    unsigned iq_power_count;
} Stereo;

static void stereo_init(Stereo *s,int emphasis,int oirt) {
    s->oirt=oirt;
    s->tap_count=oirt ? MAX_TAPS : 193;
    if (oirt) oirt_stereo_init(&s->polar);
    for (int k=0;k<PERIOD;k++) s->sine[k]=sin(2*G_PI*k/PERIOD);
    // Filter both matrix components identically before decimating to 48 kHz.
    double gain=0;
    for (int k=0;k<s->tap_count;k++) {
        int n=k-s->tap_count/2;
        double w=2*G_PI*k/(s->tap_count-1);
        double cutoff=(oirt ? 15625.0 : 16000.0)/MPX_RATE;
        s->taps[k]=(n ? sin(2*G_PI*cutoff*n)/(G_PI*n) : 2*cutoff)*
            (.42-.5*cos(w)+.08*cos(2*w));
        gain+=s->taps[k];
    }
    for (int k=0;k<s->tap_count;k++) s->taps[k]/=gain;
    s->alpha=emphasis ? -expm1(-1e6/(emphasis*AUDIO_RATE)) : 1;
}

static double ccir_difference(Stereo *s,double m,double *blend) {
    // Quadrature detection tracks the phase of the 19 kHz pilot. Squaring
    // its phasor gives the phase of the suppressed 38 kHz stereo carrier.
    int phase=s->phase;
    s->phase=(phase+19)%PERIOD;
    const double beta=.0026;
    s->pilot_s+=beta*(m*s->sine[phase]-s->pilot_s);
    s->pilot_c+=beta*(m*s->sine[(phase+PERIOD/4)%PERIOD]-s->pilot_c);
    s->filtered_s+=beta*(s->pilot_s-s->filtered_s);
    s->filtered_c+=beta*(s->pilot_c-s->filtered_c);
    double a=s->filtered_s,b=s->filtered_c,power=a*a+b*b;
    *blend=CLAMP((power-.0001)/.0003,0.,1.);
    double carrier=((a*a-b*b)*s->sine[(2*phase)%PERIOD]+
        2*a*b*s->sine[(2*phase+PERIOD/4)%PERIOD])/MAX(power,1e-10);
    return 2*m*carrier*(*blend);
}

typedef struct {
    uint16_t pi;
    uint8_t ps[8], rt[64];
    int have_ps, rt_length;
} SentRds;

static gboolean send_element(UecpOutput *out, uint8_t mec, const uint8_t *data, size_t length) {
    uint8_t wire[UECP_WIRE_MAX];
    size_t size=uecp_write_element(mec,data,length,wire);
    return uecp_output_send(out,wire,size);
}

static void forward_rds(UecpOutput *out, SentRds *sent, const RdsDecoder *decoder, const RdsInfo *r) {
    if (!r->pi || !r->detected || r->pi_age_ms>=500) return;
    if (r->pi!=sent->pi) {
        uint8_t pi[]={r->pi>>8, (uint8_t)r->pi};
        if (!send_element(out,1,pi,sizeof(pi))) return;
        *sent=(SentRds){.pi=r->pi,.rt_length=-1};
    }
    if (rds_complete_ps(decoder) && (!sent->have_ps || memcmp(sent->ps,r->ps,8)) &&
        send_element(out,2,r->ps,8)) {
        memcpy(sent->ps,r->ps,8);
        sent->have_ps=1;
    }
    if (rds_complete_rt(decoder) &&
        (sent->rt_length!=r->rt_length || memcmp(sent->rt,r->rt,r->rt_length)) &&
        send_element(out,10,r->rt,r->rt_length)) {
        memcpy(sent->rt,r->rt,r->rt_length);
        sent->rt_length=r->rt_length;
    }
}

static void reset_fft_detector(FMDemod *fft) {
    fm_demod_init(fft,MPX_RATE,75000,0,1);
    fft->mode=1;
}

static int decode(Stereo *s,const float *iq,const float *fm1,int count,float *pcm,RdsDecoder *rds) {
    int out=0;
    s->iq_power_count+=count;
    for (int n=0;n<count;n++) {
        float i=iq[2*n],q=iq[2*n+1];
        double iq_power=(double)i*i+(double)q*q;
        s->iq_power_sum+=iq_power;
        s->iq_power_squared_sum+=iq_power*iq_power;
        double m=fm1 ? fm1[n] : atan2f(q*s->previous_i-i*s->previous_q,i*s->previous_i+q*s->previous_q)
            *(MPX_RATE/(2*G_PI*75000));
        s->previous_i=i; s->previous_q=q;
        s->dc+=.0002*(m-s->dc);
        m-=s->dc;
        // Composite deviation in units of 75 kHz, before stereo decoding and de-emphasis.
        s->mpx_peak=MAX(s->mpx_peak,fabs(m));
        s->mpx_square_sum+=m*m;
        if (++s->mpx_samples==MPX_RATE) {
            s->mpx_seconds[s->mpx_slot]=s->mpx_square_sum/MPX_RATE;
            s->mpx_slot=(s->mpx_slot+1)%G_N_ELEMENTS(s->mpx_seconds);
            if (s->mpx_seconds_ready<G_N_ELEMENTS(s->mpx_seconds)) s->mpx_seconds_ready++;
            s->mpx_samples=0;
            s->mpx_square_sum=0;
        }
        rds_sample(rds,(float)m);
        double blend;
        double difference=s->oirt ? oirt_difference(&s->polar,m,&blend) : ccir_difference(s,m,&blend);
        int p=s->pos;
        s->sum[p]=s->sum[p+s->tap_count]=m;
        s->difference[p]=s->difference[p+s->tap_count]=difference;
        s->pos=(p+1)%s->tap_count;
        if (++s->decimation!=MPX_RATE/AUDIO_RATE) continue;
        s->decimation=0;
        s->blend_sum+=blend;
        float sum=0,diff=0;
        for (int k=0;k<s->tap_count;k++) {
            sum+=s->taps[k]*s->sum[s->pos+k];
            diff+=s->taps[k]*s->difference[s->pos+k];
        }
        for (int ch=0;ch<2;ch++) {
            double sample=sum+(ch ? -diff : diff);
            s->audio[ch]+=s->alpha*(sample-s->audio[ch]);
            pcm[out]=CLAMP(s->audio[ch],-1.,1.);
            s->audio_peak[ch]=MAX(s->audio_peak[ch],fabsf(pcm[out]));
            out++;
        }
    }
    return out;
}

int wbfm_worker(int argc,char **argv) {
    gboolean fft_mode=argc>4 && !strcmp(argv[argc-1],"--fm1");
    if (fft_mode) argc--;
    if (argc!=4 && argc!=5) return 2;
    int oirt=!strcmp(argv[0],"--decoder-worker=wbfm-oirt");
    int rate=atoi(argv[1]),emphasis=atoi(argv[3]);
    gboolean u8=!strcmp(argv[2],"u8");
    if (rate<WBFM_MIN_RATE || rate>WBFM_MAX_RATE || (!u8 && strcmp(argv[2],"s16")) ||
        (emphasis!=0 && emphasis!=50 && emphasis!=75)) return 2;
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
#endif
    SDL_SetMainReady();
    SDL_AudioSpec spec={.freq=AUDIO_RATE,.format=AUDIO_F32SYS,.channels=2,.samples=1024};
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)<0) {
        fprintf(stderr,"WBFM audio: %s\n",SDL_GetError()); return 1;
    }
    SDL_AudioDeviceID device=SDL_OpenAudioDevice(NULL,0,&spec,NULL,0);
    if (!device) { fprintf(stderr,"WBFM audio: %s\n",SDL_GetError()); SDL_Quit(); return 1; }
    gboolean playing=FALSE;
    int error=0;
    SRC_STATE *filter=src_new(SRC_SINC_FASTEST,2,&error);
    Stereo stereo={0};
    stereo_init(&stereo,emphasis,oirt);
    float input[2*BLOCK],iq[2*BLOCK],pcm[2*BLOCK];
    IQ fft_iq[BLOCK];
    float composite[BLOCK];
    G_STATIC_ASSERT(sizeof(IQ)==2*sizeof(float));
    FMDemod fft;
    reset_fft_detector(&fft);
    const char *detector_file=g_getenv("LINRAD_WBFM_DETECTOR");
    gint64 next_detector_check=0;
    unsigned char raw[4*BLOCK];
    const char *mute_file=g_getenv("LINRAD_WBFM_MUTE");
    gboolean muted=FALSE;
    gint64 next_check=0;
    const char *port_text=g_getenv("LINRAD_DECODER_MONITOR_PORT");
    int port=port_text ? atoi(port_text) : 0;
    struct sockaddr_in destination={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK),
        .sin_port=htons(port)};
    int monitor=port>0 && port<=65535 ? socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0) : -1;
    DecoderWbfm report={.magic=DECODER_MONITOR_MAGIC,.type=DECODER_WBFM,.mpx_peak_khz=NAN,.mpx_power_dbr=NAN,.signal_dbfs=NAN,.snr_db=NAN};
    RtpAudio *rtp=rtp_audio_open();
    UecpOutput output={0};
    uecp_output_open(&output);
    SentRds sent={0};
    RdsDecoder *rds=rds_create();
    if (!rds) error=-1;
    char *tuned=argc==5 ? g_build_filename(argv[4],"tuned",NULL) : NULL;
    uint64_t consumed=0,boundary=0;
    unsigned requested=0;
    gint64 check_tune=0;
    int measured_frames=0;
    while (!error) {
        int bytes=u8 ? 2 : 4;
        size_t n=fread(raw,1,BLOCK*bytes,stdin);
        if (ferror(stdin) || n%bytes) { error=-1; break; }
        size_t skip=0;
        gint64 now=g_get_monotonic_time();
        if (detector_file && now>=next_detector_check) {
            char *value=NULL;
            if (g_file_get_contents(detector_file,&value,NULL,NULL) &&
                (!strcmp(value,"fm0") || !strcmp(value,"fm1"))) {
                gboolean requested_fft=!strcmp(value,"fm1");
                if (requested_fft && !fft_mode) {
                    reset_fft_detector(&fft);
                }
                fft_mode=requested_fft;
            }
            g_free(value);
            next_detector_check=now+100000;
        }
        if (tuned && now>=check_tune) {
            char *ack=NULL;
            if (g_file_get_contents(tuned,&ack,NULL,NULL)) {
                unsigned gen;
                unsigned long long offset;
                if (sscanf(ack,"%u %*f %llu",&gen,&offset)==2 && gen>requested) {
                    requested=gen; boundary=offset;
                }
                g_free(ack);
            }
            check_tune=now+25000;
        }
        if (requested!=report.generation && consumed+n>=boundary) {
            // Queued pre-tune IQ is tagged with the old generation. Start the
            // resampler and decoder with only samples beyond the source ack.
            if (boundary>consumed) skip=boundary-consumed;
            src_reset(filter);
            rtp_audio_reset(rtp);
            reset_fft_detector(&fft);
            memset(&stereo,0,sizeof(stereo)); stereo_init(&stereo,emphasis,oirt);
            rds_reset(rds); measured_frames=0; sent=(SentRds){0};
            report=(DecoderWbfm){.magic=DECODER_MONITOR_MAGIC,.type=DECODER_WBFM,.generation=requested,.mpx_peak_khz=NAN,.mpx_power_dbr=NAN,.signal_dbfs=NAN,.snr_db=NAN};
        }
        consumed+=n;
        n-=skip;
        const unsigned char *data=raw+skip;
        for (size_t k=0;k<2*n/bytes;k++)
            input[k]=u8 ? (data[k]-127.5f)/128.f :
                (int16_t)(data[2*k] | data[2*k+1]<<8)/32768.f;
        SRC_DATA block={.data_in=input,.input_frames=(long)n/bytes,.data_out=iq,
            .output_frames=BLOCK,.src_ratio=(double)MPX_RATE/rate,.end_of_input=feof(stdin)};
        do {
            error=src_process(filter,&block);
            if (error) break;
            if (fft_mode) {
                memcpy(fft_iq,iq,block.output_frames_gen*sizeof(IQ));
                fm_demod_process(&fft,fft_iq,composite,block.output_frames_gen);
            }
            int samples=decode(&stereo,iq,fft_mode ? composite : NULL,block.output_frames_gen,pcm,rds);
            measured_frames+=samples/2;
            uint16_t previous_pi=report.rds.pi;
            uint8_t detected=report.rds.detected;
            rds_snapshot(rds,&report.rds);
            if (output.socket) forward_rds(&output,&sent,rds,&report.rds);
            gboolean heartbeat=measured_frames>=AUDIO_RATE/10;
            if (heartbeat) {
                memcpy(report.audio_peak,stereo.audio_peak,sizeof(report.audio_peak));
                memset(stereo.audio_peak,0,sizeof(stereo.audio_peak));
                report.mpx_peak_khz=75*stereo.mpx_peak;
                stereo.mpx_peak=0;
                if (stereo.mpx_seconds_ready==G_N_ELEMENTS(stereo.mpx_seconds)) {
                    double sum=0;
                    for (unsigned k=0;k<G_N_ELEMENTS(stereo.mpx_seconds);k++) sum+=stereo.mpx_seconds[k];
                    // 0 dBr is the mean square of a sine with 19 kHz peak deviation.
                    report.mpx_power_dbr=sum>0 ? 10*log10(sum/60 * 2*(75./19)*(75./19)) : -INFINITY;
                }
                // Average the decoder's stereo blend, with hysteresis for weak pilots.
                report.stereo=stereo.blend_sum>measured_frames*(report.stereo ? .25 : .75);
                // M2M4 estimate for constant-envelope FM in additive complex Gaussian noise.
                double mean=stereo.iq_power_sum/stereo.iq_power_count;
                double fourth=stereo.iq_power_squared_sum/stereo.iq_power_count;
                double coherent=sqrt(MAX(0.,2*mean*mean-fourth));
                double noise=mean-coherent;
                report.snr_db=coherent>0 && noise>0 ? 10*log10(coherent/noise) : NAN;
                stereo.iq_power_squared_sum=0;
                report.signal_dbfs=stereo.iq_power_sum>0 ?
                    10*log10(stereo.iq_power_sum/stereo.iq_power_count) : -INFINITY;
                stereo.iq_power_sum=0;
                stereo.iq_power_count=0;
                stereo.blend_sum=0;
                measured_frames=0;
            }
            if (monitor>=0 && (heartbeat || report.rds.pi!=previous_pi || report.rds.detected!=detected)) {
                report.sequence++;
                sendto(monitor,&report,sizeof(report),0,(struct sockaddr *)&destination,sizeof(destination));
            }
            gint64 now=g_get_monotonic_time();
            if (mute_file && now>=next_check) {
                char *value=NULL;
                if (g_file_get_contents(mute_file,&value,NULL,NULL)) muted=value[0]=='1';
                g_free(value); next_check=now+100000;
            }
            rtp_audio_float(rtp,pcm,samples/2);
            if (muted) memset(pcm,0,samples*sizeof(float));
            while (SDL_GetQueuedAudioSize(device)>AUDIO_RATE*2*sizeof(float)/10) SDL_Delay(5);
            if (samples && SDL_QueueAudio(device,pcm,samples*sizeof(float))<0) { error=-1; break; }
            if (!playing && SDL_GetQueuedAudioSize(device)>=3*spec.samples*2*sizeof(float)) {
                SDL_PauseAudioDevice(device,0);
                playing=TRUE;
            }
            block.data_in+=2*block.input_frames_used;
            block.input_frames-=block.input_frames_used;
        } while (block.input_frames || (block.end_of_input && block.output_frames_gen==BLOCK));
        if (feof(stdin)) break;
    }
    if (error) fprintf(stderr,"WBFM: %s\n",error>0 ? src_strerror(error) : "IQ input or audio output failed");
    else {
        if (!playing) SDL_PauseAudioDevice(device,0);
        while (SDL_GetQueuedAudioSize(device)) SDL_Delay(5);
    }
    rtp_audio_close(rtp);
    g_clear_object(&output.socket);
    rds_destroy(rds); g_free(tuned);
    if (monitor>=0) close(monitor);
    if (filter) src_delete(filter);
    SDL_CloseAudioDevice(device);
    SDL_Quit();
    return !!error;
}
