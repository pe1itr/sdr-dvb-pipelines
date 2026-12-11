#ifndef LINRAD_RTP_AUDIO_H
#define LINRAD_RTP_AUDIO_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct RtpAudio RtpAudio;
RtpAudio *rtp_audio_open(void);
void rtp_audio_float(RtpAudio *stream, const float *stereo, size_t frames);
void rtp_audio_s16(RtpAudio *stream, const int16_t *pcm, size_t frames, unsigned rate, unsigned channels);
void rtp_audio_reset(RtpAudio *stream);
void rtp_audio_close(RtpAudio *stream);
#ifdef __cplusplus
}
#endif
#endif
