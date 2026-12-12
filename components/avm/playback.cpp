#include "playback.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <opus/opus.h>
#if __has_include(<codec2/codec2.h>)
#include <codec2/codec2.h>
#else
// The stable 3200-bit/s ABI, also available in runtime-only Linux installs.
CODEC2 *codec2_create(int mode);
void codec2_destroy(CODEC2 *);
void codec2_decode(CODEC2 *, short *, const unsigned char *);
#define CODEC2_MODE_3200 0
#endif
void *wvt_create_auto(int64_t, int64_t, int64_t, double, int64_t, int, int, int);
int wvt_decode(void *, const uint8_t *, int64_t, uint8_t *, uint8_t *, uint8_t *);
void wvt_free(void *);
}

static void check(int result, const char *operation) {
    if (result >= 0) return;
    char reason[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(result, reason, sizeof(reason));
    throw std::runtime_error(std::string(operation) + ": " + reason);
}

AvmPlayback::~AvmPlayback() {
    if (mux) {
        avio_closep(&mux->pb);
        avformat_free_context(mux);
    }
    avcodec_free_context(&encoder);
    av_frame_free(&picture);
    av_packet_free(&packet);
    wvt_free(wavelet);
    if (speech) codec2_destroy(speech);
    if (opus) opus_encoder_destroy(opus);
}

void AvmPlayback::close_mux() {
    if (!mux) return;
    check(av_write_trailer(mux), "flush MPEG-TS");
    check(avio_closep(&mux->pb), "close MPEG-TS output");
    avformat_free_context(mux);
    mux=nullptr;
    video_stream=audio_stream=nullptr;
}

void AvmPlayback::open_mux(bool video, bool audio) {
    video |= video_stream != nullptr;
    audio |= audio_stream != nullptr;
    if (mux && video == (video_stream != nullptr) && audio == (audio_stream != nullptr)) return;
    close_mux();
    check(avformat_alloc_output_context2(&mux,nullptr,"mpegts",nullptr),"create MPEG-TS");
    auto stream=[&](AVMediaType type, AVCodecID codec, int pid) {
        AVStream *s=avformat_new_stream(mux,nullptr);
        if (!s) throw std::bad_alloc();
        s->time_base={1,90000};
        s->codecpar->codec_type=type;
        s->codecpar->codec_id=codec;
        s->id=pid;
        return s;
    };
    if (video) {
        video_stream=stream(AVMEDIA_TYPE_VIDEO,AV_CODEC_ID_MPEG2VIDEO,256);
        video_stream->codecpar->width=width;
        video_stream->codecpar->height=height;
    }
    if (audio) {
        audio_stream=stream(AVMEDIA_TYPE_AUDIO,AV_CODEC_ID_OPUS,257);
        audio_stream->codecpar->sample_rate=48000;
        av_channel_layout_default(&audio_stream->codecpar->ch_layout,1);
    }
    check(avio_open(&mux->pb,"pipe:1",AVIO_FLAG_WRITE),"open player pipe");
    mux->flags |= AVFMT_FLAG_FLUSH_PACKETS;
    mux->max_interleave_delta=200000;
    av_opt_set_int(mux->priv_data,"tables_version",tables_version++ % 32,0);
    av_opt_set(mux->priv_data,"mpegts_flags","initial_discontinuity",0);
    av_opt_set_int(mux->priv_data,"mpegts_copyts",1,0);
    check(avformat_write_header(mux,nullptr),"write MPEG-TS header");

}

// Media arrives in bursts. Advance each track by its signalled duration,
// using the same clock to resume both tracks after an interruption.
int64_t AvmPlayback::timestamp(double arrival,int64_t &next,int64_t duration) {
    if (origin<0) origin=arrival;
    int64_t now=std::llround((arrival-origin)*90000);
    if (next<0 || now-next>45000) next=now;
    int64_t pts=next;
    next+=duration;
    return pts;
}

void AvmPlayback::audio_config(int selected) {
    if (profile==selected) return;
    profile=selected;
    if (speech) { codec2_destroy(speech); speech=nullptr; }
    if (opus) { opus_encoder_destroy(opus); opus=nullptr; }
    if (profile==1) {
        speech=codec2_create(CODEC2_MODE_3200);
        int error=0;
        opus=opus_encoder_create(8000,1,OPUS_APPLICATION_VOIP,&error);
        if (!speech || !opus) throw std::runtime_error("Cannot initialize Codec2 speech playback");
    }
}

void AvmPlayback::opus_packet(const uint8_t *bytes,int count,double arrival) {
    // The TS muxer expects at least two bytes; a one-byte DTX packet is silence.
    int samples=opus_packet_get_nb_samples(bytes,count,48000);
    if (samples<=0) return;
    int64_t pts=timestamp(arrival,next_audio,samples*90000LL/48000);
    if (count<2) return;
    pending.push_back({false,pts,samples*90000LL/48000,{bytes,bytes+count}});
}

void AvmPlayback::audio(const uint8_t *bytes,size_t count,double arrival) {
    if (profile==0 && count>0 && count<=1275) opus_packet(bytes,count,arrival);
    if (profile!=1 || count%8) return;
    for (size_t pos=0;pos<count;pos+=8) {
        short pcm[160];
        uint8_t compressed[256];
        codec2_decode(speech,pcm,bytes+pos);
        int n=opus_encode(opus,pcm,160,compressed,sizeof(compressed));
        if (n<0) throw std::runtime_error(opus_strerror(n));
        opus_packet(compressed,n,arrival);
    }
}

void AvmPlayback::video_config(unsigned w,unsigned h,unsigned fps,bool supported) {
    // The reference codec requires whole 32x16 blocks. Bound allocation
    // before handing dimensions from the air to the decoder.
    if (!supported || !w || !h || w%32 || h%16 || uint64_t(w)*h>1920*1088 ||
        fps<100 || fps>60000) w=h=fps=0;
    if (w==width && h==height && fps==fps_milli) return;
    if (encoder) {
        check(avcodec_send_frame(encoder,nullptr),"drain video encoder");
        encoded_video();
    }
    avcodec_free_context(&encoder);
    av_frame_free(&picture);
    wvt_free(wavelet);
    wavelet=nullptr;
    width=w; height=h; fps_milli=fps;
    if (!width) return;
    wavelet=wvt_create_auto(w,h,64,0.996,60,1,1,-1);
    yuv.resize(size_t(w)*h*3/2);
    if (!wavelet) throw std::runtime_error("Cannot initialize AVM wavelet decoder");
    const AVCodec *codec=avcodec_find_encoder(AV_CODEC_ID_MPEG2VIDEO);
    if (!codec) throw std::runtime_error("MPEG-2 video encoder unavailable");
    encoder=avcodec_alloc_context3(codec);
    picture=av_frame_alloc();
    if (!encoder || !picture) throw std::bad_alloc();
    encoder->width=w; encoder->height=h;
    encoder->pix_fmt=AV_PIX_FMT_YUV420P;
    av_reduce(&encoder->framerate.num,&encoder->framerate.den,fps,1000,100000);
    encoder->time_base=av_inv_q(encoder->framerate);
    frame_number=0;
    encoder->max_b_frames=0;
    encoder->gop_size=1;
    encoder->thread_count=1;
    encoder->flags |= AV_CODEC_FLAG_LOW_DELAY | AV_CODEC_FLAG_QSCALE;
    encoder->strict_std_compliance=FF_COMPLIANCE_EXPERIMENTAL;
    encoder->global_quality=3*FF_QP2LAMBDA;
    check(avcodec_open2(encoder,codec,nullptr),"open MPEG-2 video encoder");
    picture->format=encoder->pix_fmt;
    picture->width=w; picture->height=h;
    picture->quality=encoder->global_quality;
    check(av_frame_get_buffer(picture,32),"allocate video frame");
}

void AvmPlayback::encoded_video() {
    if (!packet && !(packet=av_packet_alloc())) throw std::bad_alloc();
    for (;;) {
        int result=avcodec_receive_packet(encoder,packet);
        if (result==AVERROR(EAGAIN) || result==AVERROR_EOF) return;
        check(result,"encode playback video");
        // The intra-only MPEG-2 encoder has no frame reordering.
        pending.push_back({true,video_timestamps.front(),
                           std::llround(90000000.0/fps_milli),{packet->data,packet->data+packet->size}});
        video_timestamps.pop_front();
        av_packet_unref(packet);
    }
}

void AvmPlayback::video(const uint8_t *bytes,size_t count,double arrival) {
    if (!wavelet) return;
    size_t area=size_t(width)*height;
    if (wvt_decode(wavelet,bytes,count,yuv.data(),yuv.data()+area,yuv.data()+area+area/4)) return;
    check(av_frame_make_writable(picture),"prepare video frame");
    size_t offset=0;
    for (int plane=0;plane<3;++plane) {
        unsigned w=plane ? width/2 : width, h=plane ? height/2 : height;
        for (unsigned row=0;row<h;++row,offset+=w)
            std::memcpy(picture->data[plane]+row*picture->linesize[plane],yuv.data()+offset,w);
    }
    int64_t pts=timestamp(arrival,next_video,std::llround(90000000.0/fps_milli));
    video_timestamps.push_back(pts);
    picture->pts=frame_number++;
    check(avcodec_send_frame(encoder,picture),"submit video frame");
    encoded_video();
}

// Inspect all complete media units in the fragment before publishing the
// program map. The first combined fragment can carry the audio before video
// configuration, or vice versa.
void AvmPlayback::end_fragment() {
    if (pending.empty()) return;
    bool video=false, audio=false;
    for (const auto &unit : pending) {
        if (unit.video) video=true;
        else audio=true;
    }
    open_mux(video,audio);
    if (!packet && !(packet=av_packet_alloc())) throw std::bad_alloc();
    for (const auto &unit : pending) {
        check(av_new_packet(packet,unit.data.size()),"allocate player packet");
        std::memcpy(packet->data,unit.data.data(),unit.data.size());
        packet->stream_index=unit.video ? video_stream->index : audio_stream->index;
        packet->dts=packet->pts=unit.pts;
        packet->duration=unit.duration;
        packet->flags=AV_PKT_FLAG_KEY;
        check(av_interleaved_write_frame(mux,packet),"write player packet");
    }
    pending.clear();
}

void AvmPlayback::finish() {
    if (encoder) {
        check(avcodec_send_frame(encoder,nullptr),"drain playback video");
        encoded_video();
    }
    end_fragment();
    close_mux();
}
