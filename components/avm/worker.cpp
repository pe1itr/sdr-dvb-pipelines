#include "avm_sh.h"
#include "rx_engine.h"
#include <cstdlib>
extern "C" {
#include <libavformat/avio.h>
}
#include "playback.h"
#include "../../src/decoder_monitor.h"
#include <complex>
#include "../../src/iq_shift.h"
#include <exception>

#include <algorithm>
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
    AVIOContext *monitor = nullptr;
    AVIOContext *spectrum = nullptr;
    AvmPlayback *playback = nullptr;
    void *deframer = nullptr;
    unsigned long long fragments = 0, bytes = 0;
    std::chrono::steady_clock::time_point next_report{};
    std::atomic<bool> done{false};
    std::atomic<bool> failed{false};
};

void linrad_avm_symbols(void *user, const std::complex<double> *symbols, std::size_t count) {
    auto &output = *static_cast<Output *>(user);
    if (!output.monitor || !count) return;
    DecoderConstellation frame{DECODER_MONITOR_MAGIC, DECODER_CONSTELLATION,
                               static_cast<uint32_t>(std::min<size_t>(count, DECODER_POINTS)), {}};
    for (size_t i = 0; i < frame.count; ++i) {
        const auto &symbol = symbols[i * count / frame.count];
        frame.iq[2*i] = static_cast<float>(symbol.real());
        frame.iq[2*i+1] = static_cast<float>(symbol.imag());
    }
    avio_write(output.monitor, reinterpret_cast<const unsigned char *>(&frame), sizeof(frame));
    avio_flush(output.monitor);
}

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

// The modem produces spectra of the tuned channel even
// before acquisition. Keep the plot telemetry out of the media and log pipes.
static void modem_log(void *user, const char *line) {
    auto &out = *static_cast<Output *>(user);
    if (std::strncmp(line, "[waterfall] ", 12) == 0) {
        if (out.spectrum) {
            avio_write(out.spectrum, reinterpret_cast<const unsigned char *>(line), std::strlen(line));
            avio_flush(out.spectrum);
        }
    } else if (std::strncmp(line, "[spectrum] ", 11) != 0) {
        std::fprintf(stderr, "%s\n", line);
    }
}

// Mix before the modem resamples. Keep the oscillator phase across reads.
static int push_iq(void *rx, IQShift &shift, avm_vu_iq_format format,
                        const unsigned char *raw, size_t count) {
    size_t stride = format == AVM_VU_U8 ? 1 : format == AVM_VU_S16LE ? 2 : sizeof(float);
    if (count % (2 * stride)) return -1;
    if (!shift.offset && format == AVM_VU_CF32) {
        avm_rx_push(rx, raw, count);
        return 0;
    }
    float iq[4096];
    while (count) {
        size_t values = std::min(count / stride, sizeof(iq) / sizeof(*iq));
        if (format == AVM_VU_CF32) std::memcpy(iq, raw, values * stride);
        else if (format == AVM_VU_U8) {
            for (size_t i = 0; i < values; ++i) iq[i] = (raw[i] - 127.5f) / 128.f;
        } else {
            for (size_t i = 0; i < values; ++i) {
                int value = raw[2*i] | (raw[2*i+1] << 8);
                iq[i] = (value >= 32768 ? value - 65536 : value) / 32768.f;
            }
        }
        if (shift.offset) iq_shift_process(&shift, iq, values / 2);
        avm_rx_push(rx, iq, values * sizeof(float));
        raw += values * stride;
        count -= values * stride;
    }
    return 0;
}

