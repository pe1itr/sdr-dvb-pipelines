#ifndef LINRAD_FMATV_H
#define LINRAD_FMATV_H
#define FMATV_NAME "FM-ATV"
#define FMATV_MIN_BANDWIDTH_HZ 250000
#define FMATV_WIDTH 640
#define FMATV_HEIGHT 288
#define FMATV_STACK_DEFAULT 6
#define FMATV_STACK_MAX 30
/* The worker and display in the same executable exchange one native header
 * followed by WIDTH x HEIGHT RGB32 pixels per analog television field. */
#include <stdint.h>
enum {
    FMATV_SYNC=1, FMATV_BURST=2, FMATV_MONO=4, FMATV_NICAM=8,
    FMATV_AUDIO_702=16, FMATV_AUDIO_722=32, FMATV_AUDIO_738=64, FMATV_AUDIO_756=128,
    FMATV_STACK=256, AMATV_CARRIER=512, AMATV_HYBRID=1024
};
/* Mode selector order and internal worker argument. */
enum {
    FM_SOUND_6, FM_SOUND_NICAM, FM_SOUND_PAIR1, FM_SOUND_PAIR2, FM_SOUND_OFF
};
typedef struct {
    uint16_t enabled;
    union {
        uint16_t fm_mode;
        uint16_t format_id; /* Changes reset the shared display stack. */
        struct { uint8_t sound_100khz, secam; } am;
    };
    uint32_t detected;
    double snr_db, line_hz, raster_hz;
    double rf_snr_db, nicam_valid_percent;
    double lf_deviation_hz; /* Estimated PAL sync-to-white swing, peak-to-peak */
} FmatvFieldInfo;
unsigned fmatv_detectors(double rate, double bandwidth);
int fmatv_worker(int argc, char **argv);
#endif
