#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include <deque>

struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;
struct AVStream;
struct CODEC2;
struct OpusEncoder;

// Called serially by the RX fragment callback. stdout carries a local TS for
// the existing players. The original fragment-output mode bypasses this class.
class AvmPlayback {
public:
    ~AvmPlayback();
    void audio_config(int profile);
    void video_config(unsigned width, unsigned height, unsigned fps_milli, bool wavelet);
    void audio(const uint8_t *bytes, size_t count, double arrival);
    void video(const uint8_t *bytes, size_t count, double arrival);
    void end_fragment();
    void finish();
private:
    struct AccessUnit {
        bool video;
        int64_t pts, duration;
        std::vector<uint8_t> data;
    };
    std::vector<AccessUnit> pending;
    std::vector<uint8_t> yuv;
    std::deque<int64_t> video_timestamps;
    int64_t frame_number=0;
    void open_mux(bool video, bool audio);
    void close_mux();
    void encoded_video();
    void opus_packet(const uint8_t *data, int count, double arrival);
    int64_t timestamp(double arrival, int64_t &next, int64_t duration);
    AVFormatContext *mux=nullptr;
    AVStream *video_stream=nullptr, *audio_stream=nullptr;
    AVCodecContext *encoder=nullptr;
    AVFrame *picture=nullptr;
    AVPacket *packet=nullptr;
    void *wavelet=nullptr;
    CODEC2 *speech=nullptr;
    OpusEncoder *opus=nullptr;
    int profile=-1;
    unsigned width=0, height=0, fps_milli=0, tables_version=0;
    int64_t next_video=-1, next_audio=-1;
    double origin=-1;
};