int main(int argc, char **argv) {
    bool play=argc>4 && std::strcmp(argv[argc-1],"--playback-ts")==0;
    if (play) --argc;
    int offset = 0;
    if (argc == 6 && std::strcmp(argv[4], "--offset-hz") == 0) {
        const char *end = argv[5] + std::strlen(argv[5]);
        auto result = std::from_chars(argv[5], end, offset);
        if (result.ec == std::errc{} && result.ptr == end) argc -= 2;
    }
    unsigned rate = 0, width = 0;
    bool sh = argc == 4 && std::strncmp(argv[3], "SH", 2) == 0;
    std::string occupancy = argc == 4 && std::strlen(argv[3]) >= 2 ? argv[3] + 2 : "";
    const auto suffix = occupancy.find('-');
    const bool eight_psk = sh && suffix != std::string::npos && occupancy.substr(suffix) == "-8PSK";
    if (eight_psk) occupancy.resize(suffix);
    if (argc != 4 || !parse_unsigned(argv[1], rate) || (!sh && std::strncmp(argv[3], "VU", 2) != 0) || !parse_unsigned(occupancy.c_str(), width) ||
        (std::strcmp(argv[2], "u8") && std::strcmp(argv[2], "s16") && std::strcmp(argv[2], "cf32"))) {
        std::fprintf(stderr, "Usage: avm_worker RATE_HZ u8|s16|cf32 VU80|VU160|VU250|SH10|SH20|SH40|SH10-8PSK|SH20-8PSK|SH40-8PSK [--offset-hz HZ] [--playback-ts]\n");
        return 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    IQShift shift{};
    if (offset && (!iq_shift_fits(rate, offset, width * 1000.0) || iq_shift_init(&shift, rate, offset))) {
        std::fprintf(stderr, "AVM channel and offset exceed the usable IQ bandwidth\n");
        return 2;
    }
    AvmPlayback playback;
    Output output;
    if (play) output.playback=&playback;
    unsigned fragment = sh ? AVM_SH_FRAGMENT_BYTES : avm_vu_fragment_bytes(width);
    if (!fragment || (sh && width != 10 && width != 20 && width != 40) || rate < width * 1000)
        return 2;
    const char *port_text = std::getenv("LINRAD_AVM_SPECTRUM_PORT");
    unsigned port;
    if (sh && port_text && parse_unsigned(port_text, port) && port > 0 && port <= 65535) {
        std::string url = "udp://127.0.0.1:" + std::to_string(port) + "?pkt_size=4096";
        if (avio_open(&output.spectrum, url.c_str(), AVIO_FLAG_WRITE) < 0)
            std::fprintf(stderr, "Cannot open AVM spectrum display output\n");
    }
    port_text = std::getenv("LINRAD_DECODER_MONITOR_PORT");
    if (port_text && parse_unsigned(port_text, port) && port > 0 && port <= 65535) {
        std::string url = "udp://127.0.0.1:" + std::to_string(port) +
                          "?pkt_size=" + std::to_string(sizeof(DecoderConstellation));
        if (avio_open(&output.monitor, url.c_str(), AVIO_FLAG_WRITE) < 0)
            std::fprintf(stderr, "Cannot open AVM constellation display output\n");
    }
    output.deframer = df_create(fragment);
    avm_rx_callbacks cb{};
    cb.data = write_fragment;
    cb.log = modem_log;
    cb.done = [](void *user) { static_cast<Output *>(user)->done = true; };
    cb.user = &output;
    std::string size = std::to_string(fragment);
    std::string span_hz = std::to_string(8 * width * 1000);
    const char *args[] = {"--mode", sh ? "SH" : "VU", "--occupancy", occupancy.c_str(),
                          "--modulation", eight_psk ? "8psk" : "qpsk", "--fec", "ldpc", "--fragment-size", size.c_str(),
                          "--sample-rate", argv[1], "--fragment-gap-ms", "0", "--no-output-pacing", "--spectrum",
                          "--spectrum-span-hz", span_hz.c_str()};
    int argc_rx=sizeof(args)/sizeof(*args)-3;
    if (output.spectrum) argc_rx += 3;
    auto *rx = avm_rx_create(argc_rx, args, &cb);
    if (!rx) {
        std::fprintf(stderr, "Cannot open AVM receiver for %s at %u samples/s\n", argv[3], rate);
        avio_closep(&output.monitor);
        avio_closep(&output.spectrum);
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
        if (std::ferror(stdin) || push_iq(rx, shift, format, raw, count)) {
            std::fprintf(stderr, "Unreadable or incomplete IQ sample\n");
            ok = false;
            break;
        }
        if (!count) break;
    }
    if (ok && !output.failed) {
        avm_rx_end_input(rx);
        while (!output.done && !output.failed)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    avm_rx_destroy(rx);
    avio_closep(&output.monitor);
    avio_closep(&output.spectrum);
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
