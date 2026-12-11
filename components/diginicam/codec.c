#include "internal.h"
#include <math.h>
#include <string.h>

static const int sizes[] = {1, 1, 2, 2, 4, 6, 8, 8};
static double matrix[64][32];

void pzn_codec_init(void) {
    for (int n = 0; n < 64; n++)
        for (int k = 0; k < 32; k++)
            matrix[n][k] =
                nearbyint(32768 * sin(PI * (n + .5) / 64) * cos(PI * (n + 16.5) * (k + .5) / 32)) /
                32768;
}

static void allocate(const int exps[16], int remaining, int widths[16]) {
    memset(widths, 0, 16 * sizeof(int));
    while (remaining > 0) {
        int best = -1, score = -1000;
        for (int i = 0; i < 16; i++) {
            int s = 3 * exps[i] - 20 * widths[i];
            if (exps[i] && widths[i] < 15 && s > score) {
                best = i;
                score = s;
            }
        }
        if (best < 0 || sizes[best % 8] > remaining)
            break;
        widths[best]++;
        remaining -= sizes[best % 8];
    }
}
static unsigned read_bits(const uint8_t *p, int *pos, int n) {
    unsigned v = 0;
    while (n--) {
        int b = (*pos)++;
        v = v * 2 + ((p[b / 8] >> (7 - b % 8)) & 1);
    }
    return v;
}
static void write_bits(uint8_t *p, int *pos, int n, unsigned v) {
    while (n--) {
        int b = (*pos)++;
        p[b / 8] |= ((v >> n) & 1) << (7 - b % 8);
    }
}
static uint16_t crc_step(uint16_t crc, unsigned v, int n) {
    while (n--) {
        unsigned feedback = (crc >> 15) ^ ((v >> n) & 1);
        crc = (crc << 1) ^ (feedback ? 0x1021 : 0);
    }
    return crc;
}
// The audio CRC protects the header, exponents and the top two bits of
// each nonempty word in the first four bands of both channels.
static uint16_t audio_words(const PznMode *m, uint8_t *frame, PznCoefficients coeff, bool encode) {
    int exps[16], widths[16], pos = 40;
    for (int i = 0; i < 16; i++) {
        if (encode) {
            double peak = 0;
            int first = 0;
            for (int j = 0; j < i % 8; j++)
                first += sizes[j];
            for (int h = 0; h < 2; h++)
                for (int k = first; k < first + sizes[i % 8]; k++)
                    peak = fmax(peak, fabs(coeff[h][i / 8][k]));
            exps[i] = peak ? fmin(63, fmax(1, ceil(2 * log2(2 * peak)))) : 0;
            write_bits(frame, &pos, 6, exps[i]);
        } else
            exps[i] = read_bits(frame, &pos, 6);
    }
    allocate(exps, (m->bitrate / 2 - 12) * 4, widths);
    uint16_t crc = 0xffff;
    for (int i = 0; i < 17; i++)
        if (i != 3 && i != 4)
            crc = crc_step(crc, frame[i], 8);
    for (int ch = 0; ch < 2; ch++) {
        int first = 0;
        for (int band = 0; band < 8; band++) {
            int i = ch * 8 + band, w = widths[i], steps = 1 << w;
            double scale = exp2(.5 * exps[i]);
            for (int h = 0; w && h < 2; h++)
                for (int k = first; k < first + sizes[band]; k++) {
                    unsigned v;
                    if (encode) {
                        v = fmin(steps - 1, fmax(0, floor((coeff[h][ch][k] / scale + .5) * steps)));
                        write_bits(frame, &pos, w, v);
                    } else {
                        v = read_bits(frame, &pos, w);
                        int half = steps / 2;
                        double adjust = .25 * ((int)v == half - 1) - .25 * ((int)v == half);
                        coeff[h][ch][k] = ((v + .5 + adjust) / steps - .5) * scale;
                    }
                    if (band < 4) {
                        int n = w > 1 ? 2 : 1;
                        crc = crc_step(crc, v >> (w - n), n);
                    }
                }
            first += sizes[band];
        }
    }
    return crc;
}
void pzn_encode_audio(const PznMode *m, double pcm[96][2], unsigned seq, uint8_t *frame) {
    PznCoefficients coeff = {0};
    for (int h = 0; h < 2; h++)
        for (int n = 0; n < 64; n++) {
            double *p = pcm[h * 32 + n];
            double mid = (p[0] + p[1]) * 512, side = (p[0] - p[1]) * 512;
            for (int k = 0; k < 32; k++) {
                coeff[h][0][k] += mid * matrix[n][k];
                coeff[h][1][k] += side * matrix[n][k];
            }
        }
    memset(frame, 0, m->bitrate / 2 + 5);
    frame[0] = (seq % 16) * 16 + m->header;
    uint16_t crc = audio_words(m, frame, coeff, true);
    frame[3] = crc >> 8;
    frame[4] = crc;
}
bool pzn_decode_audio(const PznMode *m, const uint8_t *input, PznCoefficients coeff) {
    uint8_t frame[PZN_MAX_FRAME_BYTES];
    memcpy(frame, input, m->bitrate / 2 + 5);
    memset(coeff, 0, sizeof(PznCoefficients));
    return audio_words(m, frame, coeff, false) == (input[3] * 256 + input[4]);
}
void pzn_synthesize(PznCoefficients coeff, double tail[32][2], uint8_t pcm[256]) {
    double audio[96][2] = {0};
    memcpy(audio, tail, 32 * sizeof(*tail));
    for (int h = 0; h < 2; h++)
        for (int n = 0; n < 64; n++) {
            double mid = 0, side = 0;
            for (int k = 0; k < 32; k++) {
                mid += matrix[n][k] * coeff[h][0][k];
                side += matrix[n][k] * coeff[h][1][k];
            }
            audio[32 * h + n][0] += (mid + side) / 16384;
            audio[32 * h + n][1] += (mid - side) / 16384;
        }
    memcpy(tail, audio + 64, 32 * sizeof(*tail));
    for (int n = 0; n < 64; n++)
        for (int ch = 0; ch < 2; ch++) {
            uint16_t v = (int)fmax(-32768, fmin(32767, nearbyint(audio[n][ch])));
            pcm[n * 4 + ch * 2] = v;
            pcm[n * 4 + ch * 2 + 1] = v >> 8;
        }
}
