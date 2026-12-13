#ifndef PZN_H
#define PZN_H
#include <complex.h>
#include <stdbool.h>
#include <stdint.h>

#define PZN_MAX_FRAME_BYTES 133
#define PZN_MAX_SYMBOLS 819
typedef struct {
    const char *name;
    int bitrate, stride, header, symbols;
    bool dx;
} PznMode;
// Pass one of these seven mode descriptors to every operation.
extern const PznMode pzn_modes[7];
// Initialize once before starting workers. All stream state is caller-owned.
void pzn_codec_init(void);
// Input: 32 previous and 64 new stereo sample pairs in signed 16-bit units.
// Packed frames use bitrate/2+5 bytes. The counter wraps modulo 16.
void pzn_encode_audio(const PznMode *mode, double pcm[96][2], unsigned seq, uint8_t *frame);
typedef double PznCoefficients[2][2][32];
bool pzn_decode_audio(const PznMode *mode, const uint8_t *frame, PznCoefficients coeff);
// Zero tail at acquisition, then retain it between 64-sample stereo s16le blocks.
void pzn_synthesize(PznCoefficients coeff, double tail[32][2], uint8_t pcm[256]);
// Symbol buffers contain mode->symbols unpacked dibits (values 0..3).
void pzn_channel_encode(const PznMode *mode, const uint8_t *frame, uint8_t *symbols);
void pzn_channel_decode(const PznMode *mode, const uint8_t *symbols, uint8_t *frame);
typedef struct {
    int rate;
    double amplitude, phase;
    double taps[256][21];
} PznShaper;
// Set rate (Hz, multiple of 500), amplitude and initial phase before init.
void pzn_shaper_init(PznShaper *s, const PznMode *m);
// center points to one frame with at least 10 guard symbols on each side.
// Writes rate/500 complex samples. Retain the shaper across frames.
void pzn_modulate(PznShaper *s, const PznMode *m, const uint8_t *center, float complex *out);
enum { PZN_MER_SYMBOLS = 4096 };
typedef struct {
    unsigned count;
    double amplitude, dx_power_sum, error_sum, db;
} PznMer;
typedef struct {
    const PznMode *mer_mode;
    PznMer mer;
    /* Validated InfoData types 1..4, assembled PS (5), or station reset (0). */
    void (*metadata)(void *, unsigned, const uint8_t *, unsigned);
    void *metadata_context;
    uint8_t packet[259];
    unsigned packet_bits;
    bool assembling;
    const PznMode *lock;
    int previous;
    char station_id[9];
    unsigned id_positions;
    PznCoefficients last;
    double tail[32][2];
} PznReceiver;
// Zero-initialize rx. NULL selection enables auto-detection. Supply 6..72
// frame periods of interleaved signed 16-bit IQ, retaining 8 periods between successive windows.
// overlap is measured in frame periods. pcm needs floor(samples/(rate/500))
// * 256 bytes. Returns bytes written (0 without lock), or -1 on error.
typedef struct {
    const PznMode *sync;
    double mer_db; /* Latest complete block. NAN if unavailable, +INFINITY for zero error. */
    unsigned good, bad, sequence, header_data;
} PznWindowInfo;
/* Signed max-log trellis cost differences; positive favors 1. */
typedef struct {
    float msb, lsb;
} PznSoftSymbol;
enum { PZN_PLOT_POINTS = 256 };
typedef struct {
    unsigned count;
    float iq[2 * PZN_PLOT_POINTS];
} PznConstellation;
int pzn_receive_s16_window(PznReceiver *rx, const PznMode *selection, const int16_t *iq, int samples,
                       int rate, int overlap, bool final, uint8_t *pcm, PznWindowInfo *info, PznConstellation *plot);
#endif
