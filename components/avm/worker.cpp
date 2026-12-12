#include "avm_sh.h"
#include "playback.h"
#include <exception>

#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <string>
#include <vector>

// C ABI of the AVM 1.1.9 media deframer (framing.cpp).
extern "C" {
void *df_create(int size);
void df_free(void *session);
int df_push(void *session, const unsigned char *data, int size, double now);
int df_event_type(void *session, int index);
int df_event_len(void *session, int index);
void df_event_data(void *session, int index, unsigned char *data);
}

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static bool parse_unsigned(const char *text, unsigned &number) {
    const char *end = text + std::strlen(text);
    auto result = std::from_chars(text, end, number);
    return result.ec == std::errc{} && result.ptr == end;
}

struct Output {
    AvmPlayback *playback = nullptr;
    void *deframer = nullptr;
    unsigned long long fragments = 0, bytes = 0;
    std::chrono::steady_clock::time_point next_report{};
    std::atomic<bool> done{false};
    std::atomic<bool> failed{false};
};

// Keep each event on one log line. Station IDs may arrive one character at a time.
static std::string display_text(const unsigned char *data, size_t length) {
    std::string text(reinterpret_cast<const char *>(data), length);
    for (char &c : text)
        if (static_cast<unsigned char>(c) < 32 || c == 127) c = c == 0 ? '-' : ' ';
    return text;
}

static void service_events(Output &out, const unsigned char *bytes, size_t count, double now) {
    enum { audio_config=1, audio_packet=2, video_config=3, video_packet=4, station=5, tentative=6, message=7, reset=8 };
    void *df=out.deframer;
    int events = df_push(df, bytes, static_cast<int>(count), now);
    for (int i = 0; i < events; ++i) {
        int type = df_event_type(df, i);
        if (type == reset) {
            std::fprintf(stderr, "[avm] station=—\n");
            continue;
        }
        bool media = out.playback && (type == audio_packet || type == video_packet);
        if (!media && type != audio_config && type != video_config && type != station &&
            type != tentative && type != message) continue;
        std::vector<unsigned char> data(df_event_len(df, i));
        df_event_data(df, i, data.data());
        if (out.playback && type == audio_packet) out.playback->audio(data.data(), data.size(), now);
        if (out.playback && type == video_packet) out.playback->video(data.data(), data.size(), now);
        if (type == audio_config && !data.empty()) {
            if (out.playback) out.playback->audio_config(data[0]);
            std::fprintf(stderr, "[avm] audio=%s\n", data[0] == 0 ? "Opus" : "Codec2 3200");
        }
        if (type == video_config && data.size() >= 6) {
            unsigned w = data[0]*256 + data[1], h = data[2]*256 + data[3];
            double fps = (data[4]*256 + data[5])/1000.0;
            auto codec = data.size() >= 10 ? display_text(data.data()+6, 4) : "?";
            if (out.playback) out.playback->video_config(w,h,data[4]*256+data[5],codec=="WVT8");
            std::fprintf(stderr, "[avm] video=%s %ux%u %.3g fps\n", codec.c_str(), w, h, fps);
        }
        if ((type == station || type == tentative) && !data.empty()) {
            auto id = display_text(data.data(), data.size());
            id.erase(id.find_last_not_of(' ') + 1);
            std::fprintf(stderr, "[avm] station=%s (%s)\n", id.c_str(),
                         type == station ? "CRC OK" : "tentative");
        }
        if (type == message && data.size() > 4)
            std::fprintf(stderr, "[avm] message=%s\n", display_text(data.data()+4, data.size()-4).c_str());
    }
}

static void write_fragment(void *user, const unsigned char *data, size_t count) {
    auto &output = *static_cast<Output *>(user);
    if (!output.playback && !output.failed && (std::fwrite(data, 1, count, stdout) != count || std::fflush(stdout)))
        output.failed = true;
    if (output.failed) return;
    ++output.fragments;
    output.bytes += count;
    auto now = std::chrono::steady_clock::now();
    try {
        service_events(output, data, count, std::chrono::duration<double>(now.time_since_epoch()).count());
        if (output.playback) output.playback->end_fragment();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[avm] Playback failed: %s\n", error.what());
        output.failed=true;
        return;
    }
    if (now >= output.next_report) {
        std::fprintf(stderr, "[avm] fragments=%llu bytes=%llu\n", output.fragments, output.bytes);
        output.next_report = now + std::chrono::seconds(1);
    }
}

int main(int argc, char **argv) {
    bool play=argc==5 && std::strcmp(argv[4],"--playback-ts")==0;
    if (play) --argc;
    unsigned rate = 0, width = 0;
    bool sh = argc == 4 && std::strncmp(argv[3], "SH", 2) == 0;
    if (argc != 4 || !parse_unsigned(argv[1], rate) || (!sh && std::strncmp(argv[3], "VU", 2) != 0) || !parse_unsigned(argv[3] + 2, width) ||
        (std::strcmp(argv[2], "u8") && std::strcmp(argv[2], "s16") && std::strcmp(argv[2], "cf32"))) {
        std::fprintf(stderr, "Usage: avm_worker RATE_HZ u8|s16|cf32 VU80|VU160|VU250|SH10|SH20|SH40 [--playback-ts]\n");
        return 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    AvmPlayback playback;
    Output output;
    if (play) output.playback=&playback;
    output.deframer = df_create(sh ? AVM_SH_FRAGMENT_BYTES : avm_vu_fragment_bytes(width));
    avm_vu_callbacks cb{};
    cb.data = write_fragment;
    cb.log = [](void *, const char *line) { std::fprintf(stderr, "%s\n", line); };
    cb.done = [](void *user) { static_cast<Output *>(user)->done = true; };
    cb.user = &output;
    auto *rx = sh ? avm_sh_open_rx(width, rate, &cb) : avm_vu_open(AVM_VU_RX, width, rate, &cb);
    if (!rx) {
        std::fprintf(stderr, "Cannot open AVM receiver for %s at %u samples/s\n", argv[3], rate);
        df_free(output.deframer);
        return 1;
    }

    avm_vu_iq_format format = AVM_VU_CF32;
    if (std::strcmp(argv[2], "u8") == 0) format = AVM_VU_U8;
    if (std::strcmp(argv[2], "s16") == 0) format = AVM_VU_S16LE;
    unsigned char raw[32768];
    bool ok = true;
    while (!output.failed) {
        size_t count = std::fread(raw, 1, sizeof(raw), stdin);
        if (std::ferror(stdin) || avm_vu_rx_push_iq(rx, format, raw, count)) {
            std::fprintf(stderr, "Unreadable or incomplete IQ sample\n");
            ok = false;
            break;
        }
        if (!count) break;
    }
    if (ok && !output.failed) {
        avm_vu_end_input(rx);
        while (!output.done && !output.failed)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    avm_vu_close(rx);
    df_free(output.deframer);
    if (play && ok && !output.failed) {
        try {
            playback.finish();
        } catch (const std::exception &error) {
            std::fprintf(stderr, "[avm] Playback failed: %s\n", error.what());
            return 1;
        }
    }
    std::fprintf(stderr, "[avm] fragments=%llu bytes=%llu\n", output.fragments, output.bytes);
    if (output.failed) std::fprintf(stderr, "Cannot write AVM payload\n");
    return ok && !output.failed ? 0 : 1;
}
