#ifndef DECODER_VIEW_H
#define DECODER_VIEW_H
#include <gtk/gtk.h>
#include "decoder_monitor.h"
#define DECODER_HISTORY_FRAMES 12
#define DECODER_HISTORY_AGE (G_USEC_PER_SEC / 2)
typedef struct {
    GtkWidget *area, *service_frame, *state, *lamps[4], *service, *provider;
    GtkWidget *snr, *pilot, *cfo, *rms, *peak, *buffer, *margin;
    GtkWidget *modulation, *fec, *guard, *packets, *written, *rs_ok, *rs_errors, *cc_errors;
    GtkWidget *video_codec, *audio_codec, *country;
    int fd, port;
    gint64 status_time, points_time, buffer_time;
    gboolean active, hardware_ts, rtl_dvbt, avm_8psk;
    guint64 rtl_ts_bps;
    GtkWidget *wbfm_signal,*wbfm_snr,*wbfm_peak,*wbfm_power,*stereo_lamp,*rds_lamp,*rds_fields[3];
    GtkWidget *audio_meter;
    float audio_peak[2];
    gint64 audio_time;
    uint32_t wbfm_generation;
    DecoderWbfm wbfm_report;
    gint64 wbfm_report_time,wbfm_pi_unix;
    gint64 wbfm_stereo_time;
    DecoderStatus status;
    gboolean mt_valid;
    int mt_bch_flag;
    float mt_lna_gain_db,mt_rf_input_dbm;
    unsigned mt_expected_khz;
    unsigned mt_agc1,mt_agc2;
    char selected_service[128], selected_provider[128];
    char selected_video_codec[32], selected_audio_codec[32];
    gboolean service_valid;
    guint16 selected_service_id;
    gint64 dvbt_lamp_last_seen[4];
    struct {
        gint64 time;
        float value;
    } last_rf[3]; /* CFO, RMS, peak in decoder status frames */
    DecoderConstellation points;
    DecoderConstellation history[DECODER_HISTORY_FRAMES];
    gint64 history_time[DECODER_HISTORY_FRAMES];
    unsigned history_next;
    DecoderBuffer queue;
    DecoderDvbtHealth health;
    gint64 health_time, health_received_us, points_received_us;
} DecoderView;
GtkWidget *decoder_audio_meter_create(DecoderView *v);
GtkWidget *decoder_view_create(DecoderView *v);
gboolean decoder_view_start(DecoderView *v);
void decoder_view_stop(DecoderView *v);
void decoder_view_tick(DecoderView *v, gboolean active, const char *mode);
#endif
