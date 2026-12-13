#include "../components/diginicam/internal.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void check_vectors(void) {
    PznMer mer = {.db = NAN};
    for (int gain = 1; gain <= 8; gain *= 2) {
        for (int k = 0; k < PZN_MER_SYMBOLS; k++) {
            /* Ideal axes ±1, independent balanced errors of 1/8 and 1/4. */
            float i = (k & 1 ? 1 : -1) + (k & 4 ? .125f : -.125f);
            float q = (k & 2 ? 1 : -1) + (k & 8 ? .25f : -.25f);
            pzn_mer_qpsk(&mer, gain * (i + I*q));
            if (gain == 1 && k < PZN_MER_SYMBOLS-1) assert(isnan(mer.db));
        }
        assert(fabs(mer.db - 10*log10(2/(.125*.125 + .25*.25))) < 1e-10);
    }
    for (int k = 0; k < PZN_MER_SYMBOLS; k++) pzn_mer_qpsk(&mer, 1 + I);
    assert(mer.db == INFINITY);
    for (int k = 0; k < PZN_MER_SYMBOLS; k++) pzn_mer_qpsk(&mer, 0);
    assert(isnan(mer.db));
    for (int k = 0; k < PZN_MER_SYMBOLS; k++) {
        int symbol = k % 4;
        pzn_mer_dx(&mer, 2*symbol - 3 + .125, symbol);
    }
    assert(fabs(mer.db - 10*log10(5/(.125*.125))) < 1e-10);
}

static void check_receiver(const PznMode *mode) {
    enum { frames = 32, rate = 1500000, period = rate/500 };
    uint8_t symbols[frames*PZN_MAX_SYMBOLS+20] = {0}, pcm[frames*256];
    int16_t *raw = calloc(frames*period*2, sizeof(*raw));
    assert(raw);
    PznShaper shaper = {.rate = rate, .amplitude = 4000};
    pzn_shaper_init(&shaper, mode);
    double audio[96][2] = {{0}};
    for (int k = 0; k < frames; k++) {
        uint8_t frame[PZN_MAX_FRAME_BYTES];
        pzn_encode_audio(mode, audio, k % 16, frame);
        pzn_channel_encode(mode, frame, symbols + 10 + k*mode->symbols);
    }
    for (int k = 0; k < frames; k++) {
        float complex iq[period];
        pzn_modulate(&shaper, mode, symbols + 10 + k*mode->symbols, iq);
        for (int j = 0; j < period; j++) {
            raw[2*(k*period+j)] = lrintf(crealf(iq[j]));
            raw[2*(k*period+j)+1] = lrintf(cimagf(iq[j]));
        }
    }
    PznReceiver rx = {0};
    PznWindowInfo info;
    for (int k = 0; k <= 8; k += 8) {
        assert(pzn_receive_s16_window(&rx, mode, raw+2*k*period, 24*period, rate,
                                      k ? 16 : 0, false, pcm, &info, NULL) > 0);
        assert(info.sync == mode && info.good && isfinite(info.mer_db));
        assert(rx.mer.count == (unsigned)((24+k)*mode->symbols % PZN_MER_SYMBOLS));
    }
    memset(raw, 0, 2*frames*period*sizeof(*raw));
    assert(pzn_receive_s16_window(&rx, mode, raw, frames*period, rate, 0, true,
                                  pcm, &info, NULL) == 0);
    assert(!info.sync && isnan(info.mer_db) && !rx.mer.count);
    free(raw);
}

int main(void) {
    check_vectors();
    pzn_codec_init();
    for (int k = 0; k < 7; k++) check_receiver(&pzn_modes[k]);
    return 0;
}
