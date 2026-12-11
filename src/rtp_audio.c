#include "rtp_audio.h"
#include <gio/gio.h>
#include <opus/opus.h>
#include <samplerate.h>
#include <stdio.h>
#include <string.h>

enum { RATE = 48000, FRAMES = 960 };
struct RtpAudio {
    GSocket *socket;
    OpusEncoder *encoder;
    SRC_STATE *converter;
    guint32 timestamp, ssrc;
    guint16 sequence;
    unsigned rate, channels;
    size_t used;
    gboolean marker, warned;
    float pcm[2 * FRAMES];
};

void rtp_audio_close(RtpAudio *s) {
    if (!s) return;
    g_clear_object(&s->socket);
    if (s->encoder) opus_encoder_destroy(s->encoder);
    if (s->converter) src_delete(s->converter);
    g_free(s);
}

RtpAudio *rtp_audio_open(void) {
    const char *endpoint = g_getenv("LINRAD_RTP_OUT");
    if (!endpoint) return NULL;
    char **parts = g_strsplit(endpoint, ":", 2);
    GInetAddress *ip = g_inet_address_new_from_string(parts[0]);
    guint64 port = 0;
    GSocketAddress *address = NULL;
    if (ip && g_inet_address_get_family(ip) == G_SOCKET_FAMILY_IPV4 && parts[1] &&
        g_ascii_string_to_unsigned(parts[1], 10, 1, 65535, &port, NULL))
        address = g_inet_socket_address_new(ip, port);
    g_clear_object(&ip);
    g_strfreev(parts);
    if (!address) {
        fprintf(stderr, "Invalid RTP destination %s\n", endpoint);
        return NULL;
    }
    RtpAudio *s = g_new0(RtpAudio, 1);
    GError *error = NULL;
    s->socket = g_socket_new(G_SOCKET_FAMILY_IPV4, G_SOCKET_TYPE_DATAGRAM, G_SOCKET_PROTOCOL_UDP, &error);
    gboolean connected = s->socket && g_socket_connect(s->socket, address, NULL, &error);
    g_object_unref(address);
    int status = OPUS_OK;
    if (connected) s->encoder = opus_encoder_create(RATE, 2, OPUS_APPLICATION_AUDIO, &status);
    if (!s->encoder) {
        fprintf(stderr, "RTP output: %s\n", error ? error->message : opus_strerror(status));
        g_clear_error(&error);
        rtp_audio_close(s);
        return NULL;
    }
    opus_encoder_ctl(s->encoder, OPUS_SET_BITRATE(192000));
    g_socket_set_blocking(s->socket, FALSE);
    s->sequence = g_random_int();
    s->timestamp = g_random_int();
    s->ssrc = g_random_int();
    s->marker = TRUE;
    fprintf(stderr, "RTP/Opus stereo output to %s (PT 96)\n", endpoint);
    return s;
}

void rtp_audio_reset(RtpAudio *s) {
    if (!s) return;
    s->timestamp += s->used;
    s->used = 0;
    s->marker = TRUE;
    if (s->converter) src_reset(s->converter);
    opus_encoder_ctl(s->encoder, OPUS_RESET_STATE);
}

void rtp_audio_float(RtpAudio *s, const float *stereo, size_t frames) {
    if (!s) return;
    while (frames) {
        size_t count = MIN(frames, FRAMES - s->used);
        memcpy(s->pcm + 2*s->used, stereo, 2*count*sizeof(float));
        stereo += 2*count;
        frames -= count;
        s->used += count;
        if (s->used < FRAMES) continue;
        guint8 packet[12 + 1275] = {0x80, (guint8)(96 | (s->marker ? 0x80 : 0))};
        guint16 sequence = g_htons(s->sequence);
        ++s->sequence;
        guint32 timestamp = g_htonl(s->timestamp), ssrc = g_htonl(s->ssrc);
        memcpy(packet+2, &sequence, 2);
        memcpy(packet+4, &timestamp, 4);
        memcpy(packet+8, &ssrc, 4);
        int n = opus_encode_float(s->encoder, s->pcm, FRAMES, packet+12, sizeof(packet)-12);
        gboolean ok = n > 0 && g_socket_send(s->socket, (char *)packet, 12+n, NULL, NULL) == 12+n;
        if (!ok && !s->warned) fprintf(stderr, "RTP audio packet lost during encoding or UDP send\n");
        s->warned = !ok;
        s->marker = !ok;
        s->timestamp += FRAMES;
        s->used = 0;
    }
}

void rtp_audio_s16(RtpAudio *s, const int16_t *pcm, size_t frames, unsigned rate, unsigned channels) {
    if (!s || !rate || (channels != 1 && channels != 2)) return;
    if (rate != s->rate || channels != s->channels) {
        rtp_audio_reset(s);
        s->rate = rate;
        s->channels = channels;
    }
    if (rate != RATE && !s->converter) {
        int error;
        s->converter = src_new(SRC_SINC_FASTEST, 2, &error);
        if (!s->converter) {
            if (!s->warned) fprintf(stderr, "RTP resampler: %s\n", src_strerror(error));
            s->warned = TRUE;
            return;
        }
    }
    while (frames) {
        float stereo[2*480];
        size_t count = MIN(frames, 480);
        for (size_t i = 0; i < count; ++i) {
            stereo[2*i] = pcm[i*channels] / 32768.f;
            stereo[2*i+1] = pcm[i*channels+channels-1] / 32768.f;
        }
        if (rate == RATE) rtp_audio_float(s, stereo, count);
        else {
            float converted[2*FRAMES];
            SRC_DATA block = {.data_in=stereo, .input_frames=(long)count,
                .data_out=converted, .output_frames=FRAMES, .src_ratio=(double)RATE/rate};
            while (block.input_frames) {
                int error = src_process(s->converter, &block);
                if (error || (!block.input_frames_used && !block.output_frames_gen)) {
                    if (!s->warned) fprintf(stderr, "RTP sample conversion stalled: %s\n", src_strerror(error));
                    s->warned = TRUE;
                    return;
                }
                rtp_audio_float(s, converted, block.output_frames_gen);
                block.data_in += 2*block.input_frames_used;
                block.input_frames -= block.input_frames_used;
            }
        }
        frames -= count;
        pcm += count*channels;
    }
}
