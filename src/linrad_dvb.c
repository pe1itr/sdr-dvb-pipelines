#define _POSIX_C_SOURCE 200809L
#include "../components/moon/moon.h"
#include <gtk/gtk.h>
#include "linrad_build_info.h"
#define LINRAD_BUILD_DATE __DATE__ " " __TIME__
#define LINRAD_BUILD_SUMMARY "Linrad DVB " LINRAD_APP_VERSION "\nBuild ID: " LINRAD_BUILD_ID
#define LINRAD_COMPILED_TEXT "\nCompiled: " LINRAD_BUILD_DATE " (compiler local time)\n"
#define LINRAD_VERSION_TEXT LINRAD_BUILD_SUMMARY \
    "\nGit commit: " LINRAD_GIT_COMMIT "\nSource state: " LINRAD_SOURCE_STATE \
    LINRAD_COMPILED_TEXT
#include "gui_theme.h"
#include "sdriq.h"
#include "funcube.h"
#include "rtlsdr.h"
#include "lime_rx.h"
#include "iq_file.h"
#include "iq_shift.h"
#include "rx_limits.h"
#include <glib-unix.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include "process_control.h"
#include <unistd.h>

#include "iq_view.h"
#include "decoder_view.h"
#include "decoder_margin.h"
#include "video_view.h"
#include "dvbt_backend.h"
#include "dvbt_bonding.h"
#include <glib/gstdio.h>
#include "dvbt2_backend.h"
#include "leansdr_backend.h"
#include "scatter_view.h"
#include "ts_info_view.h"
#include "program_view.h"
#include "usb_receiver.h"
#include "wbfm.h"
#include "../components/nicam/worker.h"
#include "pzn_service.h"
#include "wbfm_splatter.h"
#include "srt_output.h"
#include "reception_log.h"
#include "dab_view.h"
#include "fmatv_view.h"
#include "../components/avm/service.h"
#include "../components/amatv/amatv.h"
#include "status_http.h"
#include "sdr_rx_status.h"
#if defined(__linux__) && (defined(__arm__) || defined(__aarch64__) || defined(HAVE_LOCAL_KNUCKER))
#define HAVE_KNUCKER
#endif
#ifdef HAVE_KNUCKER
#include <pty.h>
#include "../components/knucker/status.h"
#endif
#include "hackrf_gain.h"
#include "../components/dab/channels.h"

#include "../components/rtl_dvbt/options.h"
#ifdef HAVE_RTL_DVBT
#include "../components/rtl_dvbt/frontend.h"
#endif

#define PRESET_COUNT 10

enum { SOURCE_AFEDRI = 4, SOURCE_RTLSDR = 5, SOURCE_FCDPP = 6, SOURCE_LIME = 7,
       SOURCE_RSP1A = 8, SOURCE_RSP1B = 9, SOURCE_RSP2 = 10, SOURCE_AIRSPYHF = 11, SOURCE_AIRSPYR2 = 12, SOURCE_PLUTO = 13, SOURCE_FILE,
#ifdef HAVE_KNUCKER
       SOURCE_KNUCKER,
#endif
#ifdef HAVE_MT_EXPRESS
       SOURCE_MT_EXPRESS,
#endif
       SOURCE_RTL_DVBT,
#ifndef HAVE_KNUCKER
       SOURCE_KNUCKER = -2,
#endif
#ifndef HAVE_MT_EXPRESS
       SOURCE_MT_EXPRESS = -3,
#endif
};

typedef struct { GtkWidget *locator, *azimuth, *elevation, *distance, *doppler; } MoonStationRow;
typedef struct { GPtrArray *args; GPid pid, group; } Stage;
typedef struct {
    GKeyFile *config;
    GKeyFile *presets;
    GtkWidget *preset_buttons[PRESET_COUNT], *preset_labels[PRESET_COUNT], *presets_dialog, *preset_message;
    int active_preset, pending_preset; /* One-based slot, zero means none */
    char *preset_signature;
    StatusHttp *status_http;
    DsmccMessages messages;
    GtkWidget *network_dialog, *network_label, *network_overlay;
    guint network_refresh_timer;
    GString *status_log;
    guint64 knucker_sync_bytes;
    gboolean batc_receiver;
    char knucker_fft[12], knucker_constellation[12];
    GtkWidget *knucker_program;
    GtkWidget *rtl_device, *rtl_options[G_N_ELEMENTS(rtl_dvbt_options)];
    guint64 rtl_dvr_overflows;
    GtkWidget *mt_mode, *mt_rate, *mt_code, *mt_input, *mt_search, *mt_dx, *mt_scan, *mt_detector[2], *mt_loop[4];
    gboolean mt_loading;
    SdrRxStatus sdr_status;
    gint64 sdr_status_time;
    double rtlsdr_readback_hz;
    char *status_message;
    char *config_path, *directory;
    int standard, sr, fec, gi, exit_code, source, constellation;
    GtkWidget *source_box, *rate_box, *sdriq_rate_box, *frequency_box, *format_box;
    GtkWidget *converter_ranges_button, *frequency_button, *frequency_display, *frequency_calculation, *gain_display, *offset_box, *shift_label, *shift_warning, *receiver_offset_box, *step_box;
    GtkWidget *filter_box;
    GtkWidget *config_dialog, *hardware, *hardware_stack, *renderer_panel, *renderer_box;
    GtkWidget *b210_input_box;
    GtkWidget *hardware_entries[SOURCE_FILE][3], *ip_box, *port_box, *header_box, *center_box;
    GtkWidget *hackrf_amp_box;
    struct { int standard, sr, fec, gi, constellation; gboolean valid; } before_hardware_ts;
    GtkWidget *knucker_bw, *knucker_band, *knucker_bw_row, *sr_label, *dashboard, *lower;
    GtkWidget *mode_dialog, *renderer_dialog, *diagnostics_dialog, *mode_summary;
    GtkWidget *t2_controls, *t2_plp_box, *t2_gpu_box;
    GtkWidget *bonding_box, *bonding_button, *local_pilot_box;
    char *bond_control, *bond_json, *fmatv_control;
    GtkWidget *amatv_controls, *amatv_detector_box, *amatv_norm_box, *amatv_sound_box, *fmatv_controls, *fmatv_detector_box;
    GtkWidget *fmatv_audio_box;
    int fmatv_detector, fmatv_audio;
    GtkWidget *pzn_controls, *pzn_service, *pzn_lamps[2], *pzn_values[8];
    int pzn_selection, pzn_detected, pzn_sync;
    unsigned pzn_good, pzn_bad, pzn_sequence, pzn_aux;
    double pzn_mer_db;
    gint64 pzn_time;
    char pzn_id[9];
    PznService pzn_info;
    GtkWidget *pzn_description, *pzn_logo;
    GtkWidget *wbfm_controls, *wbfm_detector_box;
    GtkWidget *wbfm_mpx_captions[2];
    char *wbfm_mute, *wbfm_splatter_control, *wbfm_detector_control;
    GtkWidget *wbfm_splatter_button;
    gboolean bond_detected, bond_active, bond_pair;
    double bond_peer_offset;
    DabView dab;
    GtkWidget *dab_channel_box, *dab_profile_box, *dab_filter_box, *dab_mixer_box, *dab_lo_box, *dab_if_box, *dab_input_box, *dab_lo_port_box;
    GtkWidget *video_frame, *dab_previous, *dab_next;
    GtkSizeGroup *wbfm_meter_height;
    GtkWidget *dab_controls, *dab_free_box, *dab_frequency_box;
    GtkWidget *dvbs_controls;
    GtkWidget *s2_controls, *ldpc_mode_box, *ldpc_workers_box, *ldpc_latency_box, *s2_acquisition_box, *s2_gpu_box;
    GtkWidget *renderer_program, *renderer_args, *output_file, *renderer_error;
    GtkWidget *udp_enabled, *udp_host, *udp_port;
    GtkWidget *dsmcc_enabled, *dsmcc_host, *dsmcc_port;
    GtkWidget *file_path, *file_format, *file_header, *file_center, *file_minute, *file_details;
    int renderer;
    int tune_fd;
    char *rtlsdr_fallback;
    gboolean scatter, running, stopping, closing, headless, afedri_receiving;
    guint kill_timer, drain_timer;
    gboolean replay_eof;
    gint64 replay_wait_until;
    Stage stages[4];
    int stage_count;
    GtkWidget *window, *controls, *standard_box, *sr_box, *fec_box, *gi_box, *gi_label, *constellation_box;
    GtkWidget *scatter_box, *framestack_box, *framestack_depth, *power_button, *power_label, *status, *preview, *log;
    GtkWidget *record_button, *reception_button, *reception_dialog;
    GtkWidget *moon_item, *moon_dialog, *moon_dx, *moon_enable, *moon_shift, *moon_time, *moon_echo, *moon_mixer, *moon_cfo, *moon_hint;
    MoonStationRow moon_rows[2];
    double moon_sample_utc, moon_applied_offset;
    gint64 moon_report_time, moon_view_tick;
    char moon_rx[9];
    GtkWidget *log_menu, *log_popover, *application_log_item;
    GtkWidget *status_endpoint_item, *status_endpoint_dialog, *status_endpoint_enabled;
    GtkWidget *status_endpoint_bind, *status_endpoint_port, *status_endpoint_message;
    GtkWidget *logbook_item, *logbook_dialog, *logbook_view, *logbook_message;
    GtkListStore *logbook_store;
    GtkWidget *my_station_item, *my_station_dialog, *my_callsign, *my_locator, *my_email, *my_station_error;
    GtkWidget *bearing_item, *bearing_dialog, *bearing_from, *bearing_target;
    GtkWidget *bearing_distance, *bearing_direction, *bearing_message;
    gboolean recording, record_pending;
    char record_log_line[1024];
    char receiver_offset_error[512];
    size_t record_log_used;
    GMainLoop *loop;
    IQView iq_view;
    DecoderView decoder_view;
    VideoView video_view;
    FmatvService analog_service;
    AvmService avm_service;
    GtkWidget *avm_submode_box, *avm_submode_label;
    int avm_profile;
    GtkWidget *hdmi_menu, *hdmi_menu_label, *hdmi_power, *hdmi_programs, *hdmi_preset_rows[PRESET_COUNT];
    gint64 hdmi_menu_refresh;
    ScatterView scatter_view;
    TsInfoView information;
    ProgramView programs;
    ScatterBackend *scatter_backend;
    UsbReceiver *usb_receiver;
    GtkWidget *usb_toggle, *fm_toggle, *fm_data_toggle, *usb_port, *usb_status, *tci_dialog;
    GtkWidget *pcm_udp_enabled, *pcm_udp_host, *pcm_udp_port;
} App;

enum { STANDARD_FMATV = 5, STANDARD_WBFM, STANDARD_AMATV, STANDARD_WBFM_OIRT, STANDARD_NICAM, STANDARD_DIGINICAM, STANDARD_AVM };
/* Lowest tested SNR with >=90% valid frames in AVM mer_thresholds.json.
 * Profiles tied at the measured SNR are ordered by bandwidth. */
static const char *avm_profiles[]={"SH10","SH20","SH40","VU80","VU160","VU250","SH10-8PSK","SH20-8PSK","SH40-8PSK"};
static const int avm_bandwidth[]={10000,20000,40000,80000,160000,250000,10000,20000,40000};
static gboolean broadcast_radio(const App *a) { return a->standard==STANDARD_WBFM || a->standard==STANDARD_WBFM_OIRT; }
static gboolean direct_audio(const App *a) { return broadcast_radio(a) || a->standard==STANDARD_NICAM || a->standard==STANDARD_DIGINICAM; }
static gboolean analog_tv(const App *a) { return a->standard==STANDARD_FMATV || a->standard==STANDARD_AMATV; }
static const char *fmatv_audio_names[]={
    "6.00 MHz mono","NICAM 6.552 MHz",
    "Stereo 1 · 7.02 L / 7.22 R MHz","Stereo 2 · 7.38 L / 7.56 R MHz","Off"
};
static const char *fmatv_detector_names[]={"FM0","FM1","FM2"};
static const char *standards[] = {"DVB-S", "DVB-S2", "DVB-T", "DVB-T2", "DAB", [STANDARD_FMATV] = FMATV_NAME, [STANDARD_WBFM] = "WBFM-CCIR", [STANDARD_WBFM_OIRT] = "WBFM-OIRT", [STANDARD_AMATV] = "AM-ATV", [STANDARD_NICAM] = "NICAM-728", [STANDARD_DIGINICAM] = "digiNICAM", [STANDARD_AVM] = "AVM"};
static const int deemphasis_values[]={0,50,75};

static void select_standard(GtkWidget *box,int standard) {
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(box),standards[standard]);
}
static const char *teletext_colors[] = {"red", "green", "yellow", "blue"};
static const char *constellations[] = {"QPSK", "8PSK"};
static const char *s2_latency_modes[] = {"auto", "low", "throughput"};
static const char *dvbs_acquisition_modes[] = {"configured", "normal", "fast"};
static const char *s2_acquisition_modes[] = {"auto", "fast", "normal"};
static const char *fecs[] = {"1/2", "2/3", "3/4", "1/4", "1/3", "2/5", "3/5", "4/5", "5/6", "8/9", "9/10", "7/8"};
/* DVB-S2 MODCOD numbers, indexed by constellation and the FEC list above.
 * Zero denotes an unsupported combination. */
static const unsigned modcods[2][G_N_ELEMENTS(fecs)] = {
    {4, 6, 7, 1, 2, 3, 5, 8, 9, 10, 11},
    {0, 13, 14, 0, 0, 0, 12, 0, 15, 16, 17}
};
static gboolean knucker_source(const App *a) {
#ifdef HAVE_KNUCKER
    return a->source == SOURCE_KNUCKER;
#else
    (void)a;
    return FALSE;
#endif
}
static gboolean terrestrial_ts_source(const App *a) {
    return knucker_source(a) || a->source == SOURCE_RTL_DVBT;
}
static gboolean rtl_dvbt_bandwidth(int hz) {
    return hz == 6000000 || hz == 7000000 || hz == 8000000;
}
static gboolean hardware_ts_source(const App *a) {
    return terrestrial_ts_source(a) || a->source == SOURCE_MT_EXPRESS;
}
static const char *mt_s1_codes[]={"Auto","QPSK 1/2","QPSK 2/3","QPSK 3/4","QPSK 5/6","QPSK 6/7","QPSK 7/8"};
static const char *mt_s2_codes[]={"Auto","QPSK 1/4","QPSK 1/3","QPSK 2/5","QPSK 1/2","QPSK 3/5","QPSK 2/3",
    "QPSK 3/4","QPSK 4/5","QPSK 5/6","QPSK 8/9","QPSK 9/10","8PSK 3/5","8PSK 2/3","8PSK 3/4","8PSK 5/6",
    "8PSK 8/9","8PSK 9/10","16APSK 2/3","16APSK 3/4","16APSK 4/5","16APSK 5/6","16APSK 8/9","16APSK 9/10",
    "32APSK 3/4","32APSK 4/5","32APSK 5/6","32APSK 8/9","32APSK 9/10"};
static int mt_setting(App *a,const char *key) {
    return g_key_file_get_integer(a->config,"mt_express",key,NULL);
}
static const char *mt_loop_keys[]={"carrier_alpha","carrier_beta","lock_acquire","lock_release"};
static int mt_code_index(App *a) {
    int n=mt_setting(a,a->standard ? "s2_modcod" : "s1_rate");
    return n>=0 && n<(a->standard ? (int)G_N_ELEMENTS(mt_s2_codes) : (int)G_N_ELEMENTS(mt_s1_codes)) ? n : 0;
}
static void mt_load_mode(App *a) {
    a->standard=mt_setting(a,"standard")==1 ? 0 : 1;
    a->sr=mt_setting(a,"symbol_rate");
    a->fec=a->constellation=0;
    a->gi=3;
}
static gboolean valid_fec(App *a, int fec) {
    if (fec < 0 || fec >= (int)G_N_ELEMENTS(fecs)) return FALSE;
    if (a->standard >= 3 || hardware_ts_source(a)) return fec == 0; /* automatic L1 signalling */
    if (a->standard == 1) return modcods[a->constellation][fec] != 0;
    /* DVB-S QPSK and DVB-T use the same five convolutional code rates. */
    return fec < 3 || !strcmp(fecs[fec], "5/6") || !strcmp(fecs[fec], "7/8");
}
static const char *guards[] = {"1/32", "1/16", "1/8", "auto"};
static const char *sources[] = {"linrad", "hackrf", "b210", "sdriq", "afedri", "rtlsdr", "fcdpp", "lime", "rsp1a", "rsp1b", "rsp2", "airspyhf", "airspyr2", "pluto", "file"
#ifdef HAVE_KNUCKER
    , "knucker"
#endif
#ifdef HAVE_MT_EXPRESS
    , "mt_express"
#endif
#ifdef HAVE_RTL_DVBT
    , "rtl_dvbt"
#endif
};
static const char *source_labels[] = {"Linrad (NET input)", "Hackrf One", "B210 (Kintex-7)", "SDR-IQ (RFspace)", "Afedri Net", "RTL-SDR", "FUNcube Pro+", "LimeSDR Mini (v1/v2)", "SDRplay RSP1A", "SDRplay RSP1B", "SDRplay RSP2 / RSP2pro", "Airspy HF+ Dual Port (VHF)", "Airspy R2", "Pluto / PlutoSky (RX1)", "File (IQ)"
#ifdef HAVE_KNUCKER
    , "BATC Knucker"
#endif
#ifdef HAVE_MT_EXPRESS
    , "MT Express (Serit FTS-4334)"
#endif
#ifdef HAVE_RTL_DVBT
    , "RTL-SDR (DVB-T hardware)"
#endif
};
static const char *b210_ports[]={"TRX1","RX1","RX2","TRX2"};
static const char *file_formats[] = {"s16", "u8", "cf32"};
static gboolean hardware_source(App *a) { return a->source>0 && a->source<SOURCE_FILE; }
enum { RENDER_CVLC, RENDER_VLC, RENDER_FFPLAY, RENDER_CUSTOM, RENDER_FILE, RENDER_EMBEDDED, RENDER_UDP, RENDER_SRT };
static const char *renderers[] = {"cvlc", "vlc", "ffplay", "custom", "mpegts", "embedded", "udp", "srt"};
/* AVM's playback worker supplies a local transport stream. Keep a headless
 * embedded session available for service monitoring without a display. */
static gboolean avm_monitor_only(const App *a) {
    return a->standard==STANDARD_AVM && a->headless && a->renderer==RENDER_EMBEDDED;
}
static gboolean ts_playback(const App *a) {
    return a->standard<4 || (a->standard==STANDARD_AVM && !avm_monitor_only(a));
}
static gboolean internal_player(App *a) { return ts_playback(a) && (a->renderer == RENDER_EMBEDDED || a->renderer == RENDER_UDP); }
static gboolean udp_output(App *a) {
    return ts_playback(a) && (a->renderer == RENDER_UDP || (a->renderer == RENDER_EMBEDDED &&
        g_key_file_get_boolean(a->config, "renderer", "udp_enabled", NULL)));
}
static const char *ffplay_args = "-hide_banner -loglevel warning -autoexit -f mpegts";
static gboolean use_scatter(App *a) { return a->standard < 4 && a->scatter; }
static const int airspyr2_rates[] = {2500000, 10000000};
static const int sat_rates[] = {25000, 30000, 33000, 35000, 66000, 125000, 250000, 333000, 500000, 1000000, 1500000, 2000000, 4000000, 5000000};
static const int dab_rates[] = {1536000};
static const char *dab_profiles[] = {"normal", "weak", "aircraft"};
static int dab_channel(App *a) {
    char *name=g_key_file_get_string(a->config,"dab","channel",NULL);
    int index=dab_channel_index(name);g_free(name);return index<0 ? 30 : index;
}
static gboolean dab_free_tuning(App *a) {
    return g_key_file_get_boolean(a->config,"dab","free_tuning",NULL);
}
static double dab_frequency(App *a) {
    return dab_free_tuning(a) ? g_key_file_get_double(a->config,"dab","frequency_hz",NULL)
        : dab_channels[dab_channel(a)].hz;
}
static const int t2_rates[] = {8000000};
static const int terrestrial_rates[] = {150000, 250000, 40000, 35000, 333000, 500000, 1000000, 2000000};

static void fatal(const char *fmt, ...) G_GNUC_PRINTF(1, 2) G_GNUC_NORETURN;
static void fatal(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr); exit(2);
}

static char *setting(App *a, const char *section, const char *key) {
    GError *error = NULL;
    char *value = g_key_file_get_string(a->config, section, key, &error);
    if (!value) fatal("Config [%s] %s: %s", section, key, error->message);
    return value;
}

static char *b210_receive_port(App *a) {
    if (a->standard==4) return setting(a,"dab","rx_input");
    char *port=g_key_file_get_string(a->config,"b210","rx_input",NULL);
    if (port) return port;
    /* Older INIs stored the UHD antenna name on channel zero. */
    char *antenna=setting(a,"b210","antenna");
    if (!strcmp(antenna,"RX2")) port=g_strdup("RX1");
    else if (!*antenna || !strcmp(antenna,"TX/RX")) port=g_strdup("TRX1");
    else return antenna;
    g_free(antenna);
    return port;
}

static int integer_setting(App *a, const char *section, const char *key, int low, int high) {
    char *s = setting(a, section, key), *end;
    errno = 0;
    long n = strtol(s, &end, 10);
    if (errno || end == s || *end || n < low || n > high) fatal("Config [%s] %s: invalid value %s", section, key, s);
    g_free(s); return n;
}

static void validate_rtlsdr_serial(const char *serial) {
    if (!*serial) fatal("RTL-SDR serial must not be empty");
    for (const char *p = serial; *p; ++p)
        if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_' && *p != '.')
            fatal("RTL-SDR serial must contain only letters, digits, '.', '_' or '-'");
}

static void select_rtlsdr_serial(App *a, const char *serial) {
    validate_rtlsdr_serial(serial);
    char *saved = setting(a, "rtlsdr", "args");
    char **parts = g_strsplit(saved, ",", -1);
    GString *selection = g_string_new("driver=rtlsdr");
    for (unsigned i = 0; parts[i]; ++i) {
        char *arg = g_strstrip(parts[i]);
        char *equals = strchr(arg, '=');
        char *key = equals ? g_strndup(arg, equals-arg) : g_strdup(arg);
        g_strstrip(key);
        /* Old SoapyRTLSDR uses rtl=, newer versions use index=. Both take
         * precedence over a serial inside the driver, so discard stale indices. */
        if (*arg && strcmp(key, "driver") && strcmp(key, "serial") && strcmp(key, "rtl") && strcmp(key, "index"))
            g_string_append_printf(selection, ",%s", arg);
        g_free(key);
    }
    g_string_append_printf(selection, ",serial=%s", serial);
    g_key_file_set_string(a->config, "rtlsdr", "args", selection->str);
    g_string_free(selection, TRUE); g_strfreev(parts); g_free(saved);
    a->source = SOURCE_RTLSDR;
}

/* Converter LO changes RF labels; receiver offset selects a channel inside
 * the raw SDR band. Keep these independent, including raw recording metadata. */
static const char *shift_section(App *a) {
    static const char *sections[]={"dvbs","dvbs2","dvbt",[STANDARD_DIGINICAM]="diginicam",[STANDARD_AVM]="avm"};
    return (unsigned)a->standard<G_N_ELEMENTS(sections) && !hardware_ts_source(a) ? sections[a->standard] : NULL;
}
static double receiver_offset(App *a) {
    const char *section=shift_section(a);
    if (!section || !g_key_file_has_key(a->config,section,"tune_shift_hz",NULL)) return 0;
    GError *error=NULL;
    double offset=g_key_file_get_double(a->config,section,"tune_shift_hz",&error);
    if (error) { g_error_free(error); return NAN; }
    return offset;
}
/* Keep frequency and lo_offset as IF and effective LO for the pipeline,
 * recordings and older presets. Range lookup always starts from requested RF. */
static gboolean converter_ranges_active(App *a) {
    return hardware_source(a) &&
        g_key_file_has_key(a->config,"converter_ranges",sources[a->source],NULL);
}

static double converter_lo(App *a, double rf) {
    const char *source=sources[a->source];
    if (!converter_ranges_active(a))
        return g_key_file_get_double(a->config,source,"lo_offset",NULL);
    if (a->standard==4 && a->source==2 && g_key_file_get_boolean(a->config,"dab","mixer_enabled",NULL)) return 0;
    gsize n=0;
    double *ranges=g_key_file_get_double_list(a->config,"converter_ranges",source,&n,NULL);
    double lo=0;
    for (gsize i=0;i+2<n;i+=3) {
        if (rf>=ranges[i] && rf<=ranges[i+1]) { lo=ranges[i+2]; break; }
    }
    g_free(ranges);
    return lo;
}

static void store_converter_tuning(App *a,double rf) {
    const char *source=sources[a->source];
    double lo=converter_lo(a,rf);
    g_key_file_set_double(a->config,source,"lo_offset",lo);
    g_key_file_set_double(a->config,source,"frequency",rf-lo);
}

static void store_dab_tuning(App *a) {
    double rf=dab_frequency(a);
    if (converter_ranges_active(a)) store_converter_tuning(a,rf);
    else g_key_file_set_double(a->config,sources[a->source],"frequency",rf);
}

static int amatv_detector(App *a) {
    char *value=g_key_file_get_string(a->config,"amatv","detector",NULL);
    if (value) {
        int detector=!strcmp(value,"hybrid") ? AM_HYBRID : !strcmp(value,"synchronous") ? AM_SYNCHRONOUS : AM_ENVELOPE;
        g_free(value);
        return detector;
    }
    /* Older INIs store only the synchronous switch. */
    return g_key_file_get_boolean(a->config,"amatv","synchronous",NULL);
}
static gboolean amatv_secam(App *a) {
    return g_key_file_get_boolean(a->config,"amatv","secam_dk",NULL);
}
static const char *amatv_sound_key(App *a) {
    return amatv_secam(a) ? "secam_sound_hz" : "pal_sound_hz";
}
static int amatv_sound_hz(App *a) {
    int hz=g_key_file_get_integer(a->config,"amatv",amatv_sound_key(a),NULL);
    return hz==5500000 || hz==6000000 || hz==6500000 ? hz : amatv_secam(a) ? 6500000 : 5500000;
}

static double fmatv_bandwidth(App *a) {
    const char *section=sources[a->source];
    double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
    double width=MIN(18000000, rx_usable_bandwidth(section,rate)-2*fabs(receiver_offset(a)));
    if (g_key_file_get_boolean(a->config,section,"filter_enabled",NULL))
        width=MIN(width,g_key_file_get_double(a->config,section,"filter_bandwidth",NULL));
    return floor(width);
}

/* QPSK RRC roll-off 0.1; DX uses the discriminator input filter span. */
static int pzn_bandwidth(const App *a) {
    static const int width[PZN_MODES]={551760,160050,256080,212850,340560,344850,551760,450450};
    return width[a->pzn_selection];
}
static gboolean avm_8psk(const App *a) {
    return g_str_has_suffix(avm_profiles[a->avm_profile],"-8PSK");
}
static gboolean avm_tuning_waterfall(App *a) {
    return a->standard==STANDARD_AVM && avm_profiles[a->avm_profile][0]=='S';
}
static double channel_bandwidth(App *a) { return a->standard==STANDARD_AVM ? avm_bandwidth[a->avm_profile] : a->standard==STANDARD_DIGINICAM ? pzn_bandwidth(a) : a->standard==STANDARD_NICAM ? NICAM_BANDWIDTH : broadcast_radio(a) ? WBFM_BANDWIDTH : analog_tv(a) ? fmatv_bandwidth(a) : a->standard == 4 ? 1536000 : a->standard >= 2 ? a->sr : a->sr*1.35; }
static gboolean bonding_enabled(App *a) {
    return a->standard==2 && !g_key_file_get_boolean(a->config,"dvbt","disable_bonding",NULL);
}
static void bonding_refresh(App *a) {
    if (!a->bonding_button) return;
    gtk_button_set_label(GTK_BUTTON(a->bonding_button),a->bond_pair ? "Bonding\n● Paired" :
        a->bond_active ? "Bonding\n● Merging" : a->bond_detected ? "Bonding\n● Detected" : "Bonding\n○ Off");
    GtkWidget *label=gtk_bin_get_child(GTK_BIN(a->bonding_button));
    /* Reserve the same width for every status; the two lines never resize
     * neighbouring DVB information buttons when discovery advances. */
    gtk_label_set_width_chars(GTK_LABEL(label),12);
    gtk_label_set_max_width_chars(GTK_LABEL(label),12);
    gtk_label_set_ellipsize(GTK_LABEL(label),PANGO_ELLIPSIZE_END);
    gtk_label_set_justify(GTK_LABEL(label),GTK_JUSTIFY_CENTER);
    /* Keep both lines inside the compact spectrum control row. The heading
     * uses the small button font; the status is smaller. */
    PangoAttrList *attributes=pango_attr_list_new();
    PangoAttribute *size=pango_attr_size_new_absolute(8*PANGO_SCALE);
    size->start_index=strlen("Bonding\n");pango_attr_list_insert(attributes,size);
    PangoAttribute *weight=pango_attr_weight_new(PANGO_WEIGHT_BOLD);
    weight->start_index=strlen("Bonding\n");pango_attr_list_insert(attributes,weight);
    gtk_label_set_attributes(GTK_LABEL(label),attributes);pango_attr_list_unref(attributes);
    GtkStyleContext *style=gtk_widget_get_style_context(a->bonding_button);
    /* The active button is intentionally not clickable, but its status lamp
     * must remain lit. Use explicit styling for the disabled state too. */
    gboolean receiving=a->running && !a->stopping;
    gboolean lit=receiving && (a->bond_detected || a->bond_active);
    gboolean automatic=bonding_enabled(a);
    if (lit && !automatic) gtk_style_context_add_class(style,"bonding-manual");
    else gtk_style_context_remove_class(style,"bonding-manual");
    if (lit && automatic) gtk_style_context_add_class(style,"bonding-lit");
    else gtk_style_context_remove_class(style,"bonding-lit");
    gtk_widget_set_sensitive(a->bonding_button,receiving && a->bond_detected && !a->bond_active);
    char *tip=a->bond_detected ? g_strdup_printf("Partner at %+.0f Hz in this IQ input. %s Recovery buffer: 8 seconds.",a->bond_peer_offset,
        a->bond_pair ? "Bonding is active; both channel announcements verified." :
        a->bond_active ? "Merger enabled; waiting for the partner announcement." :
        "Click to enable the second DVB-T receiver and TS merger.") :
        g_strdup("DVB-T bonding detection (40 kHz). The first channel stays centered; a valid announcement automatically starts the partner above or below it, unless automatic bonding is disabled in Mode.");
    gtk_widget_set_tooltip_text(a->bonding_button,tip);g_free(tip);
}
enum { KNUCKER_MIN_KHZ = 44000, KNUCKER_MAX_KHZ = 1002000 };
static const char knucker_frequency_range[] = "Knucker tuning range is 44–1002 MHz in whole kHz.";

/* CombiTunerExpress -b accepts a variable narrow band and discrete wider bands. */
static const int knucker_wide_khz[] = {1000, 1700, 2000, 5000, 6000, 7000, 8000};

static int knucker_band_index(int hz) {
    if (hz >= 150000 && hz <= 500000 && hz % 1000 == 0) return 0;
    for (guint i = 0; i < G_N_ELEMENTS(knucker_wide_khz); ++i)
        if (hz == 1000 * knucker_wide_khz[i]) return (int)i + 1;
    return -1;
}

static gboolean moon_enabled(App *a) {
    return a->config && a->standard<4 && !hardware_ts_source(a) &&
        g_key_file_get_boolean(a->config,"moon","enabled",NULL);
}

static double moon_center(App *a) {
    const char *section=sources[a->source];
    return g_key_file_get_double(a->config,section,"frequency",NULL) +
        (hardware_source(a) ? g_key_file_get_double(a->config,section,"lo_offset",NULL) : 0);
}

static double configured_channel_hz(App *a) {
    if (!a->config || !g_key_file_has_key(a->config,sources[a->source],"frequency",NULL)) return NAN;
    return moon_center(a)+receiver_offset(a);
}

static double effective_offset(App *a) {
    if (a->running && moon_enabled(a) && a->moon_report_time) return a->moon_applied_offset;
    return receiver_offset(a);
}

static const char *moon_problem(App *a) {
    char *rx=g_key_file_get_string(a->config,"logging","my_locator",NULL);
    char *dx=g_key_file_get_string(a->config,"moon","dx_locator",NULL);
    gboolean valid=maidenhead_center(rx,NULL,NULL) && maidenhead_center(dx,NULL,NULL);
    g_free(rx); g_free(dx);
    if (!valid) return "Set My Locator and the DX locator under Log before enabling moon tracking.";
    double tx=configured_channel_hz(a);
    double center=moon_center(a);
    if (!(tx>0 && tx<=1e12 && center>0 && isfinite(center)))
        return "Set the receiver RF frequency in Input or select an IQ file with a known center frequency.";
    double rate=g_key_file_get_double(a->config,sources[a->source],"sample_rate",NULL);
    if (!rx_bandwidth_fits(sources[a->source],rate,tx-center,channel_bandwidth(a)))
        return "The EME channel is outside the IQ band. Set the input center near the DX transmit frequency.";
    return NULL;
}

static const char *receiver_offset_problem(App *a) {
    if (a->source == SOURCE_RTL_DVBT) {
        double hz = g_key_file_get_double(a->config,"rtl_dvbt","frequency",NULL);
        if (!rx_frequency_valid("rtlsdr",hz)) return "Set an RTL-SDR receive frequency within the tuner range.";
        if (a->standard != 2 || !rtl_dvbt_bandwidth(a->sr))
            return "RTL2832 hardware requires DVB-T with 6, 7 or 8 MHz channel bandwidth.";
        return NULL;
    }
    if (a->source==SOURCE_MT_EXPRESS) {
        double hz=g_key_file_get_double(a->config,"mt_express","frequency",NULL);
        if (!isfinite(hz) || hz<144e6 || hz>2450e6 || fmod(hz,1000)!=0)
            return "MT Express frequency must be 144–2450 MHz in whole kHz.";
        if (a->standard>1 || a->sr<70000 || a->sr>10000000)
            return "MT Express requires DVB-S/S2 and 70–10000 ksym/s.";
        int code=mt_code_index(a);
        if (code<0 || code>(a->standard ? 28 : 6) || mt_setting(a,"input_b")<0 || mt_setting(a,"input_b")>1 ||
            mt_setting(a,"search_khz")<0 || mt_setting(a,"search_khz")>30000)
            return "Invalid MT Express input, acquisition range or modulation/code rate.";
        return NULL;
    }
    if (moon_enabled(a)) {
        const char *issue=moon_problem(a);
        if (issue) return issue;
    }
    if (knucker_source(a)) {
        char *program=g_key_file_get_string(a->config,"paths","knucker",NULL);
        gboolean empty=!program || !*program;
        g_free(program);
        if (empty) return "Enter the path to the CombiTunerExpress binary in Input → BATC Knucker.";
        double hz=g_key_file_get_double(a->config,"knucker","frequency",NULL);
        if (!isfinite(hz) || hz<KNUCKER_MIN_KHZ*1000 || hz>KNUCKER_MAX_KHZ*1000 || fmod(hz,1000)!=0)
            return knucker_frequency_range;
        if (a->standard!=2 || knucker_band_index(a->sr)<0)
            return "Knucker requires DVB-T and a bandwidth of 150–500 (whole kHz), 1000, 1700, 2000, 5000, 6000, 7000 or 8000 kHz.";
        return NULL;
    }
    if (a->standard == 4) {
        char *name=g_key_file_get_string(a->config,"dab","channel",NULL);
        int index=dab_channel_index(name);g_free(name);
        if (!dab_free_tuning(a) && index<0) return "DAB: unknown Band III channel in [dab] channel.";
        double rf=dab_frequency(a);
        if (!isfinite(rf) || rf<1 || rf>6000000000.0 || floor(rf)!=rf)
            return "DAB: enter a frequency from 1 Hz to 6 GHz, in whole Hz.";
        char *profile=g_key_file_get_string(a->config,"dab","profile",NULL);
        gboolean known=profile && (!strcmp(profile,"normal") || !strcmp(profile,"weak") || !strcmp(profile,"aircraft"));g_free(profile);
        if (!known) return "DAB profile must be normal, weak or aircraft.";
        double rate=g_key_file_get_double(a->config,sources[a->source],"sample_rate",NULL);
        if (!isfinite(rate) || rate<2048000 || rate>100000000 || (a->source==2 && rate<4000000))
            return "DAB: select at least 2.048 MS/s, or 4 MS/s for B210, within the selected SDR limits.";
        if (hardware_source(a) && !converter_ranges_active(a) && g_key_file_get_double(a->config,sources[a->source],"lo_offset",NULL)!=0)
            return "DAB: set converter LO offset to zero; use the B210 fixed IF option for the external mixer.";
        if (g_key_file_get_boolean(a->config,sources[a->source],"filter_enabled",NULL) &&
            g_key_file_get_double(a->config,sources[a->source],"filter_bandwidth",NULL)<1536000)
            return "DAB: disable the narrow IQ filter or select at least 1.536 MHz.";

        if (a->source==2 && g_key_file_get_boolean(a->config,"dab","mixer_enabled",NULL)) {
            double intermediate=g_key_file_get_double(a->config,"dab","if_hz",NULL);
            if (!isfinite(intermediate) || intermediate<46000000 || intermediate>126428000 || rf-intermediate-2500000<46000000)
                return "DAB mixer IF must be 46..126.428 MHz and RF minus IF minus 2.5 MHz must be at least 46 MHz.";
            char *input=g_key_file_get_string(a->config,"dab","rx_input",NULL);
            char *port=g_key_file_get_string(a->config,"dab","lo_port",NULL);
            gboolean valid=input && (!strcmp(input,"TRX1") || !strcmp(input,"RX1") || !strcmp(input,"TRX2") || !strcmp(input,"RX2")) &&
                port && (!strcmp(port,"TRX1") || !strcmp(port,"TRX2"));
            gboolean collision=!g_strcmp0(input,port) && g_key_file_get_boolean(a->config,"dab","lo_output_enabled",NULL);
            g_free(input);g_free(port);
            if (!valid) return "DAB: invalid B210 input or LO port.";
            if (collision) return "DAB: IF receive input and LO output must use separate physical ports.";
        }
    }
    if (a->standard == 3) {
        const char *section=sources[a->source];
        double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
        double filter=g_key_file_get_double(a->config,section,"filter_bandwidth",NULL);
        if (a->sr != 8000000 || !isfinite(rate) || rate < 8000000 || rate > 20000000)
            return "DVB-T2 broadcast: select 8 MHz BW and 8..20 Msps input (10 Msps recommended).";
        if (g_key_file_get_boolean(a->config,section,"filter_enabled",NULL) && filter < 8000000)
            return "DVB-T2: disable the narrow IQ filter or select at least 8 MHz.";
    }
    if ((!a->source || a->source==SOURCE_FILE) && receiver_offset(a)==0) return NULL;
    const char *section=sources[a->source];
    GError *error=NULL;
    double frequency=g_key_file_get_double(a->config,section,"frequency",&error);
    if (error) { g_error_free(error); frequency=NAN; error=NULL; }
    double lo=g_key_file_get_double(a->config,section,"lo_offset",&error);
    if (error) { g_error_free(error); lo=NAN; }
    double rate=g_key_file_get_double(a->config,sources[a->source],"sample_rate",NULL);
    double offset=receiver_offset(a);
    if (a->source == SOURCE_AIRSPYR2 && !rx_airspyr2_rate_valid(rate)) {
        g_snprintf(a->receiver_offset_error,sizeof(a->receiver_offset_error),
            "Airspy R2: select sample rate 2500000 or 10000000 samples/s (also checked against the connected device).");
        return a->receiver_offset_error;
    }
    if (hardware_source(a) && (!rx_tuning_valid(section,frequency,offset) || !isfinite(lo) ||
        !isfinite(frequency+lo+offset) || frequency+lo+offset < 0)) {
        g_snprintf(a->receiver_offset_error,sizeof(a->receiver_offset_error),
            "%s: invalid SDR/IF tuning. SDR/IF %.9g Hz + converter LO %+.9g Hz + receiver offset %+.9g Hz. "
            "Hardware range: %.9g..%.9g Hz%s. Converter LO changes the RF label, not the hardware range.",
            source_labels[a->source],frequency,lo,offset,rx_frequency_min(section),rx_frequency_max(section),
            a->source == SOURCE_FCDPP ? " (240..420 MHz gap)" : "");
        return a->receiver_offset_error;
    }
    double width=channel_bandwidth(a);
    if (!rx_bandwidth_fits(section,rate,offset,width) ||
        (a->standard==2 && offset && 2*fabs(offset)+width>rate*.95)) {
        g_snprintf(a->receiver_offset_error,sizeof(a->receiver_offset_error),
            "Receiver offset + channel bandwidth does not fit %s. Required: %.9g Hz; usable: %.9g Hz; "
            "sample rate: %.9g samples/s; receiver offset: %+.9g Hz. "
            "%s Reduce symbol rate/bandwidth or offset, or increase sample rate.",
            source_labels[a->source],width+2*fabs(offset),rx_usable_bandwidth(section,rate),rate,offset,
            a->standard==STANDARD_AVM ? "Bandwidth follows the AVM submode." : a->standard==STANDARD_DIGINICAM ? "Bandwidth follows the digiNICAM submode." : a->standard >= 2 ? "DVB-T/T2 uses the selected channel bandwidth." : "DVB-S/S2 bandwidth = symbol rate x 1.35 (35% roll-off).");
        return a->receiver_offset_error;
    }
    width=g_key_file_get_double(a->config,sources[a->source],"filter_bandwidth",NULL);
    if (g_key_file_get_boolean(a->config,sources[a->source],"filter_enabled",NULL) &&
        !rx_bandwidth_fits(section,rate,offset,width)) {
        g_snprintf(a->receiver_offset_error,sizeof(a->receiver_offset_error),
            "Receiver offset + IQ filter does not fit the source band. "
            "Receiver offset: %+.9g Hz; filter bandwidth: %.9g Hz; source sample rate: %.9g samples/s. "
            "Reduce the offset or filter width.",offset,width,rate);
        return a->receiver_offset_error;
    }
    return NULL;
}

static int dvbs_acquisition(App *a) {
    if (!g_key_file_has_key(a->config,"leandvb","dvbs_acquisition",NULL)) return 0;
    char *value=setting(a,"leandvb","dvbs_acquisition");
    for (unsigned i=0; i<G_N_ELEMENTS(dvbs_acquisition_modes); ++i) {
        if (!strcmp(value,dvbs_acquisition_modes[i])) { g_free(value); return i; }
    }
    fatal("Invalid DVB-S acquisition: %s",value);
    return 0;
}

static int s2_choice(App *a, const char *key, const char *const choices[], unsigned count) {
    char *value = setting(a, "leandvb", key);
    for (unsigned i=0; i<count; ++i) if (!strcmp(value, choices[i])) { g_free(value); return i; }
    fatal("Invalid DVB-S2 %s: %s", key, value);
    return 0;
}

/* Contest rates favour reacquisition/latency; high rates favour throughput.
 * Resolve at pipeline creation so GUI changes and IQ metadata use the same rule. */
static gboolean s2_narrowband(App *a) { return a->sr <= 333000; }

static void add(Stage *s, const char *arg) { g_ptr_array_add(s->args, g_strdup(arg)); }
static void add_number(Stage *s, const char *flag, int value) {
    if (flag) add(s, flag);
    g_ptr_array_add(s->args, g_strdup_printf("%d", value));
}

static Stage *new_stage(App *a, const char *key) {
    Stage *s = &a->stages[a->stage_count++];
    s->args = g_ptr_array_new_with_free_func(g_free);
    char *path = setting(a, "paths", key);
    if (!*path) fatal("Empty program path: %s", key);
    char *resolved = strchr(path, '/') ? g_canonicalize_filename(path, a->directory) : g_strdup(path);
    add(s, resolved); g_free(resolved); g_free(path); return s;
}

/* Parse quoting as argv; configuration text is never executed by a shell. */
static void options(App *a, Stage *s, const char *section, const char *key, const char *reserved) {
    char *value = setting(a, section, key);
    int acquisition=!strcmp(key,"dvbs_args") ? dvbs_acquisition(a) : 0;
    if (*value) {
        int count; char **args; GError *error = NULL;
        if (!g_shell_parse_argv(value, &count, &args, &error)) fatal("Config [%s] %s: %s", section, key, error->message);
        char **blocked = g_strsplit(reserved, " ", -1);
        for (int i = 0; i < count; ++i) {
            for (int j = 0; blocked[j]; ++j) {
                size_t n = strlen(blocked[j]);
                if (n && !strncmp(args[i], blocked[j], n) && (!args[i][n] || args[i][n] == '='))
                    fatal("Config [%s] %s: %s is controlled by the GUI/config fields", section, key, blocked[j]);
            }
            if (acquisition && !strcmp(args[i],"--hq")) {
                /* Keep the sampler selected by --hq, in its original position. */
                add(s,"--sampler");
                add(s,"rrc");
            } else if (!acquisition || (strcmp(args[i],"--fastlock") && strcmp(args[i],"--viterbi"))) {
                add(s,args[i]);
            }
        }
        g_strfreev(blocked); g_strfreev(args);
    }
    if (acquisition) add(s,"--viterbi");
    if (acquisition==2) add(s,"--fastlock");
    g_free(value);
}

static void clear_stages(App *a) {
    for (int i = 0; i < a->stage_count; ++i) {
        g_ptr_array_unref(a->stages[i].args);
        memset(&a->stages[i], 0, sizeof(Stage));
    }
    a->stage_count = 0;
}

static gboolean wbfm_fft_detector(App *a) {
    char *value=g_key_file_get_string(a->config,"wbfm","detector",NULL);
    gboolean fft=g_strcmp0(value,"fm1")==0;
    g_free(value);
    return fft;
}
static gboolean wbfm_live_tuning(App *a) {
    return broadcast_radio(a) && a->window && hardware_source(a);
}
static void build_iq_stages(App *a) {
    if (a->standard==4 || wbfm_live_tuning(a)) {
        if (!a->dab.directory) {
            a->dab.directory=g_dir_make_tmp("linrad-dab-XXXXXX",NULL);
            if (!a->dab.directory) fatal("Cannot create private DAB state directory");
        }
    }
    int sample_rate = integer_setting(a, "linrad", "sample_rate", 1, 100000000);
    char *format = setting(a, "linrad", "format"), *ip = setting(a, "linrad", "ip");
    struct in_addr addr;
    if (strcmp(format, "s16") && strcmp(format, "u8")) fatal("Config [linrad] format must be s16 or u8");
    if (inet_pton(AF_INET, ip, &addr) != 1) fatal("Config [linrad] ip must be an IPv4 address");
    Stage *s;
    if (a->source == SOURCE_FILE) {
        sample_rate = integer_setting(a, "file", "sample_rate", 1, 100000000);
        g_free(format); format = setting(a, "file", "format");
        s = new_stage(a, "iq_file");
        char *path = setting(a, "file", "path"), *input_format = setting(a, "file", "input_format");
        char *resolved = *path ? g_canonicalize_filename(path, a->directory) : g_strdup("");
        add(s, "--in"); add(s, resolved);
        add_number(s, "--sample-rate", sample_rate);

        add(s, "--input-format"); add(s, input_format);
        add_number(s, "--header-bytes", integer_setting(a,"file","header_bytes",0,100000000));
        if (a->window) add(s,"--control-stdin");
        g_free(path); g_free(resolved); g_free(input_format);
    } else if (!a->source) {
    s = new_stage(a, "linrad");
    options(a, s, "linrad", "args", "--ip --port --skip --u8 --help -h --sample-rate --filter-bandwidth --control-stdin --moon-track");
    add(s, "--ip"); add(s, ip);
    add_number(s, "--port", integer_setting(a, "linrad", "port", 1, 65535));
    add_number(s, "--skip", integer_setting(a, "linrad", "header_bytes", 0, 65534));
    if (!strcmp(format, "u8")) add(s, "--u8");
    add(s, "--record-stdout");
    add_number(s, "--sample-rate", sample_rate);
    if (a->window) add(s, "--control-stdin");
    } else {
        const char *section = sources[a->source];
        sample_rate = integer_setting(a, section, "sample_rate", a->source == SOURCE_PLUTO ? 2083334 : a->source == SOURCE_AIRSPYR2 ? 2500000 : a->source == SOURCE_AIRSPYHF ? 1000 : rx_rsp(sources[a->source]) ? 62500 : a->source == SOURCE_LIME ? LIME_RX_MIN_RATE : a->source == SOURCE_FCDPP ? FUNCUBE_RATE : a->source == SOURCE_RTLSDR ? 225001 : a->source == SOURCE_AFEDRI ? 48000 : a->source == 3 ? 8138 : a->source == 1 ? 2000000 : 1,
                                      a->source == SOURCE_PLUTO ? 61440000 : a->source == SOURCE_AIRSPYR2 ? 10000000 : a->source == SOURCE_AIRSPYHF ? 768000 : rx_rsp(sources[a->source]) ? 10000000 : a->source == SOURCE_LIME ? LIME_RX_MAX_RATE : a->source == SOURCE_FCDPP ? FUNCUBE_RATE : a->source == SOURCE_RTLSDR ? 3200000 : a->source == SOURCE_AFEDRI ? 2400000 : a->source == 3 ? 196078 : a->source == 1 ? 20000000 : 61440000);
        if (a->source == SOURCE_RTLSDR && !rtlsdr_rate_valid(sample_rate)) fatal("Invalid RTL-SDR sample rate: %d", sample_rate);
        if (a->source == 3 && !sdriq_rate_valid(sample_rate)) fatal("Invalid SDR-IQ sample rate: %d", sample_rate);
        g_free(format); format = setting(a, section, "format");
        if (strcmp(format, "s16") && strcmp(format, "u8")) fatal("Invalid SDR format");
        s = new_stage(a, "sdr");
        add(s, "--source"); add(s, section);
        if (a->source == 1) {
            char *mode=setting(a,"hackrf","rf_amp");
            add(s,"--hackrf-amp"); add(s,mode); g_free(mode);
        }
        if (a->source==SOURCE_PLUTO && g_key_file_has_key(a->config,section,"iio_buffer_samples",NULL))
            add_number(s,"--pluto-buffer-samples",integer_setting(a,section,"iio_buffer_samples",1,1048576));
        if (a->standard==4 || wbfm_live_tuning(a)) {add(s,"--dab-state-dir");add(s,a->dab.directory);}
        if (a->window) add(s, "--control-stdin");
        add(s, "--format"); add(s, format);
        add_number(s, "--sample-rate", sample_rate);
        {
            char value[G_ASCII_DTOSTR_BUF_SIZE];

            add(s, "--channel-bandwidth"); add(s,g_ascii_dtostr(value,sizeof(value),channel_bandwidth(a)));
        }
        if (a->source==2) {
            char *clock=setting(a,"b210","clock_source");
            add(s,"--clock-source"); add(s,clock); g_free(clock);
        }
        if (a->standard==4 && a->source==2) {
            if (g_key_file_get_boolean(a->config,"dab","mixer_enabled",NULL)) {
                add_number(s,"--dab-if",integer_setting(a,"dab","if_hz",46000000,126428000));
                if (g_key_file_get_boolean(a->config,"dab","lo_output_enabled",NULL)) {
                    add(s,"--dab-lo-output");char *port=setting(a,"dab","lo_port");add(s,"--dab-lo-port");add(s,port);g_free(port);
                }
            }
        }
        const char *keys[] = {"frequency", "gain", "args", "images", "antenna"};
        const char *flags[] = {"--frequency", "--gain", "--args", "--images", "--antenna"};
        if (a->source == SOURCE_RTLSDR && a->rtlsdr_fallback) {
            add(s,"--rtlsdr-fallback-serial"); add(s,a->rtlsdr_fallback);
        }
        const char *net_keys[] = {"frequency", "gain", "ip", "port", "bind"};
        const char *net_flags[] = {"--frequency", "--gain", "--ip", "--port", "--bind"};
        for (int i = 0; i < 5; ++i) {
            if (a->source==2 && !strcmp(keys[i],"antenna")) {
                char *port=b210_receive_port(a);
                add(s,"--b210-input");add(s,port);g_free(port);
                continue;
            }
            char *value = setting(a, section, a->source == SOURCE_AFEDRI ? net_keys[i] : keys[i]);
            add(s, a->source == SOURCE_AFEDRI ? net_flags[i] : flags[i]); add(s, value); g_free(value);
        }
    }
    int shift=moon_enabled(a) ? 0 : (int)receiver_offset(a);
    if (shift) add_number(s,"--filter-center",shift);
    if (moon_enabled(a)) {
        char *rx=setting(a,"logging","my_locator"), *dx=setting(a,"moon","dx_locator");
        add(s,"--moon-track");
        g_ptr_array_add(s->args,g_strdup_printf("%s,%s,%.0f,%.0f,%.0f",rx,dx,
            configured_channel_hz(a),moon_center(a),ceil(channel_bandwidth(a))));
        g_free(rx); g_free(dx);
    }
    const char *filter_section = sources[a->source];
    if (g_key_file_get_boolean(a->config, filter_section, "filter_enabled", NULL)) {
        int width = integer_setting(a, filter_section, "filter_bandwidth", 10, 100000000);
        if (width < sample_rate/256.0 || width > sample_rate*.95)
            fatal("IQ filter width must be between max(10, sample-rate/256) and 0.95*sample-rate");
        add_number(s, "--filter-bandwidth", width);
    }
    if (a->standard==STANDARD_AVM) {
        s=new_stage(a,"avm");
        add_number(s,NULL,sample_rate);
        add(s,format);
        add(s,avm_profiles[a->avm_profile]);
        if (shift) add_number(s,"--offset-hz",shift);
        if (!avm_monitor_only(a)) add(s,"--playback-ts");
        g_free(format); g_free(ip);
        return;
    }
    if (analog_tv(a) || direct_audio(a)) {
        s=&a->stages[a->stage_count++];
        s->args=g_ptr_array_new_with_free_func(g_free);
        char *self=g_file_read_link("/proc/self/exe",NULL);
        if (!self) fatal("Cannot locate the built-in analog receiver");
        add(s,self); g_free(self);
        if (a->standard==STANDARD_DIGINICAM) {
            add(s,"--decoder-worker=diginicam"); add_number(s,NULL,sample_rate); add(s,format);
            add(s,pzn_labels[a->pzn_selection]);
            if (shift) add_number(s,NULL,shift);
        } else if (a->standard==STANDARD_NICAM) {
            add(s,"--decoder-worker=nicam"); add_number(s,NULL,sample_rate); add(s,format);
        } else if (broadcast_radio(a)) {
            add(s,a->standard==STANDARD_WBFM_OIRT ? "--decoder-worker=wbfm-oirt" : "--decoder-worker=wbfm"); add_number(s,NULL,sample_rate);
            add(s,format);
            add_number(s,NULL,g_key_file_get_integer(a->config,"wbfm","deemphasis_us",NULL));
            if (wbfm_live_tuning(a)) add(s,a->dab.directory);
            if (wbfm_fft_detector(a)) add(s,"--fm1");
        } else {
            add(s,a->standard==STANDARD_AMATV ? "--decoder-worker=amatv" : "--decoder-worker=fmatv"); add_number(s,NULL,sample_rate);
            add_number(s,NULL,fmatv_bandwidth(a)); add(s,format);
            if (a->standard==STANDARD_AMATV) {
                add_number(s,NULL,amatv_sound_hz(a)); add(s,amatv_secam(a) ? "secam" : "pal");
                add(s,amatv_detector_ids[amatv_detector(a)]);
            } else { add(s,filter_section); add_number(s,NULL,a->fmatv_detector); add_number(s,NULL,a->fmatv_audio); }
        }
        g_free(format); g_free(ip);
        return;
    }
    if (a->standard == 4) {
        s=new_stage(a,"dab");
        add(s,"--state-dir");add(s,a->dab.directory);add(s,"--status-stdout");
        if (dab_free_tuning(a)) {
            add(s,"--frequency");g_ptr_array_add(s->args,g_strdup_printf("%.0f",dab_frequency(a)));
        } else {add(s,"--channel");add(s,dab_channels[dab_channel(a)].name);}
        add(s,"--input-format");add(s,format);add_number(s,"--sample-rate",sample_rate);
        char *profile=setting(a,"dab","profile"), *device=setting(a,"dab","audio_device");
        add(s,"--profile");add(s,profile);add(s,"--audio-device");add(s,device);g_free(profile);g_free(device);
        if (g_key_file_get_boolean(a->config,"dab","channel_filter",NULL)) add(s,"--channel-filter");
        g_free(format);g_free(ip);
        return;
    }
    if (a->standard == 3) {
        if (a->sr != 8000000 || sample_rate < 8000000 || sample_rate > 20000000)
            fatal("DVB-T2 broadcast requires 8 MHz BW and 8..20 Msps input (10 Msps recommended)");
        if (g_key_file_get_boolean(a->config, filter_section, "filter_enabled", NULL) &&
            integer_setting(a, filter_section, "filter_bandwidth", 10, 100000000) < 8000000)
            fatal("DVB-T2: disable the narrow IQ filter or select at least 8 MHz");
        s = &a->stages[a->stage_count++];
        s->args = g_ptr_array_new_with_free_func(g_free);
        char *self = g_file_read_link("/proc/self/exe", NULL);
        if (!self) fatal("Cannot locate the built-in DVB-T2 decoder");
        add(s, self); g_free(self); add(s, "--decoder-worker=dvbt2");
        add(s, "--input-format"); add(s, format);
        add_number(s, "--sample-rate", sample_rate); add_number(s, "--bandwidth", a->sr);
        add_number(s, "--plp", integer_setting(a, "dvbt2", "plp", -1, 255));
        add(s, "--ldpc");
        add(s, g_key_file_get_boolean(a->config,"dvbt2","gpu_ldpc",NULL) ? "gpu" : "cpu");
    } else if (a->standard == 2) {
        s = &a->stages[a->stage_count++];
        s->args = g_ptr_array_new_with_free_func(g_free);
        char *self = g_file_read_link("/proc/self/exe", NULL);
        if (!self) fatal("Cannot locate the built-in DVB-T decoder");
        if (a->sr==40000) {
            add(s,self);add(s,"--decoder-worker=bonding");
            if (!bonding_enabled(a)) add(s,"--no-auto");
            add_number(s,"--anchor-offset",shift);
            add(s,"--");
        }
        add(s, self); g_free(self); add(s, "--decoder-worker=dvbt");
        options(a, s, "rbdvbt_rx", "args", "--stdin --input-format --sample-rate --sr --gi --fec --stdout-ts --ts-out --udp-ts --udp-out --visualizer-udp --frequency-offset --channel-filter --local-pilot-correction");
        if (g_key_file_get_boolean(a->config,"dvbt","local_pilot_correction",NULL))
            add(s,"--local-pilot-correction");
        if (shift && a->sr!=40000) add_number(s,"--frequency-offset",shift);
        /* These are essential for the integrated live decode path, even when
         * an older/empty config does not supply them. */
        add(s, "--live"); add(s, "--resample-to-dvbt-rate");
        add(s, "--stdin"); add(s, "--input-format"); add(s, format);
        add_number(s, "--sample-rate", sample_rate); add_number(s, "--sr", a->sr);
        add(s, "--gi"); add(s, guards[a->gi]); add(s, "--fec"); add(s, fecs[a->fec]); add(s, "--stdout-ts");
    } else {
        char *backend=setting(a,"leandvb","backend");
        gboolean embedded=!strcmp(backend,"embedded");
        if (!embedded && strcmp(backend,"external")) fatal("Invalid LeanDVB backend: %s",backend);
        g_free(backend);
        if (embedded) {
            s=&a->stages[a->stage_count++]; s->args=g_ptr_array_new_with_free_func(g_free);
            char *self=g_file_read_link("/proc/self/exe",NULL);
            if (!self) fatal("Cannot locate the built-in LeanDVB decoder");
            add(s,self); g_free(self); add(s,"--decoder-worker=leansdr");
        } else s = new_stage(a, "leandvb");
        options(a, s, "leandvb", a->standard ? "dvbs2_args" : "dvbs_args",
                embedded ? "--s16 --u8 --f32 -f --standard --sr --cr --modcods --derotate --ldpc-helper --nhelpers --ldpc-batch" :
                           "--s16 --u8 --f32 -f --standard --sr --cr --modcods --derotate");
        if (shift) add_number(s,"--derotate",shift);
        if (a->standard==1) {
            int acquisition=s2_choice(a,"acquisition",s2_acquisition_modes,G_N_ELEMENTS(s2_acquisition_modes));
            if (acquisition==1 || (acquisition==0 && s2_narrowband(a))) add(s,"--fastlock");
        }
        add(s, !strcmp(format, "u8") ? "--u8" : "--s16"); add_number(s, "-f", sample_rate);
        add(s, "--standard"); add(s, standards[a->standard]); add_number(s, "--sr", a->sr);
        if (embedded && a->standard==1) {
            char *mode=setting(a,"leandvb","ldpc_mode");
            if (!strcmp(mode,"soft")) {
                gboolean gpu=g_key_file_get_boolean(a->config,"leandvb","gpu_ldpc",NULL);
#ifdef _WIN32
                gpu=FALSE;
#endif
                add(s,"--ldpc-helper"); add(s,gpu ? "builtin-gpu" : "builtin");
                add_number(s,"--nhelpers",gpu ? 1 : integer_setting(a,"leandvb","helpers",1,8));
                int latency=s2_choice(a,"latency",s2_latency_modes,G_N_ELEMENTS(s2_latency_modes));
                add_number(s,"--ldpc-batch",latency==1 || (latency==0 && s2_narrowband(a)) ? 1 : 32);
            } else if (strcmp(mode,"bitflip")) fatal("Invalid LDPC mode: %s",mode);
            g_free(mode);
        }
        if (a->standard == 0) { add(s, "--cr"); add(s, fecs[a->fec]); }
        else {
            char *mask = g_strdup_printf("0x%x", 1u << modcods[a->constellation][a->fec]);
            add(s, "--modcods"); add(s, mask); g_free(mask);
        }
    }
    g_free(format); g_free(ip);
}

static const char *pipeline_problem(App *a) {
    if (a->standard==STANDARD_AVM) {
        if (hardware_ts_source(a)) return "AVM requires a tuned IQ source.";
        const char *section=sources[a->source];
        int rate=g_key_file_get_integer(a->config,section,"sample_rate",NULL);
        int width=avm_bandwidth[a->avm_profile];
        if (rate<width) return "AVM IQ sample rate is below the selected bandwidth.";
        int modem_rate=avm_profiles[a->avm_profile][0]=='S' ? width*16/5 : width*2;
        if (rate==modem_rate) return "Select an IQ sample rate different from the AVM internal modem rate.";
        if (g_key_file_get_boolean(a->config,section,"filter_enabled",NULL) &&
            g_key_file_get_integer(a->config,section,"filter_bandwidth",NULL)<width)
            return "Widen or disable the IQ filter for this AVM submode.";
    }
    if (a->standard==STANDARD_DIGINICAM) {
        if (hardware_ts_source(a)) return "digiNICAM requires an IQ source.";
        const char *section=sources[a->source];
        double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
        if (!(rate>=NICAM_MIN_RATE && rate<=NICAM_MAX_RATE))
            return "digiNICAM needs an IQ sample rate between 600 kS/s and 64 MS/s.";
        if (g_key_file_get_boolean(a->config,section,"filter_enabled",NULL) &&
            g_key_file_get_integer(a->config,section,"filter_bandwidth",NULL)<pzn_bandwidth(a))
            return "Widen the IQ filter for the selected digiNICAM submode.";
    }
    if (a->standard==STANDARD_NICAM) {
        if (hardware_ts_source(a)) return "NICAM-728 requires an IQ source.";
        const char *section=sources[a->source];
        double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
        if (!(rate>=NICAM_MIN_RATE && rate<=NICAM_MAX_RATE))
            return "NICAM-728 needs an IQ sample rate between 600 kS/s and 64 MS/s.";
        if (g_key_file_get_boolean(a->config,section,"filter_enabled",NULL) &&
            g_key_file_get_integer(a->config,section,"filter_bandwidth",NULL)<NICAM_BANDWIDTH)
            return "NICAM-728 needs at least 510 kHz of IQ bandwidth.";
    }
    if (broadcast_radio(a)) {
        if (hardware_ts_source(a)) return "WBFM requires an IQ source.";
        const char *section=sources[a->source];
        double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
        if (!(rate>=WBFM_MIN_RATE && rate<=WBFM_MAX_RATE))
            return "WBFM needs an IQ sample rate between 240 kS/s and 61.44 MS/s.";
        if (g_key_file_get_boolean(a->config,section,"filter_enabled",NULL) &&
            g_key_file_get_integer(a->config,section,"filter_bandwidth",NULL)<WBFM_MIN_FILTER_HZ)
            return "WBFM needs at least 50 kHz IQ bandwidth. Widen the filter or disable it.";
    }
    if (analog_tv(a) && !hardware_ts_source(a)) {
        double rate=g_key_file_get_double(a->config,sources[a->source],"sample_rate",NULL);
        if (rate<5000000 || rate>64000000) return "Analog TV needs a wideband IQ input (5–64 MS/s). Select 20 MS/s for PAL colour.";
        if (fmatv_bandwidth(a)<FMATV_MIN_BANDWIDTH_HZ) return "Analog TV: increase the IQ filter bandwidth or disable the filter.";
    }
    return receiver_offset_problem(a);
}

static void build_pipeline(App *a) {
    const char *problem=pipeline_problem(a);
    if (problem) fatal("%s",problem);
    if (!valid_fec(a, a->fec)) fatal("Invalid FEC for the selected standard/constellation");
    if (udp_output(a)) {
        char *host = setting(a, "renderer", "udp_host");
        struct in_addr destination;
        if (inet_pton(AF_INET, host, &destination) != 1 || destination.s_addr == INADDR_ANY ||
            destination.s_addr == INADDR_BROADCAST) fatal("Config [renderer] udp_host must be a destination IPv4 address");
        g_free(host);
        integer_setting(a, "renderer", "udp_port", 1, 65535);
    }
    clear_stages(a);
    a->batc_receiver=FALSE;
    Stage *s;
    if (a->source==SOURCE_MT_EXPRESS) {
        s = new_stage(a,"mt_express");
        int code=mt_code_index(a);
        add_number(s,NULL,g_key_file_get_double(a->config,"mt_express","frequency",NULL)/1000);
        add_number(s,NULL,a->sr); add_number(s,NULL,a->standard+1);
        add_number(s,NULL,a->standard || !code ? code : 1<<(code-1));
        add_number(s,NULL,mt_setting(a,"input_b")); add_number(s,NULL,mt_setting(a,"search_khz"));
        for (unsigned i=0;i<G_N_ELEMENTS(mt_loop_keys);++i) add_number(s,NULL,mt_setting(a,mt_loop_keys[i]));
        add_number(s,NULL,!!mt_setting(a,"dx_relock"));
        add_number(s,NULL,mt_setting(a,"detector1"));
        add_number(s,NULL,mt_setting(a,"detector2"));
    } else if (a->source == SOURCE_RTL_DVBT) {
        s = new_stage(a,"rtl_dvbt");
        add_number(s,"--freq",g_key_file_get_double(a->config,"rtl_dvbt","frequency",NULL));
        add_number(s,"--bw",a->sr/1000000);
        char *device = setting(a,"rtl_dvbt","device");
        if (*device) { add(s,"--device"); add(s,device); }
        g_free(device);
        for (guint i=0;i<G_N_ELEMENTS(rtl_dvbt_options);i++) {
            g_ptr_array_add(s->args,g_strconcat("--",rtl_dvbt_options[i].key,NULL));
            g_ptr_array_add(s->args,setting(a,"rtl_dvbt",rtl_dvbt_options[i].key));
        }
    } else if (knucker_source(a)) {
        s = new_stage(a,"knucker");
        a->batc_receiver=TRUE;
#ifdef HAVE_LOCAL_KNUCKER
        char *base=g_path_get_basename(s->args->pdata[0]);
        a->batc_receiver=strcmp(base,"knucker_rx")!=0;
        g_free(base);
#endif
        if (a->batc_receiver) {
            add(s,"-m"); add(s,"dvbt");
            add_number(s,"-f",g_key_file_get_double(a->config,"knucker","frequency",NULL)/1000);
            add_number(s,"-b",a->sr/1000);
            /* fd 0 is the write end of the TS pipe for this child only. */
            add(s,"-n"); add(s,"/proc/self/fd/0");
        } else {
            add(s,"--stdout-ts");
            add_number(s,"--freq",g_key_file_get_double(a->config,"knucker","frequency",NULL)/1000);
            add_number(s,"--bw",a->sr/1000);
            add(s,"--tsv");
            char *dir=g_path_get_dirname(s->args->pdata[0]);
            g_ptr_array_add(s->args,g_build_filename(dir,"knucker-receiver.tsv",NULL));
            g_free(dir);
        }
    } else build_iq_stages(a);
    if (!ts_playback(a)) {
        for (int i=0;i<a->stage_count;++i) g_ptr_array_add(a->stages[i].args,NULL);
        return;
    }
    char *vlc_input = g_strdup("fd://0");
    if (a->renderer == RENDER_SRT) {
        char *url = setting(a, "srt", "url");
        GError *error = NULL;
        if (!srt_output_validate_url(url, &error)) fatal("%s", error->message);
        s = &a->stages[a->stage_count++];
        s->args = g_ptr_array_new_with_free_func(g_free);
        char *self = g_file_read_link("/proc/self/exe", NULL);
        if (!self) fatal("Cannot locate the built-in SRT supervisor");
        add(s, self); g_free(self); add(s, "--srt-worker");
        add(s, "--url"); add(s, url); g_free(url);
        char *ffmpeg = setting(a, "paths", "ffmpeg");
        char *resolved = strchr(ffmpeg, '/') ? g_canonicalize_filename(ffmpeg, a->directory) : g_strdup(ffmpeg);
        add(s, "--ffmpeg"); add(s, resolved); g_free(resolved); g_free(ffmpeg);
        add_number(s, "--loss-ms", integer_setting(a, "srt", "loss_timeout_ms", 100, 60000));
        add_number(s, "--retry-ms", integer_setting(a, "srt", "retry_interval_ms", 100, 60000));
        add_number(s, "--fps", integer_setting(a, "srt", "fps", 1, 60));
        add_number(s, "--bitrate-kbps", integer_setting(a, "srt", "video_bitrate_kbps", 100, 50000));
        char *preset = setting(a, "srt", "x264_preset");
        if (!srt_output_valid_preset(preset)) fatal("Invalid [srt] x264_preset: %s", preset);
        add(s, "--preset"); add(s, preset); g_free(preset);
        add_number(s, "--video-threads", integer_setting(a, "srt", "video_threads", 0, 64));
        add_number(s, "--filter-threads", integer_setting(a, "srt", "filter_threads", 0, 64));
    } else if (a->renderer == RENDER_CUSTOM) {
        s = new_stage(a, "custom_renderer");
        options(a, s, "renderer", "args", "");
        /* The renderer chooses its own stdin syntax via {input}; no shell. */
        char *input = g_strdup("-");
        for (guint i=1; i<s->args->len; ++i) {
            char *arg = g_ptr_array_index(s->args, i);
            char **parts = g_strsplit(arg, "{input}", -1);
            g_ptr_array_index(s->args, i) = g_strjoinv(input, parts);
            g_strfreev(parts); g_free(arg);
        }
        g_free(input);
    } else if (a->renderer == RENDER_FFPLAY) {
        s = new_stage(a, "ffplay");
        options(a, s, "ffplay", "args", "-i");
        /* FFmpeg uses pipe:0 for stdin. */
        char *input = g_strdup("pipe:0");
        add(s, input); g_free(input);
    } else if (a->renderer != RENDER_FILE && !internal_player(a)) {
        s = new_stage(a, renderers[a->renderer]); options(a, s, "cvlc", "args", "");
        add(s, vlc_input);
    }
    for (int i = 0; i < a->stage_count; ++i) g_ptr_array_add(a->stages[i].args, NULL);
    g_free(vlc_input);
}

static char *describe(App *a) {
    GString *text = g_string_new(NULL);
    for (int i = 0; i < a->stage_count; ++i) {
        if (i) g_string_append(text, "\n  |\n");
        char **args = (char **)a->stages[i].args->pdata;
        for (int j = 0; args[j]; ++j) {
            char *quoted = g_shell_quote(args[j]);
            if (j) g_string_append_c(text, ' ');
            g_string_append(text, quoted); g_free(quoted);
        }
    }
    if (a->standard==STANDARD_AMATV) g_string_append_printf(text,"\n  | AM - C3F · %s · FM audio +%.1f MHz",amatv_secam(a) ? "SECAM D/K" : "PAL",amatv_sound_hz(a)/1e6);
    else if (analog_tv(a)) g_string_append_printf(text,"\n  | FM%d · synchronized PAL · internal video / HDMI · audio %s",a->fmatv_detector,fmatv_audio_names[a->fmatv_audio]);
    if (internal_player(a)) {
        g_string_append(text, "\n  | ");
        g_string_append(text, a->renderer == RENDER_UDP ? "UDP output" : "embedded video panel");
        if (udp_output(a)) {
            char *host = setting(a, "renderer", "udp_host");
            g_string_append_printf(text, " + UDP MPEG-TS -> %s:%d", host,
                integer_setting(a, "renderer", "udp_port", 1, 65535));
            g_free(host);
        }
    }
    if (ts_playback(a) && a->renderer == RENDER_FILE) {
        char *path = setting(a, "renderer", "output_file");
        char *resolved = g_canonicalize_filename(path, a->directory), *quoted = g_shell_quote(resolved);
        g_string_append_printf(text, "\n  > %s  (new MPEG-TS file)", quoted);
        g_free(path); g_free(resolved); g_free(quoted);
    }
    if (use_scatter(a)) g_string_append(text, "\n  + decoder TS -> embedded TSscatterFix (parallel) -> RGB image / service / progress panel");
    return g_string_free(text, FALSE);
}

static void status_log_append(App *a,const char *text) {
    if (!a->status_http && !a->window) return;
    if (!a->status_log) a->status_log=g_string_new(NULL);
    char *valid=g_utf8_make_valid(text,-1);
    g_string_append(a->status_log,valid);g_free(valid);
    if (a->status_log->len>65536) {
        gsize cut=a->status_log->len-65536;
        while ((a->status_log->str[cut]&0xc0)==0x80) ++cut;
        g_string_erase(a->status_log,0,cut);
    }
}
static void status(App *a, const char *message) {
    g_free(a->status_message);a->status_message=g_utf8_make_valid(message,-1);
    status_log_append(a,"[pipeline] ");status_log_append(a,message);status_log_append(a,"\n");
    fprintf(stderr, "[pipeline] %s\n", message);
    if (a->status) {
        gtk_label_set_text(GTK_LABEL(a->status), message);
        gtk_widget_set_tooltip_text(a->status, *message ? message : NULL);
    }
}

static void log_text(App *a, const char *text) {
    status_log_append(a,text);
    if (!a->log) return;
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->log));
    GtkTextIter end, start;
    gtk_text_buffer_get_end_iter(b, &end);
    char *valid = g_utf8_make_valid(text, -1);
    gtk_text_buffer_insert(b, &end, valid, -1); g_free(valid);
    int chars = gtk_text_buffer_get_char_count(b);
    if (chars > 100000) {
        gtk_text_buffer_get_start_iter(b, &start);
        gtk_text_buffer_get_iter_at_offset(b, &end, chars - 80000);
        gtk_text_buffer_delete(b, &start, &end);
    }
    gtk_text_buffer_get_end_iter(b, &end);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(a->log), &end, 0, FALSE, 0, 0);
}

static void record_toggled(GtkToggleButton *button, gpointer data);
static void power_refresh(App *a);

static gboolean record_available(const App *a) {
    return a->running && !a->stopping && a->tune_fd >= 0 &&
        a->source != SOURCE_FILE && !hardware_ts_source(a) &&
        (a->source != SOURCE_AFEDRI || a->afedri_receiving);
}

static void record_refresh(App *a) {
    if (!a->record_button) return;
    g_signal_handlers_block_by_func(a->record_button, record_toggled, a);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->record_button), a->recording);
    g_signal_handlers_unblock_by_func(a->record_button, record_toggled, a);
    gtk_button_set_label(GTK_BUTTON(a->record_button), a->record_pending ? "IQ · waiting…" :
        a->recording ? "● Stop IQ" : "● Record IQ");
    gtk_widget_set_sensitive(a->record_button,
        record_available(a) && !a->record_pending);
    gtk_widget_set_tooltip_text(a->record_button, a->source == SOURCE_FILE ?
        "IQ recording is unavailable during file playback." : !a->running ?
        "Start SDR to record full-band s16 IQ." : "Toggle full-band s16 IQ recording in the configuration directory.");
}

static gboolean request_recording(App *a, gboolean start) {
    char *command;
    if (start) {
        const char *section = sources[a->source];
        double frequency = g_key_file_get_double(a->config, section, "frequency", NULL);
        if (hardware_source(a)) frequency += g_key_file_get_double(a->config, section, "lo_offset", NULL);
        int rate = integer_setting(a, section, "sample_rate", 1, 100000000);
        GDateTime *now = g_date_time_new_now_utc();
        char *stamp = g_date_time_format(now, "%Y%m%dT%H%M%S.%fZ");
        command = g_strdup_printf("record %.0f linrad-dvb-%s-%.0f-%d.iq\n", frequency, stamp, frequency, rate);
        g_free(stamp); g_date_time_unref(now);
    } else command = g_strdup("record-stop\n");
    ssize_t sent;
    do { sent = write(a->tune_fd, command, strlen(command)); } while (sent < 0 && errno == EINTR);
    if (sent == (ssize_t)strlen(command)) a->record_pending = TRUE;
    else status(a, "Cannot send IQ recording command; try again.");
    g_free(command); record_refresh(a);
    return a->record_pending;
}

static void record_toggled(GtkToggleButton *button, gpointer data) {
    App *a = data;
    if (record_available(a) && !a->record_pending)
        request_recording(a, gtk_toggle_button_get_active(button));
    else
        record_refresh(a);
}

static void filter_apply(App *a, int width, gboolean enabled);

static void pzn_display(App *a)
{
    PznService *s=&a->pzn_info;
    if (a->pzn_description) {
        char *description=pzn_service_description(s);
        gtk_label_set_text(GTK_LABEL(a->pzn_description),description);
        gtk_widget_set_visible(a->pzn_description,*description!=0);
        g_free(description);
    }
    if (a->pzn_logo) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(a->pzn_logo),s->preview);
        gtk_widget_set_visible(a->pzn_logo,s->preview!=NULL);
    }
}

static gboolean pzn_fresh(const App *a)
{
    return a->running && !a->stopping && a->pzn_time &&
           g_get_monotonic_time()-a->pzn_time<2*G_USEC_PER_SEC;
}

static void pzn_clear(App *a)
{
    a->pzn_time=0;
    pzn_service_clear(&a->pzn_info);
    pzn_display(a);
}

static void pzn_packet_line(App *a, const char *line)
{
    unsigned rx,type;
    int pos=0;
    if (sscanf(line,"[pzn-info] %u %u %n",&rx,&type,&pos)!=2 ||
        rx!=1 || type>5 || !pos) return;
    gsize n=0;
    guint8 *payload=g_base64_decode(line+pos,&n);
    if (n<=255) {
        pzn_service_packet(&a->pzn_info,type,payload,n);
        pzn_display(a);
    }
    g_free(payload);
}

static GBytes *network_pzn_logo(gpointer data)
{
    App *a=data;
    return a->standard==STANDARD_DIGINICAM && a->running && !a->stopping ? a->pzn_info.jpeg : NULL;
}

/* stderr shares a pipe with decoder logs; retain partial lines across reads. */
static void record_log(App *a, const char *text, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (text[i] == '\n') {
            a->record_log_line[a->record_log_used] = 0;
            const char *line = a->record_log_line;
            if (g_str_has_prefix(line,"[pzn-info] ") && a->running && !a->stopping &&
                a->standard==STANDARD_DIGINICAM)
                pzn_packet_line(a,line);
            if (a->standard==STANDARD_AVM) avm_service_line(&a->avm_service,line);
            const char *clock_prefix="[B210 Kintex-7] Clock reference selected: ";
            if (g_str_has_prefix(line,clock_prefix)) {
                g_strchomp(a->record_log_line);
                a->iq_view.internal_reference=g_str_equal(line+strlen(clock_prefix),"internal");
            }
            if (a->standard==STANDARD_DIGINICAM && g_str_has_prefix(line,"[diginicam] ")) {
                int mode,sync,offset=0;
                unsigned good,bad,seq,aux;
                if (sscanf(line,"[diginicam] mode=%d sync=%d good=%u bad_crc=%u sequence=%u aux=%x%n",
                           &mode,&sync,&good,&bad,&seq,&aux,&offset)==6 && (unsigned)mode<PZN_MODES &&
                    (unsigned)sync<PZN_MODES && seq<16 && aux<=65535) {
                    a->pzn_detected=mode; a->pzn_sync=sync;
                    a->pzn_good=good; a->pzn_bad=bad; a->pzn_sequence=seq; a->pzn_aux=aux;
                    const char *suffix=line+offset;
                    a->pzn_mer_db=NAN;
                    if (g_str_has_prefix(suffix," mer_db=")) {
                        const char *value=suffix+8;
                        char *end;
                        double db=g_ascii_strtod(value,&end);
                        if (sync && end!=value && *end==' ') a->pzn_mer_db=db;
                        suffix=strchr(value,' ');
                        if (!suffix) suffix="";
                    }
                    a->pzn_id[0]=0;
                    if (mode && g_str_has_prefix(suffix," id=")) {
                        const char *id=suffix+4;
                        size_t n=strcspn(id,"\r\n");
                        if (n<=8 && g_utf8_validate(id,n,NULL)) {
                            memcpy(a->pzn_id,id,n);
                            a->pzn_id[n]=0;
                            g_strchomp(a->pzn_id);
                        }
                    }
                    a->pzn_time=g_get_monotonic_time();
                }
            }
            if (a->source == SOURCE_RTL_DVBT && a->running && !a->stopping) {
                unsigned lock, viterbi;
                char cnr[32], fft[5], mod[7], fec[8], gi[8];
                guint64 bytes, overflows, bitrate, cc;
                int fields=sscanf(line,"[rtl-dvbt] lock=%u cnr_db=%31s ts_bytes=%" G_GUINT64_FORMAT
                           " dvr_overflows=%" G_GUINT64_FORMAT " bps=%" G_GUINT64_FORMAT " cc=%" G_GUINT64_FORMAT
                           " viterbi=%u fft=%4s mod=%6s fec=%7s gi=%7s",
                           &lock,cnr,&bytes,&overflows,&bitrate,&cc,&viterbi,fft,mod,fec,gi);
                if (fields>=6) {
                    DecoderStatus *v=&a->decoder_view.status;
                    v->lock_valid |= DECODER_OFDM;
                    if (lock) v->locks |= DECODER_OFDM; else v->locks &= ~DECODER_OFDM;
                    v->locks &= ~DECODER_FEC;
                    v->lock_valid &= ~DECODER_FEC;
                    if (fields>=7) {
                        v->lock_valid |= DECODER_FEC;
                        if (viterbi) v->locks |= DECODER_FEC;
                    }
                    v->modulation[0]=v->fec[0]=v->guard[0]=0;
                    if (lock && fields==11) {
                        const char *constellation=strcmp(mod,"-") ? mod : "";
                        const char *carriers=strcmp(fft,"-") ? fft : "";
                        g_snprintf(v->modulation,sizeof(v->modulation),"%s%s%s",constellation,
                                   *constellation && *carriers ? " " : "",carriers);
                        for (char *c=v->modulation; *c; c++) *c=g_ascii_toupper(*c);
                        if (strcmp(fec,"-")) g_strlcpy(v->fec,fec,sizeof(v->fec));
                        if (strcmp(gi,"-")) g_strlcpy(v->guard,gi,sizeof(v->guard));
                    }
                    v->snr_db=g_ascii_strtod(cnr,NULL);
                    v->cc_errors=MIN(cc,G_MAXUINT32);
                    a->decoder_view.rtl_ts_bps=bitrate;
                    v->plp_id=-1;
                    v->mer_db=v->rms_dbfs=v->peak_dbfs=v->pilot_lock=v->cfo_hz=NAN;
                    v->packets=MIN(bytes/188,G_MAXUINT32);
                    a->rtl_dvr_overflows=overflows;
                    a->decoder_view.status_time=g_get_monotonic_time();
                }
            }
#ifdef HAVE_KNUCKER
            if (knucker_source(a) && a->running && !a->stopping) {
                g_strchomp(a->record_log_line);
                gboolean updated=a->batc_receiver ?
                    batc_parse_status(line,&a->decoder_view.status,a->knucker_fft,a->knucker_constellation) :
                    knucker_parse_status(line,&a->decoder_view.status,&a->knucker_sync_bytes);
                if (updated) a->decoder_view.status_time=g_get_monotonic_time();
            }
#endif
            if (a->running && !a->stopping && a->standard==2 && !terrestrial_ts_source(a)) {
                double offset;
                if (sscanf(line,"[bond] detected offset=%lf",&offset)==1) {
                    a->bond_detected=TRUE;a->bond_peer_offset=offset;bonding_refresh(a);
                } else if (!strcmp(line,"[bond] active")) {
                    a->bond_active=TRUE;bonding_refresh(a);
                    /* A normal centered-channel IQ filter may exclude the
                     * discovered partner. Widen it through the existing live
                     * source control once the second decoder is activated. */
                    const char *section=sources[a->source];
                    int width=(int)(2*(fabs(a->bond_peer_offset)+20000));
                    if (a->tune_fd>=0 && g_key_file_get_boolean(a->config,section,"filter_enabled",NULL) &&
                        g_key_file_get_integer(a->config,section,"filter_bandwidth",NULL)<width)
                        filter_apply(a,width,TRUE);
                }
                else if (!strcmp(line,"[bond] pair confirmed")) {a->bond_pair=TRUE;bonding_refresh(a);}
                else if (g_str_has_prefix(line,"[bond-status] ")) {
                    g_free(a->bond_json);a->bond_json=g_strdup(line+strlen("[bond-status] "));
                }
            }
            if (a->running && !a->stopping && !a->replay_eof && a->source == SOURCE_FILE &&
                g_str_has_prefix(line,"[iq-file] Scheduled playback started")) {
                a->replay_wait_until=0;
                status(a,"Playing IQ file in real time");
                power_refresh(a);
            }
            if (a->running && !a->stopping && a->source == SOURCE_RTLSDR) {
                double hz;
                if (sscanf(line, "[SDR] RTL-SDR tuner readback: %lf", &hz) == 1)
                    a->rtlsdr_readback_hz = hz;
            }
            if (a->running && !a->stopping && sdr_rx_status_parse(line,&a->sdr_status))
                a->sdr_status_time=g_get_monotonic_time();
            if (a->running && !a->stopping) {
                const char *marker="[moon] sample_utc=";
                if (moon_enabled(a) && g_str_has_prefix(line,marker)) {
                    char *end;
                    double utc=g_ascii_strtod(line+strlen(marker),&end);
                    const char *field=strstr(end," offset=");
                    if (field) {
                        double offset=g_ascii_strtod(field+8,&end);
                        if (utc>0 && end!=field+8 && isfinite(offset)) {
                            a->moon_sample_utc=utc; a->moon_applied_offset=offset;
                            a->moon_report_time=g_get_monotonic_time();
                            if (a->frequency_display) {
                                char label[64]; g_snprintf(label,sizeof(label),"%.9f MHz",(moon_center(a)+offset)/1e6);
                                gtk_label_set_text(GTK_LABEL(a->frequency_display),label);
                            }
                        }
                    }
                } else if (a->source==SOURCE_FILE && g_str_has_prefix(line,"[iq-file] sample_utc="))
                    a->moon_sample_utc=g_ascii_strtod(line+strlen("[iq-file] sample_utc="),NULL);
            }
            if (g_str_has_prefix(line, "[iq-record] ")) {
                a->recording = a->running && !a->stopping && g_str_has_prefix(line, "[iq-record] started ");
                a->record_pending = FALSE;
                status(a, line + strlen("[iq-record] "));
                record_refresh(a);
            }
            if (a->source == SOURCE_AFEDRI && a->running && !a->stopping &&
                g_str_has_prefix(line, "[AFEDRI] ")) {
                if (g_str_has_prefix(line, "[AFEDRI] Receiving IQ:")) {
                    a->afedri_receiving = TRUE;
                    power_refresh(a);
                }
                status(a, line + strlen("[AFEDRI] "));
            }
            a->record_log_used = 0;
        } else if (a->record_log_used < sizeof(a->record_log_line)-1)
            a->record_log_line[a->record_log_used++] = text[i];
    }
}

static gboolean read_log(gint fd, GIOCondition condition, gpointer data) {
    App *a = data;
    char buf[4097]; ssize_t n;
    /* Bound each callback so continuous decoder logging cannot starve Stop. */
    for (int i = 0; i < 16; ++i) {
        n = read(fd, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = 0;
            if (a->headless) fwrite(buf,1,(size_t)n,stderr);
#ifdef _WIN32
            if (!a->headless && g_getenv("LINRAD_DIAGNOSTIC_LOG")) {fwrite(buf,1,(size_t)n,stderr);fflush(stderr);}
#endif
            log_text(a, buf); record_log(a, buf, n); continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (!n || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) { close(fd); return G_SOURCE_REMOVE; }
        break;
    }
    if (condition & G_IO_NVAL) { close(fd); return G_SOURCE_REMOVE; }
    return G_SOURCE_CONTINUE;
}

static gboolean framestack_available(App *a) {
    return analog_tv(a) &&
        g_key_file_get_double(a->config,sources[a->source],"sample_rate",NULL)>10000000;
}

static void framestack_changed(GtkWidget *widget, gpointer data) {
    (void)widget;
    App *a=data;
    gboolean enabled=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->framestack_box));
    unsigned depth=a->framestack_depth ? gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->framestack_depth)) : FMATV_STACK_DEFAULT;
    VideoView *v=&a->video_view;
    g_mutex_lock(&v->mutex);
    v->framestack_enabled=enabled;
    v->stack_depth=depth;
    v->framestack_reset=TRUE;
    g_mutex_unlock(&v->mutex);
}

static void scatter_refresh(App *a) {
    if (a->gi_box) gtk_widget_set_visible(a->gi_box,a->standard==2 && a->source!=SOURCE_RTL_DVBT);
    if (a->gi_label) gtk_widget_set_visible(a->gi_label,a->standard==2 && a->source!=SOURCE_RTL_DVBT);
    if (a->t2_controls) gtk_widget_set_visible(a->t2_controls,a->standard==3);
    if (a->dvbs_controls) gtk_widget_set_visible(a->dvbs_controls,a->standard==0 && !hardware_ts_source(a));
    if (a->s2_controls) gtk_widget_set_visible(a->s2_controls,a->standard==1 && !hardware_ts_source(a));
    if (a->local_pilot_box) gtk_widget_set_visible(a->local_pilot_box,a->standard==2 && !terrestrial_ts_source(a));
    if (a->bonding_box) gtk_widget_set_visible(a->bonding_box,a->standard==2 && !terrestrial_ts_source(a));
    if (a->bonding_button) gtk_widget_set_visible(a->bonding_button,a->standard==2 && !terrestrial_ts_source(a));
    if (a->scatter_view.frame) gtk_widget_set_visible(a->scatter_view.frame, use_scatter(a));
    gboolean fmatv = analog_tv(a);
    gboolean radio=direct_audio(a);
    gboolean avm=a->standard==STANDARD_AVM;
    a->decoder_view.avm_8psk=avm && avm_8psk(a);
    if (a->iq_view.avm.frame) gtk_widget_set_visible(a->iq_view.avm.frame,avm_tuning_waterfall(a));
    if (a->avm_submode_box) {
        gtk_widget_set_visible(a->avm_submode_label,avm);
        gtk_widget_set_visible(a->avm_submode_box,avm);
    }
    if (a->decoder_view.audio_meter) gtk_widget_set_visible(a->decoder_view.audio_meter,radio);
    if (a->wbfm_meter_height)
        gtk_size_group_set_mode(a->wbfm_meter_height,radio ? GTK_SIZE_GROUP_VERTICAL : GTK_SIZE_GROUP_NONE);
    if (a->wbfm_splatter_button) {
        const char *section=sources[a->source];
        double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
        gboolean wide=wbfm_splatter_channels(section,rate,receiver_offset(a))!=0;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->wbfm_splatter_button),
            g_key_file_get_boolean(a->config,"wbfm","splatter_killer",NULL));
        gtk_widget_set_sensitive(a->wbfm_splatter_button,wide);
        gtk_widget_set_visible(a->wbfm_splatter_button,broadcast_radio(a));
    }
    if (a->fmatv_controls) {
        gtk_widget_set_visible(a->fmatv_controls,a->standard==STANDARD_FMATV);
        gtk_widget_set_sensitive(a->fmatv_controls,!a->stopping);
    }
    if (a->amatv_controls) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->amatv_detector_box),amatv_detector(a));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->amatv_norm_box),amatv_secam(a));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->amatv_sound_box),(amatv_sound_hz(a)-5500000)/500000);
        gtk_widget_set_visible(a->amatv_controls,a->standard==STANDARD_AMATV);
        gtk_widget_set_sensitive(a->amatv_controls,!a->stopping);
    }
    if (a->pzn_controls) gtk_widget_set_visible(a->pzn_controls,a->standard==STANDARD_DIGINICAM);
    if (a->wbfm_controls) gtk_widget_set_visible(a->wbfm_controls,broadcast_radio(a));
    for (unsigned i=0;i<G_N_ELEMENTS(a->wbfm_mpx_captions);i++)
        if (a->wbfm_mpx_captions[i])
            gtk_widget_set_visible(a->wbfm_mpx_captions[i],a->standard==STANDARD_WBFM);
    if (a->decoder_view.area) gtk_widget_set_visible(gtk_widget_get_parent(a->decoder_view.area),(!radio || a->standard==STANDARD_DIGINICAM) && a->source!=SOURCE_RTL_DVBT);
    if (a->iq_view.area) {
        gboolean ts_only=a->source==SOURCE_RTL_DVBT;
        a->iq_view.ts_only=ts_only;
        gtk_widget_set_size_request(a->iq_view.area,600,ts_only ? 48 : 280);
        gtk_widget_set_visible(a->iq_view.floor_controls,!ts_only);
        gtk_widget_set_visible(a->iq_view.span_controls,!ts_only);
    }
    if (a->analog_service.stack)
        gtk_stack_set_visible_child_name(GTK_STACK(a->analog_service.stack),avm ? "avm" : a->standard==STANDARD_DIGINICAM ? "diginicam" : a->standard==STANDARD_NICAM ? "nicam" : radio ? "wbfm" : fmatv ? "fmatv" : "digital");
    if (a->framestack_box) {
        gboolean available=framestack_available(a);
        if (!available) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->framestack_box),FALSE);
        gtk_widget_set_visible(a->framestack_box,fmatv);
        if (a->framestack_depth) {
            gtk_widget_set_visible(gtk_widget_get_parent(a->framestack_depth),fmatv);
            gtk_widget_set_sensitive(a->framestack_depth,available && !a->stopping);
        }
        gtk_widget_set_sensitive(a->framestack_box,available && !a->stopping);
    }
    if (a->video_frame) {
        gtk_frame_set_label(GTK_FRAME(a->video_frame), a->standard==STANDARD_AMATV ? (amatv_secam(a) ? "AM-ATV · SECAM D/K" : "AM-ATV · PAL") : fmatv ? "FM-ATV · PAL" :
            a->video_view.muted ? "Received video · Muted (M)" : "Received video");
        gtk_widget_set_visible(a->video_view.output_button,!fmatv);
        gtk_widget_set_visible(a->video_view.reset_button,!fmatv);
        gtk_widget_set_visible(a->video_view.notice,!fmatv);
        gtk_widget_set_visible(a->analog_service.caption,fmatv);
    }
    if (a->controls && a->constellation_box) {
        int rows[] = {1, 2, 4}; /* rate, FEC, constellation */
        for (unsigned i = 0; i < G_N_ELEMENTS(rows); ++i) {
            gtk_widget_set_visible(gtk_grid_get_child_at(GTK_GRID(a->controls),0,rows[i]), !avm && !fmatv && !radio && (rows[i]==1 || a->source!=SOURCE_RTL_DVBT));
        }
        gtk_widget_set_visible(a->sr_box, !avm && !radio && !fmatv && (!hardware_ts_source(a) || a->source==SOURCE_RTL_DVBT));
        gtk_widget_set_visible(a->fec_box, !avm && !radio && !fmatv && a->source!=SOURCE_RTL_DVBT);
        gtk_widget_set_visible(a->constellation_box, !avm && !radio && !fmatv && a->source!=SOURCE_RTL_DVBT);
    }
    if (a->programs.frame) gtk_widget_set_visible(a->programs.frame, a->standard<4 && !use_scatter(a));
    if (a->dab.info) {
        gboolean dab=a->standard==4;
        if (!dab) {a->dab.active=FALSE;gtk_widget_hide(a->dab.tii_dialog);}
        gtk_widget_set_visible(a->dab.image_frame,dab);
        gtk_widget_set_visible(a->dab.stations_frame,dab);gtk_widget_set_visible(a->video_frame,!dab && !radio);
        gtk_widget_set_visible(a->dab.tii_button,dab);
        gtk_widget_set_visible(a->scatter_box,!avm && !dab && !fmatv && !radio);
        for (unsigned i=0;i<G_N_ELEMENTS(a->information.buttons);++i) {
            gtk_widget_set_visible(a->information.buttons[i],!avm && !dab && !fmatv && !radio);
            if (avm || dab || fmatv || radio) gtk_widget_hide(a->information.dialogs[i]);
        }
        gtk_widget_set_visible(a->dab_previous,dab);gtk_widget_set_visible(a->dab_next,dab);
        gtk_widget_set_sensitive(a->dab_previous,!a->stopping && hardware_source(a) && (dab_free_tuning(a) || dab_channel(a)>0));
        gtk_widget_set_sensitive(a->dab_next,!a->stopping && hardware_source(a) && (dab_free_tuning(a) || dab_channel(a)+1<(int)DAB_CHANNEL_COUNT));
    }
    if (a->dab_channel_box) {
        gboolean free_frequency=dab_free_tuning(a);
        gtk_widget_set_visible(a->dab_controls,a->standard==4);
        gtk_widget_set_sensitive(a->dab_free_box,a->standard==4);
        gtk_widget_set_sensitive(a->dab_frequency_box,a->standard==4 && free_frequency);
        GtkWidget *widgets[]={a->dab_profile_box,a->dab_filter_box};
        gtk_widget_set_sensitive(a->dab_channel_box,a->standard==4 && !free_frequency);
        for (unsigned i=0;i<G_N_ELEMENTS(widgets);++i) gtk_widget_set_sensitive(widgets[i],a->standard==4);
        GtkWidget *mixer[]={a->dab_mixer_box,a->dab_if_box,a->dab_input_box,a->dab_lo_box,a->dab_lo_port_box};
        for (unsigned i=0;i<G_N_ELEMENTS(mixer);++i) gtk_widget_set_sensitive(mixer[i],a->standard==4 && a->source==2);
    }
    if (!a->scatter_box) return;
    gtk_widget_set_sensitive(a->scatter_box, a->standard<4 && !a->stopping);
    gtk_widget_set_tooltip_text(a->scatter_box, a->stopping ? "Waiting for reception to stop." :
        a->scatter ? "TSscatterFix on · click to turn off." : "TSscatterFix off · click to turn on.");
}

static void replay_countdown_refresh(App *a) {
    gint64 remaining=MAX((gint64)0,a->replay_wait_until-g_get_real_time());
    gint64 seconds=(remaining+G_USEC_PER_SEC-1)/G_USEC_PER_SEC;
    char label[64];
    g_snprintf(label,sizeof(label),"Cancel · %" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT,
               seconds/60,seconds%60);
    if (strcmp(gtk_label_get_text(GTK_LABEL(a->power_label)),label))
        gtk_label_set_text(GTK_LABEL(a->power_label),label);
}

static void power_refresh(App *a) {
    scatter_refresh(a);
    record_refresh(a);
    if (a->reception_button) gtk_widget_set_sensitive(a->reception_button,a->running && !a->stopping);
    if (!a->power_button) return;
    GtkStyleContext *style = gtk_widget_get_style_context(a->power_button);
    const char *states[] = {"receiver-off", "receiver-running", "receiver-stopping", "receiver-error", "receiver-waiting"};
    int state = a->stopping ? 2 : a->running ? 1 : a->exit_code ? 3 : 0;
    gboolean connecting = a->source == SOURCE_AFEDRI && a->running && !a->stopping && !a->afedri_receiving;
    gboolean waiting = a->replay_wait_until != 0;
    const char *current=states[waiting ? 4 : connecting ? 2 : state];
    GtkStyleContext *bar=a->hdmi_power ? gtk_widget_get_style_context(a->hdmi_power) : NULL;
    for (unsigned i=0;i<G_N_ELEMENTS(states);++i) {
        gtk_style_context_remove_class(style,states[i]);
        if (bar) gtk_style_context_remove_class(bar,states[i]);
    }
    gtk_style_context_add_class(style,current);
    if (bar) {
        const char *sdr_status[]={"SDR stopped","SDR running","Stopping SDR…","SDR error"};
        const char *file_status[]={"Playback stopped","Playing file","Stopping playback…","Playback error"};
        gtk_style_context_add_class(bar,current);
        gtk_label_set_text(GTK_LABEL(a->hdmi_power),waiting ? "Waiting for scheduled playback" :
            connecting ? "Connecting to Afedri…" : a->source==SOURCE_FILE ? file_status[state] : sdr_status[state]);
    }
    const char *labels[] = {"Start SDR", "Stop SDR · running", "Stopping SDR…", "Start SDR · error"};
    const char *file_labels[] = {"Play file", "Stop file", "Stopping playback…", "Play file · error"};
    const char *tips[] = {"Receiver off. Click to start.",
        "Receiver pipeline running. Click to stop.",
        "Stopping the receiver pipeline. Please wait…",
        "Reception stopped due to an error. Check the status and log; click to restart."};
    if (waiting) replay_countdown_refresh(a);
    else gtk_label_set_text(GTK_LABEL(a->power_label), connecting ? "Stop SDR · connecting Afedri…" : a->source==SOURCE_FILE ? file_labels[state] : labels[state]);
    const char *problem=a->running ? NULL : pipeline_problem(a);
    gtk_widget_set_tooltip_text(a->power_button, problem ? problem : waiting ? "Waiting for scheduled IQ playback. Click to cancel." : connecting ? "Waiting for confirmed Afedri IQ reception. Click to stop." : tips[state]);
    gtk_widget_set_sensitive(a->power_button, !a->stopping && !problem);
}

static void presets_refresh(App *a);
static void preset_apply(App *a, int index);
static void start_pipeline(App *a);
static void tuning_refresh(App *a);
static void finish_if_stopped(App *a) {
    if (!a->stopping || a->kill_timer) return;
    for (int i = 0; i < a->stage_count; ++i) if (a->stages[i].pid) return;
    if (!scatter_backend_done(a->scatter_backend)) return;
    scatter_backend_destroy(a->scatter_backend); a->scatter_backend = NULL;
    dsmcc_messages_reset(&a->messages);
    if (a->video_view.active) video_view_stop(&a->video_view);
    if (a->tune_fd >= 0) { close(a->tune_fd); a->tune_fd = -1; }
    a->running = a->stopping = FALSE;
    if (moon_enabled(a)) tuning_refresh(a);
    a->bond_detected=a->bond_active=a->bond_pair=FALSE;bonding_refresh(a);
    if (a->bond_control) {g_unlink(a->bond_control);g_clear_pointer(&a->bond_control,g_free);}
    a->recording = a->record_pending = FALSE;
    if (!a->exit_code) status(a, a->replay_eof ? "IQ file playback complete" : "Stopped");
    if (a->controls) {
        gtk_widget_set_sensitive(a->controls, TRUE);
        gtk_widget_set_sensitive(a->hardware, TRUE);
        gtk_widget_set_sensitive(a->renderer_panel, TRUE);
        gtk_widget_set_sensitive(a->frequency_box, a->standard!=4 && (hardware_source(a) || hardware_ts_source(a)));
    }
    if (a->wbfm_splatter_control) { g_unlink(a->wbfm_splatter_control); g_clear_pointer(&a->wbfm_splatter_control,g_free); }
    if (a->wbfm_detector_control) { g_unlink(a->wbfm_detector_control); g_clear_pointer(&a->wbfm_detector_control,g_free); }
    if (a->wbfm_mute) { g_unlink(a->wbfm_mute); g_clear_pointer(&a->wbfm_mute,g_free); }
    if (a->fmatv_control) { g_unlink(a->fmatv_control); g_clear_pointer(&a->fmatv_control,g_free); }
    if (a->pending_preset && !a->closing) {
        int index=a->pending_preset; a->pending_preset=0; preset_apply(a,index);
    }
    power_refresh(a);
    if (a->headless) g_main_loop_quit(a->loop);
    else if (a->closing) gtk_main_quit();
}

static gboolean force_stop(gpointer data) {
    App *a = data;
    for (int i = 0; i < a->stage_count; ++i) {
        if (a->stages[i].group != 0) process_stop(a->stages[i].group, TRUE, TRUE);
        a->stages[i].group = 0;
    }
    a->kill_timer = 0;
    if (!scatter_backend_done(a->scatter_backend)) {
        a->kill_timer = g_timeout_add(50, force_stop, a);
        return G_SOURCE_REMOVE;
    }
    finish_if_stopped(a); return G_SOURCE_REMOVE;
}

static void stop_pipeline(App *a) {
    if (!a->running || a->stopping) return;
    a->replay_wait_until=0;
    a->stopping = TRUE;bonding_refresh(a);
    pzn_clear(a);
    if (a->standard==4) dab_view_tick(&a->dab,FALSE);
    usb_receiver_source(a->usb_receiver,a->iq_view.center,a->iq_view.rate,FALSE);
    ts_info_view_reset(&a->information);
    program_view_update(&a->programs, &(TsInfoSnapshot){0}, 0, FALSE);
    scatter_backend_stop(a->scatter_backend);
    if (a->video_view.active) video_view_stop(&a->video_view);
    scatter_view_reset(&a->scatter_view);
    decoder_view_stop(&a->decoder_view);
    decoder_view_tick(&a->decoder_view, FALSE, standards[a->standard]);
    if (a->drain_timer) { g_source_remove(a->drain_timer); a->drain_timer=0; }
    if (a->tune_fd >= 0) { close(a->tune_fd); a->tune_fd = -1; }
    if (!a->exit_code) status(a, "Stopping pipeline...");
    power_refresh(a);
    for (int i = 0; i < a->stage_count; ++i)
        if (a->stages[i].group != 0) process_stop(a->stages[i].group, TRUE, FALSE);
    a->kill_timer = g_timeout_add(1500, force_stop, a);
}

static gboolean replay_drained(gpointer data) {
    App *a=data; a->drain_timer=0;
    if (a->stages[1].pid) {
        a->exit_code=1; status(a,"Decoder did not stop after the end of the IQ file");
    }
    stop_pipeline(a); return G_SOURCE_REMOVE;
}

static void child_exit(GPid pid, gint result, gpointer data) {
    App *a = data;
    for (int i = 0; i < a->stage_count; ++i) if (a->stages[i].pid == pid) {
        a->stages[i].pid = 0;
#ifdef _WIN32
        a->stages[i].group = 0;
#endif
        if (!a->stopping && a->source==SOURCE_FILE && WIFEXITED(result) && WEXITSTATUS(result)==0) {
            /* Let the decoder drain its input before terminating a player that
             * keeps its window open at EOF. Source/decoder callbacks can arrive
             * in either order. A nonzero exit is still an error. */
            if (i<2 && !a->replay_eof) {
                a->replay_eof=TRUE;
                a->replay_wait_until=0;
                power_refresh(a);
                status(a,"End of IQ file; finishing decoder and player…");
            }
            if (a->tune_fd>=0 && !a->stages[0].pid) { close(a->tune_fd); a->tune_fd=-1; }
            if (a->replay_eof) {
                if (a->drain_timer) g_source_remove(a->drain_timer);
                a->drain_timer=g_timeout_add(a->stages[1].pid ? (a->standard==2 && a->sr==40000 ? 30000 : 10000) : 1500,replay_drained,a);
                gboolean alive=FALSE;
                for (int j=0; j<a->stage_count; ++j) if (a->stages[j].pid) alive=TRUE;
                if (!alive && !internal_player(a) && !analog_tv(a)) stop_pipeline(a);
            } else stop_pipeline(a);
            break;
        }
        if (!a->stopping) {
#ifdef _WIN32
            const char *reason=(guint32)result==0xc0000005u ? "memory access violation" :
                (guint32)result==0xc0000135u ? "required DLL missing" :
                (guint32)result==0xc0000139u ? "DLL entry point missing / incompatible DLL" :
                (guint32)result==0xc000007bu ? "invalid DLL format (32/64-bit mismatch)" :
                (guint32)result==0xc00000fdu ? "stack overflow" :
                (guint32)result==0xc000001du ? "unsupported CPU instruction" : "see receiver log";
            char *message=g_strdup_printf("%s stopped: %d (0x%08X; %s).", (char *)a->stages[i].args->pdata[0], result, (guint32)result, reason);
            log_text(a,message);log_text(a,"\n");
#else
            char *message = g_strdup_printf("%s stopped (%s %d); stopping the entire pipeline.",
                (char *)a->stages[i].args->pdata[0], WIFEXITED(result) ? "exit code" : "signal",
                WIFEXITED(result) ? WEXITSTATUS(result) : WTERMSIG(result));
#endif
            a->exit_code = 1; status(a, message); g_free(message); stop_pipeline(a);
        }
        break;
    }
    g_spawn_close_pid(pid); finish_if_stopped(a);
}

static void child_setup(gpointer unused) {
    (void)unused;
    /* Each process group includes decoder/player descendants. */
    if (setsid() < 0) _exit(126);
    signal(SIGPIPE, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGTERM, SIG_DFL);
}

static void start_pipeline(App *a) {
    if (a->running) return;
    gint64 replay_start=0;
    if (a->source==SOURCE_FILE && g_key_file_get_boolean(a->config,"file","start_next_minute",NULL)) {
        const gint64 minute=60 * G_USEC_PER_SEC;
        replay_start=(g_get_real_time()/minute+1)*minute;
    }
    const char *problem=pipeline_problem(a);
    if (problem) { a->exit_code=1; status(a,problem); return; }
    a->record_log_used = 0;
    a->iq_view.internal_reference=FALSE;
    avm_service_reset(&a->avm_service);
    pzn_clear(a);
    a->afedri_receiving = FALSE;
    a->bond_detected=a->bond_active=a->bond_pair=FALSE;
    g_clear_pointer(&a->bond_json,g_free);bonding_refresh(a);
    if (a->bond_control) {g_unlink(a->bond_control);g_clear_pointer(&a->bond_control,g_free);}
    if (!terrestrial_ts_source(a) && a->standard==2 && a->sr==40000) {
        int fd=g_file_open_tmp("linrad-bond-XXXXXX",&a->bond_control,NULL);
        if (fd<0) {status(a,"Cannot create bonding control path");a->exit_code=1;return;}
        close(fd);g_unlink(a->bond_control);
    }
    build_pipeline(a); a->exit_code = 0;
    if (wbfm_live_tuning(a)) {
        char *ack=g_build_filename(a->dab.directory,"tuned",NULL);
        int failed=g_unlink(ack)<0 && errno!=ENOENT;
        g_free(ack);
        if (failed) { a->exit_code=1; status(a,"Cannot clear WBFM tuning acknowledgement"); return; }
    }
    if (a->standard==4) {dab_view_reset(&a->dab);dab_view_mute(&a->dab,a->video_view.muted);}
    if (internal_player(a) && a->renderer == RENDER_EMBEDDED && !a->video_view.area) {
        a->exit_code = 1;
        status(a, "Embedded playback requires the GUI; use --renderer udp for headless UDP output.");
        return;
    }
    a->replay_eof=FALSE;
    double first_sample_utc=0;
    if (a->source==SOURCE_FILE) {
        char *path=setting(a,"file","path"), *fmt=setting(a,"file","input_format");
        char *resolved=g_canonicalize_filename(path,a->directory);
        GError *error=NULL; guint64 samples;
        gboolean valid=*path && iq_file_validate(resolved,fmt,integer_setting(a,"file","header_bytes",0,100000000),&samples,&error);
        if (valid) {
            gboolean tracking=moon_enabled(a);
            IQFileInfo info;
            if (iq_file_read_info(resolved,&info,tracking ? &error : NULL)) {
                first_sample_utc=info.capture_utc_us/1e6;
                iq_file_info_clear(&info);
            }
            if (tracking && !first_sample_utc) {
                valid=FALSE;
                if (!error) g_set_error_literal(&error,G_OPTION_ERROR,G_OPTION_ERROR_BAD_VALUE,
                    "Replay correction needs sample UTC. Turn off full Doppler to view predictions for current UTC.");
            }
        }
        g_free(path); g_free(fmt); g_free(resolved);
        if (!valid) { a->exit_code=1; status(a,error ? error->message : "Select an IQ file in Input first"); g_clear_error(&error); return; }
    }
    if (replay_start) {
        GPtrArray *args=a->stages[0].args;
        g_ptr_array_insert(args,args->len-1,g_strdup("--start-at-us"));
        g_ptr_array_insert(args,args->len-1,g_strdup_printf("%" G_GINT64_FORMAT,replay_start));
    }
    a->iq_view.rows = 0; a->iq_view.last_frame = 0;
    signal_meter_reset(&a->iq_view.meter);
    for (int i = 0; i < a->stage_count; ++i) {
        char *program = a->stages[i].args->pdata[0], *found = g_find_program_in_path(program);
        if (!found) {
            char *message = g_strdup_printf(i==0 && a->batc_receiver ? "Cannot run %s. Download CombiTunerExpress from BATC, make it executable and check the path in Input." : "Program not found or not executable: %s", program);
            status(a, message); g_free(message); a->exit_code = 1; return;
        }
        g_free(found);
    }
    int dab_pipe[2]={-1,-1};
    int pipes[2][2]={{-1,-1},{-1,-1}}, scatter_pipe[2] = {-1, -1}, log_pipe[2] = {-1, -1}, tune_pipe[2] = {-1, -1}, made = 0, nullfd = -1, output_fd = -1;
    if (ts_playback(a) && a->renderer == RENDER_FILE) {
        char *path = setting(a, "renderer", "output_file");
        char *resolved = g_canonicalize_filename(path, a->directory);
        output_fd = open(resolved, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (output_fd < 0) {
            char *message = g_strdup_printf("Cannot create MPEG-TS file: %s: %s. Choose a new filename.", resolved, g_strerror(errno));
            status(a, message); g_free(message); g_free(path); g_free(resolved); a->exit_code = 1; return;
        }
        g_free(path); g_free(resolved);
    }
    a->tune_fd = -1;
    if (a->window && !terrestrial_ts_source(a)) {
        if (!g_unix_open_pipe(tune_pipe, FD_CLOEXEC, NULL)) goto pipe_error;
        if (!g_unix_set_fd_nonblocking(tune_pipe[1], TRUE, NULL)) goto pipe_error;
    }
    for (; made < (avm_monitor_only(a) || a->standard == 4 || direct_audio(a) || (ts_playback(a) && a->renderer == RENDER_FILE) ? 1 : 2); ++made)
        if (!(hardware_ts_source(a) && made==0) && !g_unix_open_pipe(pipes[made], FD_CLOEXEC, NULL)) goto pipe_error;
    if (!g_unix_open_pipe(scatter_pipe, FD_CLOEXEC, NULL)) goto pipe_error;
    nullfd = open("/dev/null", O_RDWR | O_CLOEXEC);
    if (nullfd < 0) goto pipe_error;
    if (a->standard==4) {
        if (!g_unix_open_pipe(dab_pipe,FD_CLOEXEC,NULL)) goto pipe_error;
        if (!g_unix_set_fd_nonblocking(dab_pipe[0],TRUE,NULL)) goto pipe_error;
    }
    if (!a->headless || a->status_http) {
#ifdef HAVE_KNUCKER
        if (a->batc_receiver) {
            /* CombiTunerExpress uses stdout for status. A terminal keeps its
             * reports line-buffered with either an armhf or arm64 host libc. */
            if (openpty(&log_pipe[0],&log_pipe[1],NULL,NULL,NULL)<0) goto pipe_error;
            if (fcntl(log_pipe[0],F_SETFD,FD_CLOEXEC)<0 || fcntl(log_pipe[1],F_SETFD,FD_CLOEXEC)<0) goto pipe_error;
        } else
#endif
        if (!g_unix_open_pipe(log_pipe, FD_CLOEXEC, NULL)) goto pipe_error;
        if (!g_unix_set_fd_nonblocking(log_pipe[0], TRUE, NULL)) goto pipe_error;
    }
    if (broadcast_radio(a) && a->window) {
        GError *error=NULL;
        int detector_fd=g_file_open_tmp("linrad-wbfm-detector-XXXXXX",&a->wbfm_detector_control,&error);
        if (detector_fd<0) {
            status(a,error->message); g_error_free(error); a->exit_code=1; goto pipe_error;
        }
        close(detector_fd);
        int fd=g_file_open_tmp("linrad-splatter-XXXXXX",&a->wbfm_splatter_control,&error);
        if (fd>=0) close(fd);
        gboolean enabled=g_key_file_get_boolean(a->config,"wbfm","splatter_killer",NULL);
        if (fd<0 || !g_file_set_contents(a->wbfm_splatter_control,enabled ? "1" : "0",1,&error)) {
            status(a,error->message); g_error_free(error); a->exit_code=1; goto pipe_error;
        }
    }
    if ((direct_audio(a) || analog_tv(a)) && a->window) {
        GError *error=NULL;
        int fd=g_file_open_tmp("linrad-mute-XXXXXX",&a->wbfm_mute,&error);
        if (fd>=0) close(fd);
        if (fd<0 || !g_file_set_contents(a->wbfm_mute,a->video_view.muted ? "1" : "0",1,&error)) {
            status(a,error->message); g_error_free(error); a->exit_code=1; goto pipe_error;
        }
    }
    if (analog_tv(a)) {
        GError *error=NULL;
        if (a->window) {
            int fd=g_file_open_tmp("linrad-fmatv-XXXXXX",&a->fmatv_control,&error);
            if (fd<0) { status(a,error->message); g_clear_error(&error); a->exit_code=1; goto pipe_error; }
            close(fd);
        }
        if (!fmatv_view_start(&a->video_view,pipes[1][0],&error)) {
            status(a,error->message); g_clear_error(&error); a->exit_code=1; goto pipe_error;
        }
    } else if (internal_player(a)) {
        char *url = NULL, *destination = NULL;
        if (udp_output(a)) {
            char *host = setting(a, "renderer", "udp_host");
            destination = g_strdup_printf("%s:%d", host, integer_setting(a, "renderer", "udp_port", 1, 65535));
            g_free(host);
        }
        GError *error = NULL;
        gboolean started = video_view_start(&a->video_view, pipes[1][0], url, destination,
                                             a->renderer == RENDER_EMBEDDED, &error);
        g_free(url); g_free(destination);
        if (!started) {
            status(a, error->message); g_clear_error(&error);
            a->exit_code = 1; goto pipe_error;
        }
    }
    if (a->standard < 4) {
        /* Keep the TS relay available so recovery can be toggled live. */
        GError *error = NULL;
        scatter_view_reset(&a->scatter_view);
        DsmccOutput *dsmcc = NULL;
        if (g_key_file_get_boolean(a->config, "renderer", "dsmcc_enabled", NULL)) {
            char *host = setting(a, "renderer", "dsmcc_host");
            dsmcc = dsmcc_output_open(host, integer_setting(a, "renderer", "dsmcc_port", 1, 65535), &error);
            g_free(host);
            if (!dsmcc) {
                status(a, error->message); g_clear_error(&error);
                a->exit_code = 1; goto pipe_error;
            }
        }
        if (!dsmcc) dsmcc=dsmcc_output_monitor();
        dsmcc_output_set_messages(dsmcc,&a->messages);
        a->scatter_backend = scatter_backend_start(scatter_pipe[0],
            output_fd >= 0 ? output_fd : pipes[1][1], a->scatter, dsmcc, &error);
        if (!a->scatter_backend) {
            status(a, error->message); g_clear_error(&error);
            a->exit_code = 1; goto pipe_error;
        }
    }
    if (!terrestrial_ts_source(a) && (a->window || a->status_http) && !decoder_view_start(&a->decoder_view))
        log_text(a, "Decoder telemetry unavailable; reception continues.\n");
    a->rtl_dvr_overflows = 0;
    a->knucker_sync_bytes = 0;
    a->knucker_fft[0]=a->knucker_constellation[0]=0;
    a->rtlsdr_readback_hz = 0;
    a->sdr_status=(SdrRxStatus){0};a->sdr_status_time=0;a->record_log_used=0;
    a->moon_sample_utc=first_sample_utc; a->moon_report_time=0;
    if (moon_enabled(a)) {
        char *rx=setting(a,"logging","my_locator");
        g_strlcpy(a->moon_rx,rx,sizeof(a->moon_rx)); g_free(rx);
    }
    a->running = TRUE;
    if (moon_enabled(a)) tuning_refresh(a);
    if (a->controls) {
        gtk_widget_set_sensitive(a->controls, FALSE);
        gtk_widget_set_sensitive(a->hardware, FALSE);
        gtk_widget_set_sensitive(a->renderer_panel, FALSE);
        gtk_widget_set_sensitive(a->frequency_box, FALSE);
    }
    /* Launch consumers first. GLib closes unused pipe descriptors in children. */
    for (int i = a->stage_count - 1; i >= 0; --i) {
        int in = i == 0 ? nullfd : pipes[i - 1][0];
        if (i == 0 && tune_pipe[0] >= 0) in = tune_pipe[0];
        int out = i == 1 && a->standard==4 ? nullfd : i == 1 && output_fd >= 0 ? output_fd : i < 2 ? pipes[i][1] : nullfd;
        if (i == 1 && a->standard==STANDARD_AVM)
            out = avm_monitor_only(a) ? nullfd : output_fd>=0 ? output_fd : pipes[1][1];
        else if (i == 1) out = direct_audio(a) ? nullfd : analog_tv(a) ? pipes[1][1] : a->standard==4 ? dab_pipe[1] : scatter_pipe[1];
        if (hardware_ts_source(a)) {
            in = i == 0 ? (tune_pipe[0]>=0 ? tune_pipe[0] : nullfd) : pipes[1][0];
            out = i == 0 ? scatter_pipe[1] : nullfd;
            if (i==0 && a->batc_receiver) {
                in=scatter_pipe[1];
                out=log_pipe[1]>=0 ? log_pipe[1] : STDERR_FILENO;
            }
        }
        GError *error = NULL; Stage *s = &a->stages[i];
        char **env = g_get_environ();
        env = g_environ_unsetenv(env, "LINRAD_IQ_MONITOR_PORT");
        env = g_environ_unsetenv(env, "LINRAD_AVM_SPECTRUM_PORT");
        if (i==1 && avm_tuning_waterfall(a) && a->window && a->iq_view.port) {
            char port[16]; g_snprintf(port,sizeof(port),"%d",a->iq_view.port);
            env=g_environ_setenv(env,"LINRAD_AVM_SPECTRUM_PORT",port,TRUE);
        }
        env = g_environ_unsetenv(env, "LINRAD_DECODER_MONITOR_PORT");
        env = g_environ_unsetenv(env,"LINRAD_MT_TUNE_PIPE");
        env = g_environ_unsetenv(env,"LINRAD_MT_SCAN_PORT");
        env = g_environ_unsetenv(env,"LINRAD_MT_SCAN_ON");
        if (i==0 && a->source==SOURCE_MT_EXPRESS && a->iq_view.port && a->decoder_view.port) {
            char port[16]; g_snprintf(port,sizeof(port),"%d",a->iq_view.port);
            env=g_environ_setenv(env,"LINRAD_MT_SCAN_PORT",port,TRUE);
            if (mt_setting(a,"scan")) env=g_environ_setenv(env,"LINRAD_MT_SCAN_ON","1",TRUE);
        }
        if (i==0 && a->source==SOURCE_MT_EXPRESS && tune_pipe[0]>=0)
            env=g_environ_setenv(env,"LINRAD_MT_TUNE_PIPE","1",TRUE);
        env = g_environ_unsetenv(env, "LINRAD_USB_TAP");
        env = g_environ_unsetenv(env,"LINRAD_RTP_OUT");
        if (i==1 && (direct_audio(a) || a->standard==4) &&
            g_key_file_get_boolean(a->config,"renderer","rtp_enabled",NULL)) {
            char *host=setting(a,"renderer","rtp_host");
            char *endpoint=g_strdup_printf("%s:%d",host,integer_setting(a,"renderer","rtp_port",1,65535));
            env=g_environ_setenv(env,"LINRAD_RTP_OUT",endpoint,TRUE);
            g_free(endpoint);
            g_free(host);
        }
        env = g_environ_unsetenv(env,"LINRAD_UECP_OUT");
        if (i==1 && direct_audio(a) && g_key_file_get_boolean(a->config,"renderer","uecp_enabled",NULL)) {
            char *host=setting(a,"renderer","uecp_host");
            char *endpoint=g_strdup_printf("%s:%d",host,integer_setting(a,"renderer","uecp_port",1,65535));
            env=g_environ_setenv(env,"LINRAD_UECP_OUT",endpoint,TRUE);
            g_free(endpoint);
            g_free(host);
        }
        env = g_environ_unsetenv(env,"LINRAD_WBFM_SPLATTER");
        if (i==0 && broadcast_radio(a)) {
            if (a->wbfm_splatter_control)
                env=g_environ_setenv(env,"LINRAD_WBFM_SPLATTER",a->wbfm_splatter_control,TRUE);
            else if (g_key_file_get_boolean(a->config,"wbfm","splatter_killer",NULL))
                env=g_environ_setenv(env,"LINRAD_WBFM_SPLATTER","1",TRUE);
        }
        env = g_environ_unsetenv(env,"LINRAD_WBFM_DETECTOR");
        if (i==1 && a->wbfm_detector_control)
            env=g_environ_setenv(env,"LINRAD_WBFM_DETECTOR",a->wbfm_detector_control,TRUE);
        env = g_environ_unsetenv(env,"LINRAD_WBFM_MUTE");
        env = g_environ_unsetenv(env,"LINRAD_NICAM_MUTE");
        env = g_environ_unsetenv(env,"LINRAD_AMATV_MUTE");
        env = g_environ_unsetenv(env,"LINRAD_FMATV_MUTE");
        if (i==1 && a->wbfm_mute) env=g_environ_setenv(env,
            a->standard==STANDARD_FMATV ? "LINRAD_FMATV_MUTE" :
            a->standard==STANDARD_AMATV ? "LINRAD_AMATV_MUTE" : (a->standard==STANDARD_NICAM || a->standard==STANDARD_DIGINICAM) ? "LINRAD_NICAM_MUTE" : "LINRAD_WBFM_MUTE",a->wbfm_mute,TRUE);
        env = g_environ_unsetenv(env, "LINRAD_FMATV_CONTROL");
        env = g_environ_unsetenv(env,"LINRAD_AMATV_CONTROL");
        if (i==1 && a->fmatv_control) env=g_environ_setenv(env,a->standard==STANDARD_AMATV ? "LINRAD_AMATV_CONTROL" : "LINRAD_FMATV_CONTROL",a->fmatv_control,TRUE);
        env = g_environ_unsetenv(env, "LINRAD_BOND_CONTROL");
        if (i==1 && a->bond_control) env=g_environ_setenv(env,"LINRAD_BOND_CONTROL",a->bond_control,TRUE);
        if (!hardware_ts_source(a) && i == 0 && a->usb_receiver)
            env = g_environ_setenv(env,"LINRAD_USB_TAP",usb_receiver_tap_path(a->usb_receiver),TRUE);
        if (!terrestrial_ts_source(a) && i == (a->source==SOURCE_MT_EXPRESS ? 0 : 1) && a->decoder_view.port) {
            char port[16]; g_snprintf(port, sizeof(port), "%d", a->decoder_view.port);
            env = g_environ_setenv(env, "LINRAD_DECODER_MONITOR_PORT", port, TRUE);
        }
        if (!hardware_ts_source(a) && i == 0 && a->window && a->iq_view.port) {
            char port[16]; g_snprintf(port, sizeof(port), "%d", a->iq_view.port);
            env = g_environ_setenv(env, "LINRAD_IQ_MONITOR_PORT", port, TRUE);
        }
        gboolean spawned = g_spawn_async_with_fds(a->directory, (char **)s->args->pdata, env,
                G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD, child_setup, NULL,
                &s->pid, in, out, log_pipe[1]>=0 ? log_pipe[1] : STDERR_FILENO, &error);
        g_strfreev(env);
        if (!spawned) {
            a->exit_code = 1; status(a, error->message); g_clear_error(&error); stop_pipeline(a); break;
        }
        s->group = s->pid; g_child_watch_add(s->pid, child_exit, a);
    }
    for (int i = 0; i < made; ++i) if (pipes[i][0]>=0) { close(pipes[i][0]); close(pipes[i][1]); }
    close(nullfd);
    if (scatter_pipe[0] >= 0) { close(scatter_pipe[0]); close(scatter_pipe[1]); }
    if (output_fd >= 0) close(output_fd);
    if (tune_pipe[0] >= 0) close(tune_pipe[0]);
    if (a->stopping) { if (tune_pipe[1] >= 0) close(tune_pipe[1]); }
    else a->tune_fd = tune_pipe[1];
    if (dab_pipe[1]>=0) close(dab_pipe[1]);
    if (dab_pipe[0]>=0) dab_view_watch(&a->dab,dab_pipe[0]);
    if (log_pipe[1] >= 0) close(log_pipe[1]);
    if (log_pipe[0] >= 0) g_unix_fd_add(log_pipe[0], G_IO_IN | G_IO_HUP | G_IO_ERR, read_log, a);
    if (!a->stopping && replay_start) {
        a->replay_wait_until=replay_start;
        GDateTime *target=g_date_time_new_from_unix_local(replay_start/G_USEC_PER_SEC);
        char *message=g_date_time_format(target,"Waiting to play IQ file at %H:%M:%S");
        status(a,message);
        g_free(message); g_date_time_unref(target);
    } else if (!a->stopping) status(a, a->source==SOURCE_MT_EXPRESS ? "MT Express · acquiring satellite signal" : a->source==SOURCE_RTL_DVBT ? "RTL2832 · acquiring DVB-T" : knucker_source(a) ? "Knucker running · acquiring DVB-T" : a->source==SOURCE_FILE ? "Playing IQ file in real time" : "Pipeline running - waiting for/receiving IQ");
    return;
pipe_error:
    if (a->wbfm_splatter_control) { g_unlink(a->wbfm_splatter_control); g_clear_pointer(&a->wbfm_splatter_control,g_free); }
    if (a->wbfm_detector_control) { g_unlink(a->wbfm_detector_control); g_clear_pointer(&a->wbfm_detector_control,g_free); }
    if (a->wbfm_mute) { g_unlink(a->wbfm_mute); g_clear_pointer(&a->wbfm_mute,g_free); }
    if (a->fmatv_control) { g_unlink(a->fmatv_control); g_clear_pointer(&a->fmatv_control,g_free); }
    if (dab_pipe[0]>=0) close(dab_pipe[0]);
    if (dab_pipe[1]>=0) close(dab_pipe[1]);
    if (scatter_pipe[0] >= 0) { close(scatter_pipe[0]); close(scatter_pipe[1]); }
    if (a->video_view.active) video_view_stop(&a->video_view);
    if (output_fd >= 0) close(output_fd);
    if (tune_pipe[0] >= 0) close(tune_pipe[0]);
    if (tune_pipe[1] >= 0) close(tune_pipe[1]);
    for (int i = 0; i < made; ++i) if (pipes[i][0]>=0) { close(pipes[i][0]); close(pipes[i][1]); }
    if (nullfd >= 0) close(nullfd);
    if (log_pipe[0] >= 0) { close(log_pipe[0]); close(log_pipe[1]); }
    if (!a->exit_code) status(a, "Cannot open pipeline pipes");
    a->exit_code = 1;
}

static void refresh_summaries(App *a) {
    if (!a->mode_summary) return;
    char *text = a->standard==STANDARD_AVM ? g_strdup_printf("AVM · %s%s · LDPC",avm_profiles[a->avm_profile],avm_8psk(a) ? "" : " · QPSK") : a->standard==STANDARD_DIGINICAM ? g_strdup_printf("digiNICAM · %s",pzn_labels[a->pzn_selection]) : a->standard==STANDARD_NICAM ? g_strdup("NICAM-728 · DQPSK · 364 ksym/s") : broadcast_radio(a) ? g_strdup_printf("%s · FM broadcast radio",standards[a->standard]) : analog_tv(a) ? g_strdup(standards[a->standard]) : a->source==SOURCE_MT_EXPRESS ? g_strdup_printf("%s · %d sym/s · %s",standards[a->standard],a->sr,
        (a->standard ? mt_s2_codes : mt_s1_codes)[mt_code_index(a)]) :
        g_strdup_printf("%s · %s %d%s · FEC %s",
        standards[a->standard], a->standard >= 2 ? "BW" : "Symb/s", a->sr,
        a->standard >= 2 ? " Hz" : "", a->source==SOURCE_RTL_DVBT ? "in Input" : (a->standard >= 3 || hardware_ts_source(a)) ? "auto" : fecs[a->fec]);
    gtk_label_set_text(GTK_LABEL(a->mode_summary), text); g_free(text);
    scatter_refresh(a);
}

static void refresh_preview(App *a) {
    const char *problem=pipeline_problem(a);
    power_refresh(a);
    if (a->sr_box) gtk_widget_queue_draw(a->sr_box);
    if (problem) {
        clear_stages(a);
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->preview)),problem,-1);
        status(a,problem); refresh_summaries(a); return;
    }
    build_pipeline(a); char *text = describe(a);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->preview)), text, -1); g_free(text);
    refresh_summaries(a);
}

static void tuning_changed(GtkWidget *widget, gpointer data);

static void tuning_refresh(App *a) {
    if (!a->frequency_display) return;
    gtk_widget_set_sensitive(a->frequency_button, (hardware_source(a) || a->source==SOURCE_MT_EXPRESS) && !a->stopping && !(a->running && moon_enabled(a)));
    gtk_widget_set_sensitive(a->gain_display, hardware_source(a));
    if (hardware_source(a)) {
        char *gain=g_strdup_printf(a->source == SOURCE_AIRSPYR2 ? "Gain setting %.0f" : a->source == SOURCE_AIRSPYHF ? "Gain: automatic (VHF)" : rx_rsp(sources[a->source]) ? "IF reduction %.0f dB" : a->source == SOURCE_FCDPP ? "IF gain %.0f dB" : a->source == SOURCE_RTLSDR ? "Gain %.1f dB" : "Gain %.0f dB",g_key_file_get_double(a->config,sources[a->source],"gain",NULL));
        if (a->source == 1) {
            HackrfGain g=hackrf_gain(g_key_file_get_double(a->config,"hackrf","gain",NULL));
            g_free(gain); gain=g_strdup_printf("LNA %d / VGA %d dB",g.lna,g.vga);
        }
        gtk_label_set_text(GTK_LABEL(a->gain_display),gain); g_free(gain);
    } else gtk_label_set_text(GTK_LABEL(a->gain_display),"Gain —");
    gtk_widget_set_sensitive(a->converter_ranges_button,hardware_source(a));
    gtk_widget_set_sensitive(a->offset_box, a->standard!=4 && hardware_source(a) && !converter_ranges_active(a));
    gtk_widget_hide(a->shift_warning);
    gboolean show_shift=shift_section(a)!=NULL;
    gtk_widget_set_visible(a->shift_label,show_shift);
    gtk_widget_set_visible(a->receiver_offset_box,show_shift);
    gtk_widget_set_sensitive(a->receiver_offset_box,show_shift);
    gtk_widget_set_sensitive(a->step_box, (a->standard!=4 || dab_free_tuning(a)) && hardware_source(a));
    double rx_offset=receiver_offset(a);
    a->iq_view.receiver_offset=rx_offset;
    g_signal_handlers_block_by_func(a->receiver_offset_box, tuning_changed, a);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),isfinite(rx_offset) ? rx_offset/1000.0 : 0);
    g_signal_handlers_unblock_by_func(a->receiver_offset_box, tuning_changed, a);
    if (a->running && moon_enabled(a)) {
        gtk_widget_set_sensitive(a->offset_box,FALSE);
        gtk_widget_set_sensitive(a->receiver_offset_box,FALSE);
        gtk_widget_set_sensitive(a->step_box,FALSE);
        gtk_label_set_text(GTK_LABEL(a->frequency_calculation),"Moon tracker selects the echo digitally. The IQ center stays fixed.");
        return;
    }
    if (a->standard==4) {
        int channel=dab_channel(a);
        char *label=dab_free_tuning(a) ? g_strdup_printf("%.6f MHz",dab_frequency(a)/1e6) :
            g_strdup_printf("%s · %.6f MHz",dab_channels[channel].name,dab_frequency(a)/1e6);
        g_signal_handlers_block_by_func(a->step_box,tuning_changed,a);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->step_box),g_key_file_get_double(a->config,sources[a->source],"tune_step",NULL));
        g_signal_handlers_unblock_by_func(a->step_box,tuning_changed,a);
        gtk_label_set_text(GTK_LABEL(a->frequency_display),label);g_free(label);
        gtk_label_set_text(GTK_LABEL(a->frequency_calculation),a->source==2 && g_key_file_get_boolean(a->config,"dab","mixer_enabled",NULL) ?
            "DAB external mixer: fixed IF input; low-side LO = receive frequency − IF. Configure ports in Mode." :
            hardware_source(a) && dab_free_tuning(a) ? "DAB: free frequency in Mode; ← / → tunes by the SDR tuning step." :
            hardware_source(a) ? "DAB: select a channel in Mode; ← / → selects the previous / next channel." :
            "DAB: set the IQ input to the selected channel and sample rate; channel labels do not retune Linrad or files.");
        return;
    }
    if (a->source==SOURCE_MT_EXPRESS) {
        char label[48];
        g_snprintf(label,sizeof(label),"%.3f MHz",g_key_file_get_double(a->config,"mt_express","frequency",NULL)/1e6);
        gtk_label_set_text(GTK_LABEL(a->frequency_display),label);
        gtk_label_set_text(GTK_LABEL(a->frequency_calculation),"Click the receive frequency to tune the MT Express; arrow keys step by 1 kHz.");
        return;
    }
    if (terrestrial_ts_source(a)) {
        char *label=g_strdup_printf("%.3f MHz",g_key_file_get_double(a->config,sources[a->source],"frequency",NULL)/1e6);
        gtk_label_set_text(GTK_LABEL(a->frequency_display),label);
        gtk_label_set_text(GTK_LABEL(a->frequency_calculation),"Set the receive frequency in Input (kHz).");
        g_free(label); return;
    }
    if (a->source==SOURCE_FILE) {
        double frequency=g_key_file_get_double(a->config,"file","frequency",NULL);
        char *text=g_strdup_printf("%.6f MHz",frequency/1e6);
        gtk_label_set_text(GTK_LABEL(a->frequency_display),text); g_free(text);
        gtk_label_set_text(GTK_LABEL(a->frequency_calculation),"File input: the display shows the recording center.");
        return;
    }
    if (!a->source) {
        gtk_label_set_text(GTK_LABEL(a->frequency_display), "Tune in Linrad");
        gtk_label_set_text(GTK_LABEL(a->frequency_calculation), "Set the hardware frequency and any LO offset in Linrad.");
        return;
    }
    const char *section = sources[a->source];
    double offset = g_key_file_get_double(a->config, section, "lo_offset", NULL);
    double step = g_key_file_get_double(a->config, section, "tune_step", NULL);
    double frequency = g_key_file_get_double(a->config, section, "frequency", NULL);
    g_signal_handlers_block_by_func(a->offset_box, tuning_changed, a);
    g_signal_handlers_block_by_func(a->step_box, tuning_changed, a);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->offset_box), offset/1000.0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->step_box), step);
    g_signal_handlers_unblock_by_func(a->offset_box, tuning_changed, a);
    g_signal_handlers_unblock_by_func(a->step_box, tuning_changed, a);
    char *text = g_strdup_printf("%.6f MHz", (frequency + offset)/1e6);
    gtk_label_set_text(GTK_LABEL(a->frequency_display), text); g_free(text);
    text = g_strdup_printf("IQ center %.6f MHz = SDR/IF %.6f MHz + converter LO %+.6f MHz",
        (frequency+offset)/1e6,frequency/1e6,offset/1e6);
    gtk_label_set_text(GTK_LABEL(a->frequency_calculation), text); g_free(text);
}

static void tuning_changed(GtkWidget *widget, gpointer data) {
    App *a = data;
    if (!hardware_source(a) && widget!=a->receiver_offset_box) return;
    if (a->running && (widget == a->receiver_offset_box || moon_enabled(a))) return;
    const char *section = sources[a->source];
    double rf=moon_center(a);
    if (widget==a->receiver_offset_box && shift_section(a)) {
        int shift=(int)llround(gtk_spin_button_get_value(GTK_SPIN_BUTTON(widget))*1000.0);
        double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
        double width=channel_bandwidth(a);
        if (g_key_file_get_boolean(a->config,section,"filter_enabled",NULL))
            width=fmax(width,g_key_file_get_double(a->config,section,"filter_bandwidth",NULL));
        if (!rx_bandwidth_fits(section,rate,shift,width)) {
            double limit=floor((rx_usable_bandwidth(section,rate)-width)/2);
            char warning[192];
            if (limit>=0)
                g_snprintf(warning,sizeof(warning),"Shift %+.3f kHz exceeds the usable IQ band. Allowed: ±%.3f kHz.",
                    shift/1000.,limit/1000.);
            else
                g_snprintf(warning,sizeof(warning),"Channel or filter is wider than the usable IQ band. Reduce bandwidth or increase sample rate.");
            tuning_refresh(a);
            gtk_label_set_text(GTK_LABEL(a->shift_warning),warning);
            gtk_widget_show(a->shift_warning);
            status(a,warning);
            return;
        }
        g_key_file_set_integer(a->config,shift_section(a),"tune_shift_hz",shift);
    }
    if (hardware_source(a)) {
        if (converter_ranges_active(a)) store_converter_tuning(a,rf);
        else g_key_file_set_double(a->config, section, "lo_offset",
            gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->offset_box))*1000.0);
        g_key_file_set_double(a->config, section, "tune_step",
            gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->step_box)));
    }
    tuning_refresh(a);
    if (!a->running) refresh_preview(a);
    if (a->iq_view.area) gtk_widget_queue_draw(a->iq_view.area);
}

static void source_changed(GtkWidget *widget, gpointer data);
static void file_controls_refresh(App *a);

/* Shared by arrow tuning and direct frequency entry. Only publish the new
 * setting after the existing live control pipe accepted the command. */
static gboolean tune_frequency(App *a, double next, gboolean select_dab_channel) {
    gboolean mt=a->source==SOURCE_MT_EXPRESS;
    if ((!hardware_source(a) && !mt) || a->stopping || (a->running && moon_enabled(a))) return FALSE;
    const char *section = sources[a->source];
    next=round(next);
    if (a->standard==4) {
        int index=-1;
        for (unsigned i=0;i<DAB_CHANNEL_COUNT;++i)
            if (next==dab_channels[i].hz) { index=(int)i; break; }
        gboolean free_frequency=index<0 || (dab_free_tuning(a) && !select_dab_channel);
        double intermediate=g_key_file_get_double(a->config,"dab","if_hz",NULL);
        double lo=converter_ranges_active(a) ? converter_lo(a,next) : 0;
        double tuner_hz=next-lo;
        if (!rx_tuning_valid(section,tuner_hz,0) ||
            (a->source==2 && g_key_file_get_boolean(a->config,"dab","mixer_enabled",NULL) &&
             next-intermediate-2500000<46000000)) {
            status(a,"DAB tuning limit reached for the selected SDR / mixer");return FALSE;
        }
        if (a->running && !dab_view_retune(&a->dab,a->tune_fd,
                free_frequency ? "free" : dab_channels[index].name,(guint64)next,(guint64)tuner_hz)) {
            status(a,"DAB tuning command not sent; try again");return FALSE;
        }
        g_key_file_set_boolean(a->config,"dab","free_tuning",free_frequency);
        if (a->dab_free_box) {
            g_signal_handlers_block_matched(a->dab_free_box,G_SIGNAL_MATCH_DATA,0,0,NULL,NULL,a);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_free_box),free_frequency);
            g_signal_handlers_unblock_matched(a->dab_free_box,G_SIGNAL_MATCH_DATA,0,0,NULL,NULL,a);
        }
        if (free_frequency) g_key_file_set_double(a->config,"dab","frequency_hz",next);
        else g_key_file_set_string(a->config,"dab","channel",dab_channels[index].name);
        store_dab_tuning(a);
        GtkWidget *field=free_frequency ? a->dab_frequency_box : a->dab_channel_box;
        if (field) {
            g_signal_handlers_block_matched(field,G_SIGNAL_MATCH_DATA,0,0,NULL,NULL,a);
            if (free_frequency) gtk_spin_button_set_value(GTK_SPIN_BUTTON(field),next/1e6);
            else gtk_combo_box_set_active(GTK_COMBO_BOX(field),index);
            g_signal_handlers_unblock_matched(field,G_SIGNAL_MATCH_DATA,0,0,NULL,NULL,a);
        }
        tuning_refresh(a);power_refresh(a);
        if (!a->running) refresh_preview(a);
        return TRUE;
    }
    double rf=next;
    double lo=mt ? 0 : converter_lo(a,rf);
    next=mt ? rf : rf-lo;
    if (mt && (next<144e6 || next>2450e6 || fmod(next,1000)!=0)) {
        status(a,"MT Express requires 144–2450 MHz in whole kHz"); return FALSE;
    }
    if (!mt && !rx_tuning_valid(section,next,receiver_offset(a))) {
        status(a, "SDR/IF tuning limit reached (converter LO does not extend the hardware range)"); return FALSE;
    }
    if (a->running) {
        char command[64];
        int length = g_snprintf(command, sizeof(command), "%.0f\n", next);
        if (broadcast_radio(a))
            length=g_snprintf(command,sizeof(command),"dab %u %.0f\n",a->decoder_view.wbfm_generation+1,next);
        uint32_t khz=mt ? (uint32_t)(next/1000) : 0;
        const void *payload=command;
        if (mt) { payload=&khz; length=sizeof(khz); }
        ssize_t sent;
        do { sent = a->tune_fd < 0 ? -1 : write(a->tune_fd, payload, (size_t)length); }
        while (sent < 0 && a->tune_fd >= 0 && errno == EINTR);
        if (sent != length) { status(a, "Tuning command not sent; try again"); return FALSE; }
        if (a->standard==STANDARD_DIGINICAM) pzn_clear(a);
        if (broadcast_radio(a)) {
            DecoderView *v=&a->decoder_view;
            v->audio_time=0;
            v->wbfm_generation++;
            v->wbfm_report=(DecoderWbfm){0};
            v->wbfm_report_time=v->wbfm_stereo_time=0;
            decoder_view_tick(v,TRUE,standards[a->standard]);
        }
        if (analog_tv(a)) {
            g_mutex_lock(&a->video_view.mutex);
            a->video_view.framestack_reset=TRUE;
            g_mutex_unlock(&a->video_view.mutex);
        }
    }
    if (a->scatter_backend) {
        g_atomic_int_set(&a->scatter_backend->reset_dsmcc, TRUE);
        ts_info_backend_reset(a->scatter_backend->information);
    }
    ts_info_view_reset(&a->information);
    program_view_update(&a->programs, &(TsInfoSnapshot){0}, 0, FALSE);
    if (mt && a->running) {
        DecoderView *v=&a->decoder_view;
        v->mt_expected_khz=next/1000;
        v->mt_valid=FALSE; v->status_time=v->points_time=0;
        memset(v->history_time,0,sizeof(v->history_time));
        signal_meter_reset(&a->iq_view.meter);
    }
    g_key_file_set_double(a->config, section, "frequency", next);
    g_key_file_set_double(a->config,section,"lo_offset",lo);
    g_signal_handlers_block_by_func(a->frequency_box, source_changed, a);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), (converter_ranges_active(a) ? rf : next)/1000.0);
    g_signal_handlers_unblock_by_func(a->frequency_box, source_changed, a);
    tuning_refresh(a);
    /* Never rebuild Stage objects while their child processes are alive. */
    if (!a->running) refresh_preview(a);
    return TRUE;
}

static void tune_step(App *a, int direction) {
    if ((!hardware_source(a) && a->source!=SOURCE_MT_EXPRESS) || a->stopping) return;
    const char *section=sources[a->source];
    double step=g_key_file_get_double(a->config,section,"tune_step",NULL);
    if (a->source==SOURCE_MT_EXPRESS) step=1000;
    double next=moon_center(a)+direction*step;
    if (a->standard==4) {
        if (dab_free_tuning(a)) next=dab_frequency(a)+direction*step;
        else {
            int index=dab_channel(a)+direction;
            if (index<0 || index>=(int)DAB_CHANNEL_COUNT) return;
            next=dab_channels[index].hz;
        }
    }
    tune_frequency(a,next,FALSE);
}

/* Accept either decimal separator, independent of the desktop locale. */
static gboolean tune_frequency_text(App *a, const char *text) {
    char *value=g_strdup(text), *end;
    for (char *c=value;*c;++c) if (*c==',') *c='.';
    double mhz=g_ascii_strtod(value,&end);
    gboolean valid=end!=value;
    while (g_ascii_isspace(*end)) ++end;
    valid=valid && !*end && isfinite(mhz);
    g_free(value);
    if (!valid) { status(a,"Enter a frequency in MHz, for example 570.000"); return FALSE; }
    return tune_frequency(a,mhz*1e6,FALSE);
}

static void frequency_clicked(GtkButton *button, gpointer data) {
    (void)button;
    App *a=data;
    if ((!hardware_source(a) && a->source!=SOURCE_MT_EXPRESS) || a->stopping) return;
    GtkWidget *dialog=gtk_dialog_new_with_buttons("Tune frequency",GTK_WINDOW(a->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Cancel",GTK_RESPONSE_CANCEL,"_Tune",GTK_RESPONSE_ACCEPT,NULL);
    GtkWidget *content=gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content),12);
    GtkWidget *label=gtk_label_new("Receive frequency (MHz)");
    GtkWidget *entry=gtk_entry_new();
    double frequency=a->standard==4 ? dab_frequency(a) :
        g_key_file_get_double(a->config,sources[a->source],"frequency",NULL)+
        g_key_file_get_double(a->config,sources[a->source],"lo_offset",NULL);
    char value[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(value,sizeof(value),"%.6f",frequency/1e6);
    gtk_entry_set_text(GTK_ENTRY(entry),value);
    gtk_entry_set_activates_default(GTK_ENTRY(entry),TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog),GTK_RESPONSE_ACCEPT);
    gtk_box_pack_start(GTK_BOX(content),label,FALSE,FALSE,4);
    gtk_box_pack_start(GTK_BOX(content),entry,FALSE,FALSE,4);
    GtkWidget *message=gtk_label_new("Reception continues while this window is open.");
    gtk_label_set_line_wrap(GTK_LABEL(message),TRUE);
    gtk_box_pack_start(GTK_BOX(content),message,FALSE,FALSE,4);
    gtk_widget_show_all(dialog);
    gtk_widget_grab_focus(entry);
    gtk_editable_select_region(GTK_EDITABLE(entry),0,-1);
    while (gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_ACCEPT) {
        if (tune_frequency_text(a,gtk_entry_get_text(GTK_ENTRY(entry)))) break;
        gtk_label_set_text(GTK_LABEL(message),a->status_message ? a->status_message : "Cannot tune this frequency.");
    }
    gtk_widget_destroy(dialog);
}

static void gain_step(App *a, int direction) {
    if (a->source == SOURCE_AIRSPYHF) { status(a,"Airspy HF+ VHF uses automatic gain control"); return; }
    if (!hardware_source(a) || a->stopping) return;
    const char *section = sources[a->source];
    double gain = g_key_file_get_double(a->config, section, "gain", NULL);
    double next = gain + direction*(a->source == SOURCE_AFEDRI ? 3 : a->source == 3 ? 10 : 1);
    double low = rx_rsp(section) ? 20 : a->source == SOURCE_AFEDRI ? -10 : a->source == 3 ? -20 : a->source == 1 ? HACKRF_VGA_BASE : 0;
    double high = a->source == SOURCE_PLUTO ? (g_key_file_get_double(a->config,section,"frequency",NULL)<=1300000000 ? 73 : g_key_file_get_double(a->config,section,"frequency",NULL)<=4000000000 ? 71 : 62) : a->source == SOURCE_AIRSPYR2 ? 45 : rx_rsp(section) ? 59 : a->source == SOURCE_LIME ? LIME_RX_MAX_GAIN : a->source == SOURCE_FCDPP ? FUNCUBE_MAX_GAIN : a->source == SOURCE_RTLSDR ? RTLSDR_MAX_GAIN : a->source == SOURCE_AFEDRI ? 35 : a->source == 3 ? 10 : a->source == 1 ? HACKRF_GAIN_MAX : 76;
    if (a->source == SOURCE_RTLSDR) next = CLAMP(next, low, high);
    if (a->source == 1) next = hackrf_gain_step(gain,direction);
    if (next == gain || next < low || next > high) { status(a, "SDR gain limit reached"); return; }
    if (a->running) {
        /* The helper expects a decimal point, regardless of GTK's locale. */
        char command[64], value[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_formatd(value, sizeof(value), "%.1f", next);
        int length = g_snprintf(command, sizeof(command), "gain %s\n", value);
        ssize_t sent;
        do { sent = a->tune_fd < 0 ? -1 : write(a->tune_fd, command, (size_t)length); }
        while (sent < 0 && a->tune_fd >= 0 && errno == EINTR);
        if (sent != length) { status(a, "Gain command not sent; try again"); return; }
    }
    g_key_file_set_double(a->config, section, "gain", next);
    tuning_refresh(a);
    if (!a->running) refresh_preview(a);
}

static void filter_changed(GtkWidget *widget, gpointer data);
static void filter_refresh(App *a) {
    if (!a->filter_box) return;
    if (hardware_ts_source(a)) {
        gtk_widget_set_sensitive(a->filter_box,FALSE);
        return;
    }
    const char *section = sources[a->source];
    int rate = integer_setting(a, section, "sample_rate", 1, 100000000);
    int low = MAX(10, (rate+255)/256), high = MAX(low, (int)(rate*.95));
    int width = g_key_file_get_integer(a->config, section, "filter_bandwidth", NULL);
    width = CLAMP(width, low, high);
    g_key_file_set_integer(a->config, section, "filter_bandwidth", width);
    g_signal_handlers_block_by_func(a->filter_box, filter_changed, a);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->filter_box),
        g_key_file_get_boolean(a->config, section, "filter_enabled", NULL));
    gtk_widget_set_sensitive(a->filter_box, rate >= 11);
    g_signal_handlers_unblock_by_func(a->filter_box, filter_changed, a);
    a->iq_view.bandwidth = width;
    a->iq_view.enabled = g_key_file_get_boolean(a->config, section, "filter_enabled", NULL);
    a->iq_view.receiver_offset = receiver_offset(a);
    gtk_widget_set_tooltip_text(a->filter_box, a->standard==STANDARD_AMATV ?
        "Optional DX filter around the video carrier. Click BW to switch it on or off; [ and ] set its width. The AM-ATV channel filter is always active." :
        a->standard == 3 ?
        "DVB-T2 IQ filter: at least 8 MHz. Click to toggle; [ and ] adjust the bandwidth. Use 10 Msps or more for filtering." : a->iq_view.enabled ?
        "IQ bandpass filter on. Click to turn off. [ and ] adjust the bandwidth." :
        "IQ bandpass filter off. Click to turn on. [ and ] adjust the bandwidth.");
    if (a->iq_view.area) gtk_widget_queue_draw(a->iq_view.area);
}
static gboolean fmatv_write_settings(App *a,int mode,GError **error) {
    char settings[32];
    if (a->standard==STANDARD_AMATV)
        g_snprintf(settings,sizeof(settings),"%.0f %d %d %d",fmatv_bandwidth(a),mode,amatv_secam(a),amatv_detector(a));
    else g_snprintf(settings,sizeof(settings),"%.0f %d %d",fmatv_bandwidth(a),mode,a->fmatv_audio);
    return g_file_set_contents(a->fmatv_control,settings,-1,error);
}

static gboolean fmatv_set_detector(App *a,int mode) {
    if (mode==a->fmatv_detector) return TRUE;
    if (a->running && (!a->fmatv_control || !fmatv_write_settings(a,mode,NULL))) return FALSE;
    a->fmatv_detector=mode;
    if (a->fmatv_detector_box)
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->fmatv_detector_box),mode);
    if (!a->running && a->preview) refresh_preview(a);
    return TRUE;
}

static void fmatv_audio_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int source=gtk_combo_box_get_active(box), previous=a->fmatv_audio;
    if (source<0 || source>FM_SOUND_OFF || source==previous) return;
    a->fmatv_audio=source;
    if (a->running && (!a->fmatv_control || !fmatv_write_settings(a,a->fmatv_detector,NULL))) {
        a->fmatv_audio=previous;
        gtk_combo_box_set_active(box,previous);
        status(a,"Cannot update FM-ATV audio source");
        return;
    }
    if (!a->running) refresh_preview(a);
    if (source!=FM_SOUND_OFF && fmatv_bandwidth(a)<(source<=FM_SOUND_NICAM ? 14e6 : 16e6))
        status(a,source<=FM_SOUND_NICAM ? "FM-ATV audio requires 14 MHz video IF or wider" :
                                         "7 MHz audio requires 16 MHz video IF or wider");
}

static void fmatv_detector_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int mode=gtk_combo_box_get_active(box);
    if (mode==a->fmatv_detector) return;
    if (mode<0 || a->stopping || !fmatv_set_detector(a,mode)) {
        gtk_combo_box_set_active(box,a->fmatv_detector);
        status(a,"Cannot update FM detector");
    }
}

static void filter_apply(App *a, int width, gboolean enabled) {
    if (hardware_ts_source(a)) return;
    if (a->stopping) { filter_refresh(a); return; }
    const char *section = sources[a->source];
    if (enabled && a->bond_active && width<140000) {
        status(a,"Bonding IQ filter must include both channels; widen it or leave it off.");filter_refresh(a);return;
    }
    if (enabled && analog_tv(a) && width<FMATV_MIN_BANDWIDTH_HZ) {
        status(a,"Analog TV needs at least 250 kHz of IQ bandwidth.");filter_refresh(a);return;
    }
    if (enabled && a->standard==STANDARD_AVM && width<avm_bandwidth[a->avm_profile]) {
        status(a,"Widen or disable the IQ filter for this AVM submode."); filter_refresh(a); return;
    }
    if (enabled && a->standard==STANDARD_DIGINICAM && width<pzn_bandwidth(a)) {
        status(a,"Widen the IQ filter for the selected digiNICAM submode."); filter_refresh(a); return;
    }
    if (enabled && a->standard==STANDARD_NICAM && width<NICAM_BANDWIDTH) {
        status(a,"NICAM-728 needs at least 510 kHz of IQ bandwidth."); filter_refresh(a); return;
    }
    if (enabled && broadcast_radio(a) && width<WBFM_MIN_FILTER_HZ) {
        status(a,"WBFM needs at least 50 kHz of IQ bandwidth."); filter_refresh(a); return;
    }
    if (enabled && a->standard==4 && width<1536000) {
        status(a,"DAB IQ filter must pass at least 1.536 MHz.");filter_refresh(a);return;
    }
    if (enabled && a->standard == 3 && (width < 8000000 ||
        width > .95*g_key_file_get_double(a->config,section,"sample_rate",NULL))) {
        status(a,"DVB-T2 IQ filter needs at least 8 MHz within 95% of the sample rate; use 10 Msps or leave the filter off.");
        filter_refresh(a); return;
    }
    if (enabled && !rx_bandwidth_fits(section,g_key_file_get_double(a->config,section,"sample_rate",NULL),receiver_offset(a),width)) {
        status(a,"Filter width + receiver offset exceeds source band"); filter_refresh(a); return;
    }
    if (a->running) {
        char command[64]; int length = g_snprintf(command, sizeof(command), "bandwidth %d\n", enabled ? width : 0);
        ssize_t sent;
        do { sent = a->tune_fd < 0 ? -1 : write(a->tune_fd, command, (size_t)length); }
        while (sent < 0 && a->tune_fd >= 0 && errno == EINTR);
        if (sent != length) { status(a, "Filter command not sent"); filter_refresh(a); return; }
    }
    g_key_file_set_boolean(a->config, section, "filter_enabled", enabled);
    g_key_file_set_integer(a->config, section, "filter_bandwidth", width);
    if (a->running && a->fmatv_control) {
        GError *error=NULL;
        if (!fmatv_write_settings(a,a->standard==STANDARD_AMATV ? amatv_sound_hz(a) : a->fmatv_detector,&error)) {
            a->exit_code=1; status(a,error->message); g_error_free(error);
            stop_pipeline(a);
        }
    }
    filter_refresh(a);
    if (!a->running) refresh_preview(a);
}
static int mode_filter_minimum(const App *a) {
    switch (a->standard) {
    case 3: return 8000000;
    case 4: return 1536000;
    case STANDARD_AVM: return avm_bandwidth[a->avm_profile];
    case STANDARD_DIGINICAM: return pzn_bandwidth(a);
    case STANDARD_NICAM: return NICAM_BANDWIDTH;
    case STANDARD_WBFM: case STANDARD_WBFM_OIRT: return WBFM_MIN_FILTER_HZ;
    case STANDARD_AMATV: case STANDARD_FMATV: return FMATV_MIN_BANDWIDTH_HZ;
    default: return 0;
    }
}

static void filter_changed(GtkWidget *widget, gpointer data) {
    App *a = data; (void)widget;
    int width = g_key_file_get_integer(a->config, sources[a->source], "filter_bandwidth", NULL);
    width = MAX(width,mode_filter_minimum(a));
    filter_apply(a, width, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->filter_box)));
}
static void filter_step(App *a, int direction) {
    if (a->stopping || !gtk_widget_is_sensitive(a->filter_box)) return;
    const char *section = sources[a->source];
    int rate = integer_setting(a, section, "sample_rate", 1, 100000000);
    int low = MAX(10, (rate+255)/256), high = MAX(low, (int)(rate*.95));
    int width = g_key_file_get_integer(a->config, section, "filter_bandwidth", NULL);
    int minimum = mode_filter_minimum(a);
    if (minimum) {
        low = MAX(low,minimum);
        if (high < low) {
            if (a->standard!=STANDARD_AMATV || a->iq_view.enabled) filter_apply(a,low,TRUE);
            return;
        }
        width = MAX(width,low);
    }
    int step = MAX(1, width/20); /* 5% of the current total width. */
    width=CLAMP(width + direction*step,low,high);
    if (a->standard==STANDARD_AMATV && !g_key_file_get_boolean(a->config,section,"filter_enabled",NULL)) {
        g_key_file_set_integer(a->config,section,"filter_bandwidth",width);
        filter_refresh(a);
        return;
    }
    filter_apply(a,width,TRUE);
}

static void collect_settings(App *a, gboolean commit_fields) {
    g_key_file_set_integer(a->config,"fmatv","audio_source",a->fmatv_audio);
    /* Commit any numeric text still being edited before serializing. */
    if (a->window) {
        GtkWidget *fields[] = {a->offset_box, a->receiver_offset_box, a->step_box, a->frequency_box,
                              a->rate_box,a->dab_frequency_box};
        for (unsigned i = 0; i < G_N_ELEMENTS(fields); ++i)
            if (commit_fields && gtk_widget_is_sensitive(fields[i])) gtk_spin_button_update(GTK_SPIN_BUTTON(fields[i]));
        g_key_file_set_integer(a->config,"display","avm_brightness_db",a->iq_view.avm.brightness);
        g_key_file_set_double(a->config, "display", "floor_dbfs_hz", a->iq_view.floor);
        g_key_file_set_double(a->config, "display", "range_db", a->iq_view.span);
        signal_meter_save(&a->iq_view.meter,a->config);
    }
    if (a->standard==STANDARD_AVM)
        g_key_file_set_string(a->config,"avm","submode",avm_profiles[a->avm_profile]);
    g_key_file_set_string(a->config, "session", "source", sources[a->source]);
    g_key_file_set_string(a->config, "session", "standard", standards[a->standard]);
    g_key_file_set_integer(a->config, "session", "sr", a->sr);
    g_key_file_set_string(a->config, "session", "fec", fecs[a->fec]);
    g_key_file_set_string(a->config, "session", "gi", guards[a->gi]);
    g_key_file_set_string(a->config, "session", "constellation", constellations[a->standard == 1 ? a->constellation : 0]);
    g_key_file_set_boolean(a->config, "session", "scatterfix", a->scatter);
    g_key_file_set_string(a->config, "session", "renderer", renderers[a->renderer]);
}

static gboolean save_settings(App *a) {
    collect_settings(a,TRUE);
    GError *error = NULL;
    gsize length;
    char *contents = g_key_file_to_data(a->config, &length, &error);
    /* Atomic replacement also available with Ubuntu 20.04's GLib 2.64. */
    GFile *file = g_file_new_for_path(a->config_path);
    gboolean saved = contents && g_file_replace_contents(file, contents, length,
        NULL, FALSE, G_FILE_CREATE_PRIVATE, NULL, NULL, &error);
    g_object_unref(file);
    char *message = saved ? g_strdup_printf("Settings saved: %s", a->config_path) :
        g_strdup_printf("Save failed: %s", error ? error->message : "unknown error");
    status(a, message);
    g_free(message); g_free(contents); g_clear_error(&error);
    return saved;
}

static void save_screenshot(App *a) {
    GDateTime *now = g_date_time_new_now_utc();
    char *timestamp = g_date_time_format(now, "%Y%m%dT%H%M%S.%fZ");
    const char *section = sources[a->source];
    double frequency = g_key_file_get_double(a->config, section, "frequency", NULL);
    if (hardware_source(a))
        frequency += g_key_file_get_double(a->config, section, "lo_offset", NULL);
    frequency += effective_offset(a);
    char khz[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(khz, sizeof(khz), "%.0f", frequency / 1e3);
    char *name = g_strdup_printf("linrad-dvb-%s-%s-%s%d-%skHz.png", timestamp,
        standards[a->standard], a->standard >= 2 ? "BW" : "SR", a->sr, khz);
    char *path = g_build_filename(a->directory, name, NULL);

    /* Paint the whole widget tree, including our Cairo-backed video frame.
     * This also works on Wayland and when another window covers the receiver. */
    int scale = gtk_widget_get_scale_factor(a->window);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24,
        gtk_widget_get_allocated_width(a->window) * scale,
        gtk_widget_get_allocated_height(a->window) * scale);
    cairo_surface_set_device_scale(surface, scale, scale);
    cairo_t *cr = cairo_create(surface);
    gtk_widget_draw(a->window, cr);
    cairo_status_t result = cairo_status(cr);
    if (result == CAIRO_STATUS_SUCCESS) result = cairo_surface_write_to_png(surface, path);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    char *message = result == CAIRO_STATUS_SUCCESS ? g_strdup_printf("Screenshot saved: %s", path) :
        g_strdup_printf("Screenshot failed: %s (%s)", cairo_status_to_string(result), path);
    status(a, message);
    g_free(message); g_free(path); g_free(name); g_free(timestamp); g_date_time_unref(now);
}

static void show_config(GtkWidget *widget, gpointer data);
static void show_mode(GtkWidget *widget, gpointer data);
static void show_renderer(GtkWidget *widget, gpointer data);
static void show_about(GtkWidget *widget, gpointer data);
static void show_tci(GtkWidget *widget, gpointer data);
static void show_diagnostics(GtkWidget *widget, gpointer data);

typedef struct {
    App *app;
    GtkWidget *service, *provider, *frequency, *points, *direction, *error;
    GtkWidget *fields[LOG_COLUMNS];
    char *path, **original, *previous_edition;
    int previous_band;
    GPtrArray *serial_history;
    GKeyFile *contests;
    gboolean explicit_contest, updating_contest;
    const char *mode;
    char symbol_rate[32], bandwidth[32], fec[32];
    int edit_index; /* original file position, independent of table sorting */
} ReceptionEntry;

static char *reception_log_path(App *a) {
    char *configured=g_key_file_get_string(a->config,"logging","file",NULL);
    char *path=g_canonicalize_filename(configured && *configured ? configured : "reception-log.csv",a->directory);
    g_free(configured); return path;
}
static void update_atv_code_sum(GtkEntry *field, GtkLabel *label) {
    const char *code=gtk_entry_get_text(field);
    char text[16]="";
    if (reception_atv_code_complete(code)) {
        int sum=0;
        for (const char *p=code;*p;++p) sum+=*p-'0';
        g_snprintf(text,sizeof(text),"Som: %d",sum);
    }
    gtk_label_set_text(label,text);
}

#include "contest_log_ui.h"
static void show_reception_editor(App *a,char **row,int edit_index);
/* Return the saved TII codes for this ensemble; NULL means the log could not be read. */
static GHashTable *dab_logged_tii(const char *ensemble,gpointer data) {
    char *path=reception_log_path(data);
    GPtrArray *rows=reception_log_read(path,NULL);g_free(path);
    if (!rows) return NULL;
    GHashTable *codes=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,NULL);
    for (unsigned i=0;i<rows->len;++i) {
        char **row=g_ptr_array_index(rows,i);
        if (g_ascii_strcasecmp(row[LOG_MODE],"DAB") || strcmp(row[LOG_SERVICE],ensemble)) continue;
        /* Accept the compact code and the spaced form used in older displays. */
        char code[5]={0};unsigned n=0;
        for (const char *p=row[LOG_TII];*p;++p) {
            if (g_ascii_isspace(*p)) continue;
            if (!g_ascii_isdigit(*p) || n==4) {n=0;break;}
            code[n++]=*p;
        }
        if (n==4) g_hash_table_add(codes,g_strdup(code));
    }
    g_ptr_array_unref(rows);return codes;
}
static void dab_log_reception(const DabReception *entry,gpointer data) {
    App *a=data;
    if (a->reception_dialog) {gtk_window_present(GTK_WINDOW(a->reception_dialog));return;}
    GDateTime *when=g_date_time_new_from_unix_utc(entry->observed);
    if (!when) return;
    char *stamp=g_date_time_format(when,"%Y-%m-%dT%H:%M:%SZ");
    char hz[G_ASCII_DTOSTR_BUF_SIZE];g_ascii_formatd(hz,sizeof(hz),"%.0f",entry->frequency);
    char *row[LOG_COLUMNS+1]={stamp,hz,(char *)entry->ensemble,"","DAB",(char *)entry->tii,
        (char *)sources[a->source],"","1536000","auto","","","","","","","",NULL};
    show_reception_editor(a,row,-1);g_free(stamp);g_date_time_unref(when);
}

static void logbook_refresh(App *a);

static void reception_entry_free(gpointer data) {
    ReceptionEntry *entry=data;
    entry->app->reception_dialog=NULL;
    g_clear_pointer(&entry->contests,g_key_file_unref);
    g_clear_pointer(&entry->serial_history,g_ptr_array_unref);
    g_strfreev(entry->original); g_free(entry->previous_edition); g_free(entry->path); g_free(entry);
}

static gboolean prepare_manual_reports(ReceptionEntry *entry, char **row, GError **error) {
    if (strcmp(row[LOG_SOURCE],"manual")) return TRUE;
    const int fields[]={LOG_HIS_REPORT,LOG_MY_REPORT};
    for (unsigned i=0;i<G_N_ELEMENTS(fields);++i) {
        int field=fields[i];
        if (entry->edit_index>=0 && !strcmp(row[field],entry->original[field])) continue;
        char *value=g_strstrip(row[field]);
        if (g_ascii_toupper(*value)=='B') ++value;
        if (!*value) {
            row[field][0]=0;
        } else if (value[0]>='0' && value[0]<='5' && !value[1]) {
            char *report=g_strdup_printf("B%c",value[0]);
            g_free(row[field]); row[field]=report;
        } else {
            g_set_error(error,G_FILE_ERROR,G_FILE_ERROR_INVAL,"Enter B0 to B5 for %s or leave it empty.",
                field==LOG_HIS_REPORT ? "His report" : "My report");
            return FALSE;
        }
    }
    return TRUE;
}

static void reception_response(GtkDialog *dialog, gint response, gpointer data) {
    ReceptionEntry *entry=data;
    if (response==GTK_RESPONSE_ACCEPT) {
        gtk_spin_button_update(GTK_SPIN_BUTTON(entry->frequency));
        char *row[LOG_COLUMNS+1]={0};
        const char *directions[]={"","ONE-WAY","TWO-WAY"};
        for (int j=0;j<LOG_COLUMNS;++j) {
            if (j==LOG_FREQUENCY) {
                char hz[G_ASCII_DTOSTR_BUF_SIZE];
                g_ascii_formatd(hz,sizeof(hz),"%.0f",gtk_spin_button_get_value(GTK_SPIN_BUTTON(entry->frequency))*1e6);
                row[j]=g_strdup(hz);
            } else if (j==LOG_EDITION) {
                const char *id=gtk_combo_box_get_active_id(GTK_COMBO_BOX(entry->fields[j]));
                row[j]=g_strdup(id ? id : "");
            } else if (j==LOG_ATV_DIRECTION) {
                int direction=gtk_combo_box_get_active(GTK_COMBO_BOX(entry->direction));
                row[j]=g_strdup(directions[MAX(0,direction)]);
            } else row[j]=g_strdup(gtk_entry_get_text(GTK_ENTRY(entry->fields[j])));
        }
        for (int j=LOG_MY_CALLSIGN;j<=LOG_MY_LOCATOR;++j) {
            char *upper=g_ascii_strup(row[j],-1); g_strstrip(upper);
            g_free(row[j]); row[j]=upper;
        }
        GError *error=NULL;
        GDateTime *time=g_date_time_new_from_iso8601(row[LOG_TIME],NULL);
        gboolean valid=time && g_ascii_strtod(row[LOG_FREQUENCY],NULL)>0 && *row[LOG_MODE];
        for (int j=LOG_SYMBOL_RATE;j<=LOG_BANDWIDTH;++j) if (*row[j]) {
            for (char *p=row[j];*p;++p) if (!g_ascii_isdigit(*p)) valid=FALSE;
            if (!isfinite(g_ascii_strtod(row[j],NULL)) || g_ascii_strtod(row[j],NULL)<=0) valid=FALSE;
        }
        gboolean scope_changed=entry->edit_index<0 || strcmp(row[LOG_EDITION],entry->original[LOG_EDITION]) ||
            strcmp(row[LOG_TIME],entry->original[LOG_TIME]) || strcmp(row[LOG_FREQUENCY],entry->original[LOG_FREQUENCY]) ||
            strcmp(row[LOG_MODE],entry->original[LOG_MODE]);
        gboolean match=!*row[LOG_EDITION] || !scope_changed || (contest_atv_mode(row[LOG_MODE]) &&
            contest_matches(entry->contests,row[LOG_EDITION],contest_band_index(row[LOG_FREQUENCY]),time));
        if (time) {
            GDateTime *utc=g_date_time_to_utc(time);
            g_free(row[LOG_TIME]); row[LOG_TIME]=g_date_time_format(utc,"%Y-%m-%dT%H:%M:%S.%fZ");
            g_date_time_unref(utc); g_date_time_unref(time);
        }
        gboolean saved=FALSE;
        if (!valid) g_set_error_literal(&error,G_FILE_ERROR,G_FILE_ERROR_INVAL,
            "Enter an ISO timestamp with timezone, a positive frequency and a digital mode. SR/BW must be positive whole numbers or empty.");
        else if (!match) g_set_error_literal(&error,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,
            "Choose a participation matching the QSO time, ATV mode and band, or select No contest.");
        else if (prepare_manual_reports(entry,row,&error)) {
            if (entry->edit_index>=0)
                saved=reception_log_replace(entry->path,entry->edit_index,entry->original,row,&error);
            else saved=reception_log_append(entry->path,row,&error);
        }
        for (int j=0;j<LOG_COLUMNS;++j) g_free(row[j]);
        if (!saved) {
            gtk_label_set_text(GTK_LABEL(entry->error),error->message);
            g_clear_error(&error); return;
        }
        char *message=g_strdup_printf("Reception %s: %s",entry->edit_index>=0 ? "updated" : "logged",entry->path);
        status(entry->app,message); g_free(message);
        logbook_refresh(entry->app);
        dab_view_refresh_tii(&entry->app->dab);
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void uppercase_insert(GtkEditable *editable,const char *text,gint length,gint *position,gpointer data) {
    (void)data;
    g_autofree char *upper=g_ascii_strup(text,length);
    if (!strncmp(text,upper,length<0 ? strlen(upper) : (size_t)length)) return;
    g_signal_stop_emission_by_name(editable,"insert-text");
    gtk_editable_insert_text(editable,upper,-1,position);
}

static void uppercase_entry(GtkWidget *field) {
    g_signal_connect(field,"insert-text",G_CALLBACK(uppercase_insert),NULL);
}

static const int reception_field_order[]={
    LOG_TIME, LOG_FREQUENCY, LOG_SERVICE, LOG_PROVIDER, LOG_MODE, LOG_TII, LOG_SOURCE,
    LOG_SYMBOL_RATE, LOG_BANDWIDTH, LOG_FEC, LOG_RDS_PI, LOG_RDS_PS,
    LOG_HIS_CALLSIGN, LOG_HIS_LOCATOR, LOG_HIS_REPORT, LOG_HIS_SERIAL, LOG_ATV_RX_CODE, LOG_ATV_DIRECTION,
    LOG_ATV_POINTS,
    LOG_MY_CALLSIGN, LOG_MY_LOCATOR, LOG_MY_REPORT, LOG_MY_SERIAL, LOG_EDITION, LOG_TX_CODE, LOG_EMAIL
};
G_STATIC_ASSERT(G_N_ELEMENTS(reception_field_order)==LOG_COLUMNS);

static void update_reception_serial(GtkWidget *widget, ReceptionEntry *entry) {
    if (entry->updating_contest) return;
    entry->updating_contest=TRUE;
    GtkComboBox *choice=GTK_COMBO_BOX(entry->fields[LOG_EDITION]);
    if (widget==GTK_WIDGET(choice)) entry->explicit_contest=TRUE;
    double hz=gtk_spin_button_get_value(GTK_SPIN_BUTTON(entry->frequency))*1e6;
    int band=reception_band(hz);
    char frequency[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_dtostr(frequency,sizeof(frequency),hz);
    int index=contest_band_index(frequency);
    g_autoptr(GDateTime) time=g_date_time_new_from_iso8601(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_TIME])),NULL);
    if (!entry->explicit_contest && entry->contests) {
        g_auto(GStrv) groups=g_key_file_get_groups(entry->contests,NULL);
        const char *match="";
        if (contest_atv_mode(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_MODE])))) {
            for (char **id=groups;*id;++id) if (contest_matches(entry->contests,*id,index,time)) {
                if (*match) { match=""; break; }
                match=*id;
            }
        }
        gtk_combo_box_set_active_id(choice,match);
    }
    const char *id=gtk_combo_box_get_active_id(choice);
    if (!id) id="";
    gtk_widget_set_sensitive(entry->fields[LOG_TX_CODE],*id!=0);
    gtk_widget_set_sensitive(entry->fields[LOG_EMAIL],*id!=0);
    gboolean original=entry->edit_index>=0 && !strcmp(id,entry->original[LOG_EDITION]);
    gboolean same_band=original && index==contest_band_index(entry->original[LOG_FREQUENCY]);
    g_autofree char *code=NULL;
    if (same_band) code=g_strdup(entry->original[LOG_TX_CODE]);
    else if (*id && index>=0 && entry->contests) code=contest_value(entry->contests,id,contest_bands[index].name);
    gboolean changed=g_strcmp0(entry->previous_edition,id)!=0;
    if (changed || index!=entry->previous_band) gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_TX_CODE]),code ? code : "");
    entry->previous_band=index;
    if (changed) {
        g_free(entry->previous_edition); entry->previous_edition=g_strdup(id);
        const int fields[]={LOG_MY_CALLSIGN,LOG_MY_LOCATOR,LOG_EMAIL};
        const char *keys[]={"my_callsign","my_locator","my_email"};
        for (unsigned i=0;i<G_N_ELEMENTS(fields);++i) {
            g_autofree char *value=*id && !original && entry->contests ? contest_value(entry->contests,id,keys[i]) : NULL;
            gtk_entry_set_text(GTK_ENTRY(entry->fields[fields[i]]),value ? value : entry->original[fields[i]]);
        }
    }
    GtkEntry *field=GTK_ENTRY(entry->fields[LOG_MY_SERIAL]);
    if (!*gtk_entry_get_text(field) && entry->serial_history &&
        contest_atv_mode(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_MODE]))) &&
        contest_matches(entry->contests,id,index,time)) {
        g_autofree char *next=reception_next_serial(entry->serial_history,band,id);
        if (next) gtk_entry_set_text(field,next);
    }
    entry->updating_contest=FALSE;
}

static void show_reception_editor(App *a, char **row, int edit_index) {
    if (a->reception_dialog) { gtk_window_present(GTK_WINDOW(a->reception_dialog)); return; }
    ReceptionEntry *entry=g_new0(ReceptionEntry,1);
    entry->app=a; entry->edit_index=edit_index;
    entry->original=g_new0(char *,LOG_COLUMNS+1);
    for (int i=0;i<LOG_COLUMNS;++i) entry->original[i]=g_strdup(row[i] ? row[i] : "");
    if (edit_index<0) {
        const char *keys[]={"my_callsign","my_locator"};
        for (unsigned i=0;i<G_N_ELEMENTS(keys);++i) {
            char *value=g_key_file_get_string(a->config,"logging",keys[i],NULL);
            g_free(entry->original[LOG_MY_CALLSIGN+i]);
            entry->original[LOG_MY_CALLSIGN+i]=value ? value : g_strdup("");
        }
    }
    char *contest_path=NULL;
    entry->contests=contest_load(a,&contest_path,NULL,NULL);
    g_free(contest_path);
    row=entry->original;
    gboolean manual=!strcmp(row[LOG_SOURCE],"manual");
    entry->mode=entry->original[LOG_MODE]; entry->path=reception_log_path(a);
    g_strlcpy(entry->symbol_rate,row[LOG_SYMBOL_RATE],sizeof(entry->symbol_rate));
    g_strlcpy(entry->bandwidth,row[LOG_BANDWIDTH],sizeof(entry->bandwidth));
    g_strlcpy(entry->fec,row[LOG_FEC],sizeof(entry->fec));
    GtkWidget *dialog=gtk_dialog_new_with_buttons(edit_index>=0 ? "Edit reception" : "Log reception",NULL,
        0,"Cancel",GTK_RESPONSE_CANCEL,
        edit_index>=0 ? "Save changes" : "Save reception",GTK_RESPONSE_ACCEPT,NULL);
    gtk_window_set_type_hint(GTK_WINDOW(dialog),GDK_WINDOW_TYPE_HINT_NORMAL);
    g_signal_connect_object(a->window,"destroy",G_CALLBACK(gtk_widget_destroy),dialog,G_CONNECT_SWAPPED);
    a->reception_dialog=dialog;
    g_object_set_data_full(G_OBJECT(dialog),"reception-entry",entry,reception_entry_free);
    GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll,TRUE);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),scroll);
    GtkWidget *form=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
    gtk_container_set_border_width(GTK_CONTAINER(form),12);
    gtk_container_add(GTK_CONTAINER(scroll),form);
    GtkWidget *groups=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,12);
    gtk_box_pack_start(GTK_BOX(form),groups,FALSE,FALSE,0);
    const char *labels[]={"Time (UTC)","Frequency (MHz)","Service name","Provider name","Mode","TII","Source",
        "Symbol rate (baud)","Bandwidth (Hz)","FEC","ATV points (optional)","ATV direction (optional)","My Callsign","My Locator","RDS PI","RDS PS","ATV contestcode",
        "His Callsign","His report","His serial","My report","My serial","His Locator","Contest","My transmitted code","My contest email"};
    GtkWidget *grid=NULL;
    gboolean station_fields=FALSE;
    int line=0;
    for (int position=0;position<LOG_COLUMNS;++position,++line) {
        int i=reception_field_order[position];
        if (!grid || i==LOG_HIS_CALLSIGN || i==LOG_MY_CALLSIGN) {
            grid=gtk_grid_new();
            gtk_grid_set_row_spacing(GTK_GRID(grid),6);
            gtk_grid_set_column_spacing(GTK_GRID(grid),8);
            gtk_widget_set_valign(grid,GTK_ALIGN_START);
            gtk_box_pack_start(GTK_BOX(groups),grid,TRUE,TRUE,0);
            station_fields=i!=LOG_TIME;
            line=0;
        }
        GtkWidget *field;
        if (i==LOG_FREQUENCY) {
            field=gtk_spin_button_new_with_range(0,1000000,.000001);
            gtk_spin_button_set_digits(GTK_SPIN_BUTTON(field),6);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(field),g_ascii_strtod(row[i],NULL)/1e6);
        } else if (i==LOG_EDITION) {
            field=gtk_combo_box_text_new();
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(field),"","No contest");
            GList *cells=gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(field));
            if (cells) g_object_set(cells->data,"ellipsize",PANGO_ELLIPSIZE_END,"max-width-chars",32,NULL);
            g_list_free(cells);
            contest_add_saved(GTK_COMBO_BOX_TEXT(field),entry->contests);
            if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(field),row[i])) {
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(field),row[i],row[i]);
                gtk_combo_box_set_active_id(GTK_COMBO_BOX(field),row[i]);
            }
        } else if (i==LOG_ATV_DIRECTION) {
            field=gtk_combo_box_text_new();
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(field),"Not specified");
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(field),"ONE-WAY");
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(field),"TWO-WAY");
            gtk_combo_box_set_active(GTK_COMBO_BOX(field),!strcmp(row[i],"ONE-WAY") ? 1 : !strcmp(row[i],"TWO-WAY") ? 2 : 0);
        } else {
            field=gtk_entry_new();
            if (reception_station_field(i)) uppercase_entry(field);
            gtk_entry_set_text(GTK_ENTRY(field),row[i]);
            if (manual && (i==LOG_HIS_REPORT || i==LOG_MY_REPORT)) {
                if (edit_index<0) gtk_entry_set_text(GTK_ENTRY(field),"B");
                gtk_widget_set_tooltip_text(field,"ATV report: B0 to B5");
            }
            if (station_fields) gtk_entry_set_width_chars(GTK_ENTRY(field),10);
            if (i==LOG_ATV_RX_CODE) {
                gtk_entry_set_input_purpose(GTK_ENTRY(field),GTK_INPUT_PURPOSE_DIGITS);
                gtk_entry_set_placeholder_text(GTK_ENTRY(field),"4 digits (optional)");
                GtkWidget *sum=gtk_label_new(NULL);
                gtk_label_set_width_chars(GTK_LABEL(sum),7);
                gtk_label_set_xalign(GTK_LABEL(sum),0);
                gtk_grid_attach(GTK_GRID(grid),sum,2,line,1,1);
                g_signal_connect_object(field,"changed",G_CALLBACK(update_atv_code_sum),sum,0);
                update_atv_code_sum(GTK_ENTRY(field),GTK_LABEL(sum));
            }
            if (i==LOG_SOURCE) gtk_editable_set_editable(GTK_EDITABLE(field),FALSE);
        }
        entry->fields[i]=field;
        GtkWidget *label=gtk_label_new(labels[i]);
        gtk_widget_set_halign(label,GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid),label,0,line,1,1);
        gtk_widget_set_hexpand(field,TRUE); gtk_grid_attach(GTK_GRID(grid),field,1,line,1,1);
    }
    entry->service=entry->fields[LOG_SERVICE]; entry->provider=entry->fields[LOG_PROVIDER];
    entry->frequency=entry->fields[LOG_FREQUENCY]; entry->points=entry->fields[LOG_ATV_POINTS];
    entry->direction=entry->fields[LOG_ATV_DIRECTION];
    entry->explicit_contest=edit_index>=0;
    entry->serial_history=reception_log_read(entry->path,NULL);
    update_reception_serial(NULL,entry);
    g_signal_connect(entry->fields[LOG_EDITION],"changed",G_CALLBACK(update_reception_serial),entry);
    g_signal_connect(entry->fields[LOG_TIME],"changed",G_CALLBACK(update_reception_serial),entry);
    g_signal_connect(entry->fields[LOG_MODE],"changed",G_CALLBACK(update_reception_serial),entry);
    g_signal_connect(entry->frequency,"value-changed",G_CALLBACK(update_reception_serial),entry);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry->points),"Leave empty for ordinary reception");
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry->fields[LOG_TII]),"DAB only, when known");
    const char *hint=!strcmp(row[LOG_SOURCE],"manual") ? "Adjust the UTC time and tuning settings as needed." :
        !strcmp(row[LOG_SOURCE],"file") ? "IQ replay: time is the logging time, not the original reception time." :
        g_str_has_prefix(row[LOG_MODE],"WBFM") ? "PI and PS are captured when you click Log. Dots mark missing PS characters." :
        !strcmp(row[LOG_SOURCE],"linrad") ? "Check the frequency against Linrad. Service and provider together identify the station." :
        "Service and provider together identify the station. Complete missing names before saving.";
    GtkWidget *help=gtk_label_new(hint);
    gtk_label_set_line_wrap(GTK_LABEL(help),TRUE); gtk_label_set_max_width_chars(GTK_LABEL(help),70);
    gtk_box_pack_start(GTK_BOX(form),help,FALSE,FALSE,0);
    entry->error=gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(entry->error),TRUE); gtk_label_set_max_width_chars(GTK_LABEL(entry->error),70);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),entry->error,FALSE,FALSE,0);
    g_signal_connect(dialog,"response",G_CALLBACK(reception_response),entry);
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(dialog)));
    int natural_width;
    gtk_widget_get_preferred_width(form,NULL,&natural_width);
    GtkWidget *owner=edit_index>=0 && a->logbook_dialog ? a->logbook_dialog : a->window;
    GdkWindow *owner_window=gtk_widget_get_window(owner);
    GdkRectangle work={0,0,1024,768};
    if (owner_window) {
        GdkMonitor *monitor=gdk_display_get_monitor_at_window(gtk_widget_get_display(owner),owner_window);
        if (monitor) gdk_monitor_get_workarea(monitor,&work);
    }
    int width=work.width>0 ? work.width : 1024;
    int height=work.height>0 ? work.height : 768;
    int opening_width=MIN(natural_width+32,width-32);
    int form_height,controls_height;
    gtk_widget_get_preferred_height_for_width(form,MAX(1,opening_width-32),NULL,&form_height);
    gtk_widget_get_preferred_height(dialog,NULL,&controls_height);
    gtk_window_set_default_size(GTK_WINDOW(dialog),opening_width,
        MIN(MAX(620,form_height+controls_height),height-64));
    gtk_widget_show_all(dialog);
}

static void new_reception_editor(App *a, gboolean manual, char *service, char *provider, char *pi, char *ps) {
    char rate[32], frequency[G_ASCII_DTOSTR_BUF_SIZE];
    double hz=a->standard==4 ? dab_frequency(a) : moon_center(a)+effective_offset(a);
    g_ascii_formatd(frequency,sizeof(frequency),"%.0f",hz);
    g_snprintf(rate,sizeof(rate),"%d",a->sr);
    const char *fec=(a->standard>=3 || hardware_ts_source(a)) ? "auto" : fecs[a->fec];
    char *rtl_code=NULL;
    if (manual && a->source==SOURCE_RTL_DVBT) {
        rtl_code=g_key_file_get_string(a->config,"rtl_dvbt","code-rate",NULL);
        if (rtl_code) fec=rtl_code;
    } else if (manual && a->source==SOURCE_MT_EXPRESS) {
        const char *code=(a->standard ? mt_s2_codes : mt_s1_codes)[mt_code_index(a)];
        const char *rate_part=strchr(code,' ');
        if (rate_part) fec=rate_part+1;
    } else if (!manual && a->decoder_view.status_time &&
        g_get_monotonic_time()-a->decoder_view.status_time<2*G_USEC_PER_SEC &&
        (a->decoder_view.status.locks & (DECODER_FEC | DECODER_TS)) && a->decoder_view.status.fec[0])
        fec=a->decoder_view.status.fec;
    GDateTime *now=g_date_time_new_now_utc();
    char *timestamp=g_date_time_format(now,"%Y-%m-%dT%H:%M:%S.%fZ");
    char *row[LOG_COLUMNS+1]={
        [LOG_TIME]=timestamp, [LOG_FREQUENCY]=frequency, [LOG_MODE]=(char *)standards[a->standard],
        [LOG_SOURCE]=manual ? "manual" : (char *)sources[a->source],
        [LOG_SERVICE]=service, [LOG_PROVIDER]=provider, [LOG_RDS_PI]=pi, [LOG_RDS_PS]=ps,
        [LOG_FEC]=(char *)fec, [LOG_SYMBOL_RATE]=a->standard<2 ? rate : "",
        [LOG_BANDWIDTH]=a->standard>=2 ? rate : ""
    };
    show_reception_editor(a,row,-1);
    g_free(timestamp); g_date_time_unref(now); g_free(rtl_code);
}

static void show_reception_log(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    if (a->reception_dialog) { gtk_window_present(GTK_WINDOW(a->reception_dialog)); return; }
    if (!a->running || a->stopping) return;
    char service[128]="", provider[128]="";
    /* Capture the selected service, tuning and decoder parameters at the click. */
    if (a->scatter_backend) {
        TsInfoSnapshot snapshot={0};
        ts_info_backend_snapshot(a->scatter_backend->information,&snapshot);
        for (unsigned i=0;i<snapshot.count;++i) if (snapshot.services[i].id==snapshot.selected) {
            g_strlcpy(service,snapshot.services[i].name,sizeof(service));
            g_strlcpy(provider,snapshot.services[i].provider,sizeof(provider)); break;
        }
        ts_info_snapshot_clear(&snapshot);
    } else if (a->decoder_view.status_time &&
               g_get_monotonic_time()-a->decoder_view.status_time<2*G_USEC_PER_SEC &&
               (a->decoder_view.status.locks & DECODER_SERVICE)) {
        g_strlcpy(service,a->decoder_view.status.service,sizeof(service));
        g_strlcpy(provider,a->decoder_view.status.provider,sizeof(provider));
    }
    if (a->standard==4) {
        const char *ensemble=dab_view_text(&a->dab,"radio_ensemble");
        if (!*ensemble) ensemble=dab_view_text(&a->dab,"ensemble");
        g_strlcpy(service,ensemble,sizeof(service));provider[0]=0;
    }
    char pi[5]="", ps[sizeof(a->decoder_view.wbfm_report.rds.ps)*4+1]="";
    if (broadcast_radio(a)) {
        const RdsInfo *r=&a->decoder_view.wbfm_report.rds;
        if (r->pi) {
            g_snprintf(pi,sizeof(pi),"%04X",r->pi);
            char *out=ps;
            for (unsigned i=0;i<MIN(r->ps_length,sizeof(r->ps));++i)
                out+=g_unichar_to_utf8(rds_character(r->ps[i]),out);
            *out=0;
        }
    }
    new_reception_editor(a,FALSE,service,provider,pi,ps);
}

enum { LOGBOOK_FREQUENCY=LOG_COLUMNS, LOGBOOK_ROW_INDEX, LOGBOOK_STATION, LOGBOOK_EDITION_NAME, LOGBOOK_COLUMNS };

static void logbook_refresh(App *a) {
    if (!a->logbook_dialog) return;
    char *path=reception_log_path(a);
    GError *error=NULL;
    GPtrArray *rows=reception_log_read(path,&error);
    g_autofree char *contest_path=NULL;
    g_autoptr(GKeyFile) contests=contest_load(a,&contest_path,NULL,NULL);
    gtk_list_store_clear(a->logbook_store);
    if (rows) {
        for (unsigned i=0;i<rows->len;++i) {
            char **row=g_ptr_array_index(rows,i);
            GtkTreeIter iter;
            gtk_list_store_append(a->logbook_store,&iter);
            for (int j=0;j<LOG_COLUMNS;++j)
                gtk_list_store_set(a->logbook_store,&iter,j,row[j],-1);
            g_autofree char *title=contests && g_key_file_has_group(contests,row[LOG_EDITION]) ? contest_title(contests,row[LOG_EDITION]) : g_strdup(row[LOG_EDITION]);
            gtk_list_store_set(a->logbook_store,&iter,LOGBOOK_EDITION_NAME,title,LOGBOOK_FREQUENCY,g_ascii_strtod(row[LOG_FREQUENCY],NULL),
                LOGBOOK_ROW_INDEX,i,LOGBOOK_STATION,*row[LOG_HIS_CALLSIGN] ? row[LOG_HIS_CALLSIGN] : row[LOG_SERVICE],-1);
        }
    }
    char *message=rows ? g_strdup_printf("%u receptions · %s",rows->len,path) : g_strdup(error->message);
    gtk_label_set_text(GTK_LABEL(a->logbook_message),message);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(a->logbook_dialog),1,rows && rows->len);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(a->logbook_dialog),2,rows && rows->len);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(a->logbook_dialog),4,rows && rows->len);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(a->logbook_dialog),6,rows && rows->len);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(a->logbook_dialog),7,rows && rows->len);
    g_free(message); g_clear_error(&error); g_free(path);
    if (rows) g_ptr_array_unref(rows);
}

static GPtrArray *logbook_rows(App *a, gboolean selected) {
    GPtrArray *rows=g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    GtkTreeModel *model=GTK_TREE_MODEL(a->logbook_store);
    GtkTreeSelection *selection=gtk_tree_view_get_selection(GTK_TREE_VIEW(a->logbook_view));
    GtkTreeIter iter;
    gboolean valid=gtk_tree_model_get_iter_first(model,&iter);
    while (valid) {
        if (!selected || gtk_tree_selection_iter_is_selected(selection,&iter)) {
            char **row=g_new0(char *,LOG_COLUMNS+1);
            for (int j=0;j<LOG_COLUMNS;++j) gtk_tree_model_get(model,&iter,j,&row[j],-1);
            g_ptr_array_add(rows,row);
        }
        valid=gtk_tree_model_iter_next(model,&iter);
    }
    return rows;
}

static void logbook_edit(App *a) {
    GtkTreeModel *model=GTK_TREE_MODEL(a->logbook_store);
    GtkTreeSelection *selection=gtk_tree_view_get_selection(GTK_TREE_VIEW(a->logbook_view));
    GList *paths=gtk_tree_selection_get_selected_rows(selection,NULL);
    if (g_list_length(paths)!=1) {
        gtk_label_set_text(GTK_LABEL(a->logbook_message),"Select exactly one reception to edit.");
    } else {
        GtkTreeIter iter;
        if (gtk_tree_model_get_iter(model,&iter,paths->data)) {
            char *row[LOG_COLUMNS+1]={0}; guint index;
            for (int j=0;j<LOG_COLUMNS;++j) gtk_tree_model_get(model,&iter,j,&row[j],-1);
            gtk_tree_model_get(model,&iter,LOGBOOK_ROW_INDEX,&index,-1);
            show_reception_editor(a,row,index);
            for (int j=0;j<LOG_COLUMNS;++j) g_free(row[j]);
        }
    }
    g_list_free_full(paths,(GDestroyNotify)gtk_tree_path_free);
}

static void logbook_activated(GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column, gpointer data) {
    (void)column;
    GtkTreeSelection *selection=gtk_tree_view_get_selection(view);
    gtk_tree_selection_unselect_all(selection); gtk_tree_selection_select_path(selection,path);
    logbook_edit(data);
}

#include "contest_logbook.h"

static void logbook_response(GtkDialog *dialog, gint response, gpointer data) {
    App *a=data;
    if (response==5) {
        new_reception_editor(a,TRUE,NULL,NULL,NULL,NULL);
        return;
    }
    if (response==4) { logbook_edit(a); return; }
    if (response==3) { logbook_refresh(a); return; }
    if (response==7) { contest_review(a,TRUE); return; }
    if (response!=1 && response!=2 && response!=6) { gtk_widget_hide(GTK_WIDGET(dialog)); return; }
    GPtrArray *rows=response==6 ? contest_review(a,FALSE) : logbook_rows(a,response==1);
    if (!rows) return;
    if (!rows->len) {
        gtk_label_set_text(GTK_LABEL(a->logbook_message),"Select one or more reception rows first.");
        g_ptr_array_unref(rows); return;
    }
    GtkWidget *chooser=gtk_file_chooser_dialog_new("Export reception log in ADIF",GTK_WINDOW(dialog),
        GTK_FILE_CHOOSER_ACTION_SAVE,"Cancel",GTK_RESPONSE_CANCEL,"Export",GTK_RESPONSE_ACCEPT,NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(chooser),TRUE);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(chooser),TRUE);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(chooser),a->directory);
    GDateTime *now=g_date_time_new_now_utc();
    char *stamp=g_date_time_format(now,"%Y%m%dT%H%M%SZ");
    char *name=g_strdup_printf("reception-%s-%s.adi",stamp,response==6 ? "contest" : response==1 ? "selected" : "all");
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(chooser),name);
    GtkFileFilter *filter=gtk_file_filter_new();
    gtk_file_filter_set_name(filter,"ADIF (*.adi, *.adif)");
    gtk_file_filter_add_pattern(filter,"*.adi"); gtk_file_filter_add_pattern(filter,"*.adif");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(chooser),filter);
    if (gtk_dialog_run(GTK_DIALOG(chooser))==GTK_RESPONSE_ACCEPT) {
        char *path=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser)), *log_path=reception_log_path(a);
        GError *error=NULL;
        gboolean ok=path && reception_log_export(path,log_path,rows,&error);
        char *message=ok ? g_strdup_printf("Exported %u receptions: %s",rows->len,path) :
            g_strdup(error ? error->message : "Choose a local export file.");
        gtk_label_set_text(GTK_LABEL(a->logbook_message),message);
        g_free(message); g_clear_error(&error); g_free(path); g_free(log_path);
    }
    gtk_widget_destroy(chooser);
    g_free(name); g_free(stamp); g_date_time_unref(now); g_ptr_array_unref(rows);
}

static void show_logbook(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    if (!a->logbook_dialog) {
        a->logbook_dialog=gtk_dialog_new_with_buttons("RX log",GTK_WINDOW(a->window),
            GTK_DIALOG_DESTROY_WITH_PARENT,"Add Manual",5,"Edit selected",4,"Refresh",3,"Export selected ADIF",1,
            "Export all ADIF",2,"Link contest QSOs",7,"Export contest ADIF",6,"Close",GTK_RESPONSE_CLOSE,NULL);
        gtk_window_set_default_size(GTK_WINDOW(a->logbook_dialog),900,450);
        GtkWidget *box=gtk_dialog_get_content_area(GTK_DIALOG(a->logbook_dialog));
        gtk_container_set_border_width(GTK_CONTAINER(box),10);
        GType types[LOGBOOK_COLUMNS];
        for (int i=0;i<LOG_COLUMNS;++i) types[i]=G_TYPE_STRING;
        types[LOGBOOK_FREQUENCY]=G_TYPE_DOUBLE;
        types[LOGBOOK_ROW_INDEX]=G_TYPE_UINT;
        types[LOGBOOK_STATION]=G_TYPE_STRING;
        types[LOGBOOK_EDITION_NAME]=G_TYPE_STRING;
        a->logbook_store=gtk_list_store_newv(LOGBOOK_COLUMNS,types);
        a->logbook_view=gtk_tree_view_new_with_model(GTK_TREE_MODEL(a->logbook_store));
        g_object_unref(a->logbook_store); /* owned by the view */
        const char *columns[]={"Time (UTC)","Frequency (Hz)","Callsign / Service name","Provider name","Mode","TII","Source",
            "SR (baud)","BW (Hz)","FEC","ATV points","ATV direction","My Callsign","My Locator","RDS PI","RDS PS","ATV contestcode",
        "His Callsign","His report","His serial","My report","My serial","His Locator","Contest","My transmitted code","My contest email"};
        for (int position=0;position<LOG_COLUMNS;++position) {
            int i=reception_field_order[position];
            GtkCellRenderer *cell=gtk_cell_renderer_text_new();
            int displayed=i==LOG_EDITION ? LOGBOOK_EDITION_NAME : i==LOG_SERVICE ? LOGBOOK_STATION : i;
            GtkTreeViewColumn *column=gtk_tree_view_column_new_with_attributes(columns[i],cell,"text",displayed,NULL);
            gtk_tree_view_column_set_resizable(column,TRUE);
            gtk_tree_view_column_set_sort_column_id(column,i==LOG_FREQUENCY ? LOGBOOK_FREQUENCY : displayed);
            gtk_tree_view_append_column(GTK_TREE_VIEW(a->logbook_view),column);
        }
        gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(a->logbook_view)),GTK_SELECTION_MULTIPLE);
        g_signal_connect(a->logbook_view,"row-activated",G_CALLBACK(logbook_activated),a);
        gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(a->logbook_store),LOG_TIME,GTK_SORT_DESCENDING);
        GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL);
        gtk_widget_set_vexpand(scroll,TRUE); gtk_widget_set_hexpand(scroll,TRUE);
        gtk_container_add(GTK_CONTAINER(scroll),a->logbook_view);
        gtk_box_pack_start(GTK_BOX(box),scroll,TRUE,TRUE,0);
        a->logbook_message=gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(a->logbook_message),0);
        gtk_label_set_selectable(GTK_LABEL(a->logbook_message),TRUE);
        gtk_label_set_line_wrap(GTK_LABEL(a->logbook_message),TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(a->logbook_message),100);
        gtk_box_pack_start(GTK_BOX(box),a->logbook_message,FALSE,FALSE,8);
        g_signal_connect(a->logbook_dialog,"response",G_CALLBACK(logbook_response),a);
        g_signal_connect(a->logbook_dialog,"delete-event",G_CALLBACK(gtk_widget_hide_on_delete),NULL);
    }
    logbook_refresh(a);
    gtk_widget_show_all(a->logbook_dialog);
    gtk_window_present(GTK_WINDOW(a->logbook_dialog));
}

static void usb_source_refresh(App *a) {
    const char *section=sources[a->source];
    double center=g_key_file_get_double(a->config,section,"frequency",NULL)
        +g_key_file_get_double(a->config,section,"lo_offset",NULL);
    double rate=g_key_file_get_double(a->config,section,"sample_rate",NULL);
    usb_receiver_source(a->usb_receiver,center,rate,!hardware_ts_source(a) && a->running && !a->stopping);
}
static const char *const monitor_api_modes[]={
    [MONITOR_USB]="usb", [MONITOR_FM]="fm", [MONITOR_FM_DATA]="fm-data"
};
static void monitor_refresh(App *a) {
    a->iq_view.usb_enabled=usb_receiver_running(a->usb_receiver);
    a->iq_view.monitor_mode=usb_receiver_mode(a->usb_receiver);
    a->iq_view.usb_frequency=usb_receiver_frequency(a->usb_receiver);
    gtk_widget_set_sensitive(a->usb_port,!a->iq_view.usb_enabled);
    gtk_widget_queue_draw(a->iq_view.area);
}
static void usb_toggled(GtkToggleButton *button, gpointer data) {
    App *a=data;
    gboolean active=gtk_toggle_button_get_active(button);
    MonitorMode mode=GTK_WIDGET(button)==a->fm_data_toggle ? MONITOR_FM_DATA :
        GTK_WIDGET(button)==a->fm_toggle ? MONITOR_FM : MONITOR_USB;
    MonitorMode previous=usb_receiver_mode(a->usb_receiver);
    if (active) {
        usb_source_refresh(a);
        GError *error=NULL;
        gboolean ok=usb_receiver_set_mode(a->usb_receiver,mode);
        if (!ok) g_set_error_literal(&error,G_FILE_ERROR,G_FILE_ERROR_INVAL,
            "The selected channel does not fit in the IQ spectrum; adjust monitor frequency or input sample rate.");
        if (ok) {
            char *host=setting(a,"usb","tci_bind"), *device=setting(a,"usb","audio_device");
            unsigned port=gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->usb_port));
            ok=usb_receiver_start(a->usb_receiver,host,port,device,&error);
            g_free(host); g_free(device);
        }
        if (!ok) {
            usb_receiver_set_mode(a->usb_receiver,previous);
            g_signal_handlers_block_by_func(button,usb_toggled,a);
            gtk_toggle_button_set_active(button,FALSE);
            g_signal_handlers_unblock_by_func(button,usb_toggled,a);
            gtk_label_set_text(GTK_LABEL(a->usb_status),error->message);
            status(a,error->message); g_clear_error(&error); monitor_refresh(a); return;
        }
        /* Switch DSP in the existing receiver. Keep the speaker, TCI clients
         * and DVB processes alive while changing modulation. */
        GtkWidget *buttons[]={a->usb_toggle,a->fm_toggle,a->fm_data_toggle};
        for (unsigned i=0;i<G_N_ELEMENTS(buttons);++i) {
            GtkWidget *other=buttons[i];
            if (other==GTK_WIDGET(button)) continue;
            g_signal_handlers_block_by_func(other,usb_toggled,a);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(other),FALSE);
            g_signal_handlers_unblock_by_func(other,usb_toggled,a);
        }
    } else {
        usb_receiver_stop(a->usb_receiver);
        gtk_label_set_text(GTK_LABEL(a->usb_status),"USB / FM / FM-DATA off");
    }
    monitor_refresh(a);
    gtk_widget_set_tooltip_text(a->usb_toggle,"USB (U) · 3 kHz · Page Up / Page Down: -100 / +100 Hz");
    gtk_widget_set_tooltip_text(a->fm_toggle,"FM (F) · 12.5 kHz · Page Up / Page Down: -2.5 / +2.5 kHz");
    gtk_widget_set_tooltip_text(a->fm_data_toggle,"FM-DATA (D) · 20 kHz · flat audio · Page Up / Page Down: -2.5 / +2.5 kHz");
}
static void tci_level_changed(GtkSpinButton *spin, gpointer data) {
    App *a=data;
    int db=gtk_spin_button_get_value_as_int(spin);
    usb_receiver_set_tci_level(a->usb_receiver,db);
    g_key_file_set_integer(a->config,"usb","tci_level_db",db);
}
static void usb_port_changed(GtkSpinButton *spin, gpointer data) {
    App *a=data;
    g_key_file_set_integer(a->config,"usb","tci_port",gtk_spin_button_get_value_as_int(spin));
}
static void usb_tune(App *a, double frequency) {
    if (!a->usb_receiver) return;
    usb_source_refresh(a);
    if (!usb_receiver_tune(a->usb_receiver,frequency)) {
        status(a,"Monitor tuning limit reached within the current IQ spectrum"); return;
    }
    a->iq_view.usb_frequency=frequency;
    gtk_widget_queue_draw(a->iq_view.area);
}
static void usb_tune_step(App *a, int direction) {
    usb_source_refresh(a);
    double step=usb_receiver_mode(a->usb_receiver)==MONITOR_USB ? 100 : 2500;
    usb_tune(a,usb_receiver_frequency(a->usb_receiver)+direction*step);
}

static gboolean usb_spectrum_clicked(GtkWidget *widget, GdkEventButton *event, gpointer data) {
    App *a=data;
    if (!usb_receiver_running(a->usb_receiver) || event->type!=GDK_BUTTON_PRESS || event->button!=1 ||
        (event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK))) return FALSE;
    /* Use the same plot bounds and displayed frequency scale as iq_view_draw.
     * Axes, waterfall and overlaid controls do not select a USB frequency. */
    double left=65, right=gtk_widget_get_allocated_width(widget)-40;
    double height=gtk_widget_get_allocated_height(widget), top=height/2+25, bottom=height-30;
    double rate=a->iq_view.rate;
    if (!isfinite(event->x) || !isfinite(event->y) || !isfinite(rate) || rate<=0 ||
        right<=left || bottom<=top || event->x<left || event->x>right || event->y<top || event->y>bottom)
        return FALSE;
    double frequency=a->iq_view.center-rate/2+(event->x-left)/(right-left)*rate;
    usb_tune(a,round(frequency));
    return TRUE;
}

static gboolean tuning_key(GtkWidget *widget, GdkEventKey *event, gpointer data) {
    App *a = data; (void)widget;
    if (event->state & (GDK_CONTROL_MASK | GDK_SUPER_MASK)) return FALSE;
    if (event->state & GDK_MOD1_MASK) {
        switch (gdk_keyval_to_lower(event->keyval)) {
        case GDK_KEY_i: show_config(NULL,a); return TRUE;
        case GDK_KEY_m: show_mode(NULL,a); return TRUE;
        case GDK_KEY_r: show_renderer(NULL,a); return TRUE;
        case GDK_KEY_t: show_tci(NULL,a); return TRUE;
        case GDK_KEY_l: show_diagnostics(NULL,a); return TRUE;
        case GDK_KEY_a: show_about(NULL,a); return TRUE;
        default: return FALSE;
        }
    }
    switch (gdk_keyval_to_lower(event->keyval)) {
    case GDK_KEY_minus: case GDK_KEY_KP_Subtract:
    case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add: {
        if (!a->framestack_depth || a->stopping || !framestack_available(a)) return FALSE;
        GtkWidget *focus=gtk_window_get_focus(GTK_WINDOW(a->window));
        if (GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus)) return FALSE;
        int step=event->keyval==GDK_KEY_minus || event->keyval==GDK_KEY_KP_Subtract ? -1 : 1;
        GtkSpinButton *spin=GTK_SPIN_BUTTON(a->framestack_depth);
        gtk_spin_button_set_value(spin,gtk_spin_button_get_value_as_int(spin)+step);
        return TRUE;
    }
    case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up:
        usb_tune_step(a,-1); return TRUE;
    case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down:
        usb_tune_step(a,1); return TRUE;
    case GDK_KEY_u:
        if (a->usb_toggle) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->usb_toggle),
            !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
        return TRUE;
    case GDK_KEY_f:
        if (a->fm_toggle) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fm_toggle),
            !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_toggle)));
        return TRUE;
    case GDK_KEY_d:
        if (a->fm_data_toggle) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fm_data_toggle),
            !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_data_toggle)));
        return TRUE;
    case GDK_KEY_m:
        video_view_set_muted(&a->video_view, !a->video_view.muted);
        if (a->wbfm_mute && !g_file_set_contents(a->wbfm_mute,a->video_view.muted ? "1" : "0",1,NULL))
            status(a,"Cannot change receiver mute");
        usb_receiver_set_muted(a->usb_receiver,a->video_view.muted);
        if (a->standard==4) dab_view_mute(&a->dab,a->video_view.muted);
        return TRUE;
    case GDK_KEY_r:
        if (a->running && !a->stopping && a->scatter && a->scatter_backend) {
            scatter_backend_reset(a->scatter_backend);
            scatter_view_reset(&a->scatter_view);
            status(a, "TSscatterFix reset; waiting for new TS data.");
        }
        return TRUE;
    case GDK_KEY_q: {
        GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(a->window));
        if (GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus)) return FALSE;
        gtk_window_close(GTK_WINDOW(a->window));
        return TRUE;
    }
    case GDK_KEY_p: save_screenshot(a); return TRUE;
    default: break;
    }
    if (event->keyval == GDK_KEY_w || event->keyval == GDK_KEY_W) { save_settings(a); return TRUE; }
    if (event->keyval == GDK_KEY_bracketleft) { filter_step(a, -1); return TRUE; }
    if (event->keyval == GDK_KEY_bracketright) { filter_step(a, 1); return TRUE; }
    /* Up/down remain dedicated SDR gain controls. */
    if (event->keyval == GDK_KEY_Up || event->keyval == GDK_KEY_KP_Up) {
        if (hardware_source(a)) gain_step(a,1);
        return hardware_source(a);
    }
    if (event->keyval == GDK_KEY_Down || event->keyval == GDK_KEY_KP_Down) {
        if (hardware_source(a)) gain_step(a,-1);
        return hardware_source(a);
    }
    if (!hardware_source(a) && a->source!=SOURCE_MT_EXPRESS) return FALSE;
    /* Handle before GTK propagates to focused entries: plain arrows tune
     * throughout this window; modified arrows retain normal editing behavior. */
    if (event->keyval == GDK_KEY_Left || event->keyval == GDK_KEY_KP_Left) { tune_step(a, -1); return TRUE; }
    if (event->keyval == GDK_KEY_Right || event->keyval == GDK_KEY_KP_Right) { tune_step(a, 1); return TRUE; }
    return FALSE;
}

static void input_fields_visible(App *a) {
    gboolean iq=!hardware_ts_source(a);
    if (a->mt_scan) gtk_widget_set_visible(a->mt_scan,a->source==SOURCE_MT_EXPRESS);
    const int iq_rows[]={1,2,5,7};
    for (unsigned i=0;i<G_N_ELEMENTS(iq_rows);++i) {
        int row=iq_rows[i];
        gtk_widget_set_visible(gtk_grid_get_child_at(GTK_GRID(a->hardware),0,row),iq);
        if (row!=1) gtk_widget_set_visible(gtk_grid_get_child_at(GTK_GRID(a->hardware),1,row),iq);
    }
    gtk_label_set_text(GTK_LABEL(gtk_grid_get_child_at(GTK_GRID(a->hardware),0,4)),
        iq ? "SDR / IF (kHz)" : "Receive frequency (kHz)");
    gboolean fixed_rate=a->source==3 || a->source==SOURCE_RTLSDR || a->source==SOURCE_FCDPP || a->source==SOURCE_AIRSPYR2;
    gtk_widget_set_visible(a->rate_box,iq && !fixed_rate);
    gtk_widget_set_visible(a->sdriq_rate_box,fixed_rate);
}

static int find_choice(const char *value, const char **choices, unsigned count) {
    if (choices==standards && !strcmp(value,"WBFM")) return STANDARD_WBFM;
    for (unsigned i=0; i<count; ++i) if (!strcmp(value,choices[i])) return (int)i;
    return -1;
}

static int choice(const char *value, const char **choices, int n, const char *name) {
    int index=find_choice(value,choices,n);
    if (index>=0) return index;
    fatal("Invalid %s: %s", name, value);
}

static void populate_rates(App *a);
static void populate_fecs(App *a);
static void standard_changed(GtkWidget *widget, gpointer data);

static void mt_fields_refresh(App *a) {
    if (!a->mt_mode) return;
    a->mt_loading=TRUE;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mt_scan),mt_setting(a,"scan")!=0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_mode),a->standard);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->mt_rate),a->sr);
    for (unsigned i=0;i<G_N_ELEMENTS(mt_loop_keys);++i)
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->mt_loop[i]),mt_setting(a,mt_loop_keys[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_detector[0]),mt_setting(a,"detector1"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_detector[1]),mt_setting(a,"detector2"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mt_dx),mt_setting(a,"dx_relock")!=0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->mt_search),mt_setting(a,"search_khz"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_input),mt_setting(a,"input_b"));
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(a->mt_code));
    unsigned count=a->standard ? G_N_ELEMENTS(mt_s2_codes) : G_N_ELEMENTS(mt_s1_codes);
    for (unsigned i=0;i<count;++i)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->mt_code),(a->standard ? mt_s2_codes : mt_s1_codes)[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_code),mt_code_index(a));
    a->mt_loading=FALSE;
}
static void mt_changed(GtkWidget *widget, gpointer data) {
    App *a=data;
    if (a->mt_loading || a->source!=SOURCE_MT_EXPRESS) return;
    if (widget==a->mt_scan) {
        uint32_t command=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(widget)) ? MT_SCAN_ON : MT_SCAN_OFF;
        if (a->running) {
            ssize_t sent;
            do { sent=write(a->tune_fd,&command,sizeof(command)); } while (sent<0 && errno==EINTR);
            if (sent!=sizeof(command)) {
                a->mt_loading=TRUE;
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(widget),mt_setting(a,"scan")!=0);
                a->mt_loading=FALSE;
                status(a,"MT scan command could not be sent");
                return;
            }
        }
        g_key_file_set_integer(a->config,"mt_express","scan",command);
        a->iq_view.rows=0;
        return;
    }
    if (a->running) return;
    for (unsigned i=0;i<G_N_ELEMENTS(mt_loop_keys);++i) {
        if (widget!=a->mt_loop[i]) continue;
        g_key_file_set_integer(a->config,"mt_express",mt_loop_keys[i],gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(widget)));
        refresh_preview(a);
        return;
    }
    if (widget==a->mt_detector[0] || widget==a->mt_detector[1]) {
        g_key_file_set_integer(a->config,"mt_express",widget==a->mt_detector[0] ? "detector1" : "detector2",
                               gtk_combo_box_get_active(GTK_COMBO_BOX(widget)));
    } else if (widget==a->mt_dx) {
        g_key_file_set_integer(a->config,"mt_express","dx_relock",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(widget)));
    } else if (widget==a->mt_mode) {
        a->standard=gtk_combo_box_get_active(GTK_COMBO_BOX(widget));
        g_key_file_set_integer(a->config,"mt_express","standard",a->standard+1);
        g_signal_handlers_block_by_func(a->standard_box,standard_changed,a);
        select_standard(a->standard_box,a->standard);
        g_signal_handlers_unblock_by_func(a->standard_box,standard_changed,a);
        mt_fields_refresh(a);
        populate_fecs(a);
    } else if (widget==a->mt_rate) {
        a->sr=gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(widget));
        g_key_file_set_integer(a->config,"mt_express","symbol_rate",a->sr);
    } else if (widget==a->mt_search)
        g_key_file_set_integer(a->config,"mt_express","search_khz",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(widget)));
    else
        g_key_file_set_integer(a->config,"mt_express",widget==a->mt_input ? "input_b" :
            a->standard ? "s2_modcod" : "s1_rate",gtk_combo_box_get_active(GTK_COMBO_BOX(widget)));
    refresh_preview(a);
}
/* Apply FM-ATV defaults on an explicit mode/input change. Subsequent edits
 * to the input rate (e.g. a narrow monochrome channel) remain available. */
static void fmatv_input_defaults(App *a) {
    const char *section=sources[a->source];
    if (!analog_tv(a) || !hardware_source(a)) return;
    int rate=g_key_file_get_integer(a->config,section,"sample_rate",NULL);
    if ((a->source==1 || a->source==2 || a->source==SOURCE_LIME || a->source==SOURCE_PLUTO) && rate<12000000)
        g_key_file_set_integer(a->config,section,"sample_rate",20000000);
    else if ((rx_rsp(section) || a->source==SOURCE_AIRSPYR2) && rate<8000000)
        g_key_file_set_integer(a->config,section,"sample_rate",a->source==SOURCE_AIRSPYR2 ? 10000000 : 8000000);
    if (g_key_file_get_double(a->config,section,"filter_bandwidth",NULL)<FMATV_MIN_BANDWIDTH_HZ)
        g_key_file_set_boolean(a->config,section,"filter_enabled",FALSE);
}

static void source_changed(GtkWidget *widget, gpointer data) {
    App *a = data;
    if (a->running) return;
    int previous_source=a->source;
    gboolean previous_ts=hardware_ts_source(a);
    a->source = gtk_combo_box_get_active(GTK_COMBO_BOX(a->source_box));
    if (previous_source!=a->source) fmatv_input_defaults(a);
    gboolean knucker=knucker_source(a);
    gtk_widget_set_sensitive(a->standard_box,!hardware_ts_source(a));
    if (hardware_ts_source(a) && widget==a->source_box) {
        if (!previous_ts) {
            a->before_hardware_ts.standard=a->standard;
            a->before_hardware_ts.sr=a->sr;
            a->before_hardware_ts.fec=a->fec;
            a->before_hardware_ts.gi=a->gi;
            a->before_hardware_ts.constellation=a->constellation;
            a->before_hardware_ts.valid=TRUE;
        }
        a->standard=terrestrial_ts_source(a) ? 2 : 1; a->constellation=0; a->fec=0; a->gi=3;
        if (terrestrial_ts_source(a)) a->sr=g_key_file_get_integer(a->config,sources[a->source],"bandwidth",NULL);
        else { mt_load_mode(a); mt_fields_refresh(a); }
        g_signal_handlers_block_by_func(a->standard_box,standard_changed,a);
        select_standard(a->standard_box,a->standard);
        g_signal_handlers_unblock_by_func(a->standard_box,standard_changed,a);
        populate_rates(a); populate_fecs(a);
    } else if (previous_ts && !hardware_ts_source(a)) {
        if (a->before_hardware_ts.valid) {
            a->standard=a->before_hardware_ts.standard;
            a->sr=a->before_hardware_ts.sr;
            a->constellation=a->before_hardware_ts.constellation;
            a->fec=a->before_hardware_ts.fec;
            a->gi=a->before_hardware_ts.gi;
            g_signal_handlers_block_by_func(a->standard_box,standard_changed,a);
            select_standard(a->standard_box,a->standard);
            g_signal_handlers_unblock_by_func(a->standard_box,standard_changed,a);
            g_signal_handlers_block_matched(a->gi_box,G_SIGNAL_MATCH_DATA,0,0,NULL,NULL,a);
            gtk_combo_box_set_active(GTK_COMBO_BOX(a->gi_box),a->gi);
            g_signal_handlers_unblock_matched(a->gi_box,G_SIGNAL_MATCH_DATA,0,0,NULL,NULL,a);
            a->before_hardware_ts.valid=FALSE;
        }
        populate_rates(a); populate_fecs(a);
    }
    const char *section = sources[a->source];
    if (a->standard==4 && hardware_source(a)) store_dab_tuning(a);
    if (widget==a->source_box && a->standard!=4 && converter_ranges_active(a)) store_converter_tuning(a,moon_center(a));
    if (widget == a->source_box)
        gtk_widget_set_tooltip_text(a->frequency_box,knucker ? knucker_frequency_range : NULL);
    gboolean ranges=a->standard!=4 && converter_ranges_active(a);
    gtk_label_set_text(GTK_LABEL(gtk_grid_get_child_at(GTK_GRID(a->hardware),0,4)),
        ranges ? "Receive RF (kHz)" : "SDR / IF (kHz)");
    if (hardware_ts_source(a)) {
        if (widget == a->source_box) {
            g_signal_handlers_block_by_func(a->frequency_box,source_changed,a);
            gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->frequency_box),0);
            gtk_spin_button_set_range(GTK_SPIN_BUTTON(a->frequency_box),knucker ? KNUCKER_MIN_KHZ : a->source==SOURCE_RTL_DVBT ? rx_frequency_min("rtlsdr")/1000 : 144000,
                knucker ? KNUCKER_MAX_KHZ : a->source==SOURCE_RTL_DVBT ? rx_frequency_max("rtlsdr")/1000 : 2450000);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),
                g_key_file_get_double(a->config,section,"frequency",NULL)/1000);
            g_signal_handlers_unblock_by_func(a->frequency_box,source_changed,a);
        } else if (widget==a->frequency_box)
            g_key_file_set_double(a->config,section,"frequency",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(widget))*1000.0);
    } else if (widget == a->source_box) {
        g_signal_handlers_block_by_func(a->format_box, source_changed, a);
        char *fmt = setting(a, section, "format");
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->format_box), !strcmp(fmt, "u8")); g_free(fmt);
        g_signal_handlers_unblock_by_func(a->format_box, source_changed, a);
        g_signal_handlers_block_by_func(a->rate_box, source_changed, a);
        g_signal_handlers_block_by_func(a->frequency_box, source_changed, a);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(a->frequency_box),
            ranges ? 0 : rx_frequency_min(section)/1000.0, ranges ? 1e9 : rx_frequency_max(section)/1000.0);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->frequency_box), 3);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(a->rate_box), a->source == SOURCE_PLUTO ? 2083334 : a->source == SOURCE_AIRSPYR2 ? 2500000 : a->source == SOURCE_AIRSPYHF ? 1000 : rx_rsp(sources[a->source]) ? 62500 : a->source == SOURCE_LIME ? LIME_RX_MIN_RATE : a->source == SOURCE_FCDPP ? FUNCUBE_RATE : a->source == SOURCE_RTLSDR ? 225001 : a->source == SOURCE_AFEDRI ? 48000 : a->source == 3 ? 8138 : a->source == 1 ? 2000000 : 1,
                                  a->source == SOURCE_PLUTO ? 61440000 : a->source == SOURCE_AIRSPYR2 ? 10000000 : a->source == SOURCE_AIRSPYHF ? 768000 : rx_rsp(sources[a->source]) ? 10000000 : a->source == SOURCE_LIME ? LIME_RX_MAX_RATE : a->source == SOURCE_FCDPP ? FUNCUBE_RATE : a->source == SOURCE_RTLSDR ? 3200000 : a->source == SOURCE_AFEDRI ? 2400000 : a->source == 3 ? 196078 : a->source == 1 ? 20000000 : a->source == 2 ? 61440000 : 100000000);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->rate_box),
            integer_setting(a, section, "sample_rate", 1, 100000000));
        if (a->source == 3 || a->source == SOURCE_RTLSDR || a->source == SOURCE_FCDPP || a->source == SOURCE_AIRSPYR2) {
            g_signal_handlers_block_by_func(a->sdriq_rate_box, source_changed, a);
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(a->sdriq_rate_box));
            const int *rates = a->source == SOURCE_AIRSPYR2 ? airspyr2_rates : a->source == SOURCE_FCDPP ? funcube_rates : a->source == SOURCE_RTLSDR ? rtlsdr_rates : sdriq_rates;
            size_t count = a->source == SOURCE_AIRSPYR2 ? G_N_ELEMENTS(airspyr2_rates) : a->source == SOURCE_FCDPP ? G_N_ELEMENTS(funcube_rates) : a->source == SOURCE_RTLSDR ? G_N_ELEMENTS(rtlsdr_rates) : G_N_ELEMENTS(sdriq_rates);
            int configured = g_key_file_get_integer(a->config, section, "sample_rate", NULL);
            gboolean found = FALSE;
            for (size_t i = 0; i < count; ++i) {
                char *id = g_strdup_printf("%d", rates[i]);
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(a->sdriq_rate_box), id, id);
                g_free(id); found |= rates[i] == configured;
            }
            if (!found) {
                char *id = g_strdup_printf("%d", configured);
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(a->sdriq_rate_box), id, id); g_free(id);
            }
            char *rate_id = setting(a, section, "sample_rate");
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->sdriq_rate_box), rate_id); g_free(rate_id);
            g_signal_handlers_unblock_by_func(a->sdriq_rate_box, source_changed, a);
        }
        if (hardware_source(a)) {
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), (ranges ? moon_center(a) : g_key_file_get_double(a->config, section, "frequency", NULL)) / 1000.0);
        }
        g_signal_handlers_unblock_by_func(a->rate_box, source_changed, a);
        g_signal_handlers_unblock_by_func(a->frequency_box, source_changed, a);
    } else {
        g_key_file_set_string(a->config, section, "format", gtk_combo_box_get_active(GTK_COMBO_BOX(a->format_box)) ? "u8" : "s16");
        g_key_file_set_integer(a->config, section, "sample_rate", (a->source == 3 || a->source == SOURCE_RTLSDR || a->source == SOURCE_FCDPP || a->source == SOURCE_AIRSPYR2) ?
            atoi(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box))) :
            gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->rate_box)));
        if (hardware_source(a)) {
            if (a->standard==4) store_dab_tuning(a);
            else if (ranges) store_converter_tuning(a,round(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->frequency_box))*1000));
            else g_key_file_set_double(a->config, section, "frequency", gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->frequency_box)) * 1000.0);
        }
    }
    input_fields_visible(a);
    gtk_widget_set_sensitive(a->frequency_box, a->standard!=4 && (hardware_source(a) || hardware_ts_source(a)));
    gtk_widget_set_sensitive(a->format_box, a->source!=SOURCE_FILE && !hardware_ts_source(a));
    if (a->hardware_stack) gtk_stack_set_visible_child_name(GTK_STACK(a->hardware_stack), section);
    if (a->file_path) file_controls_refresh(a);
    tuning_refresh(a);
    filter_refresh(a);
    refresh_preview(a);
    power_refresh(a);
}

static void selection_changed(GtkWidget *widget, gpointer data) {
    App *a = data; (void)widget;
    if (a->running) return;
    if (a->source==SOURCE_RTL_DVBT && widget==a->sr_box) {
        int index=gtk_combo_box_get_active(GTK_COMBO_BOX(widget));
        if (index<0 || index>2) return;
        a->sr=(index+6)*1000000;
        g_key_file_set_integer(a->config,"rtl_dvbt","bandwidth",a->sr);
        refresh_preview(a);
    }
    if (hardware_ts_source(a)) return;
    char *sr = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(a->sr_box));
    if (!sr) return;
    a->sr = a->standard==STANDARD_AVM ? avm_bandwidth[a->avm_profile] : atoi(sr);
    g_free(sr);
    const char *fec_id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->fec_box));
    if (!fec_id) return;
    a->fec = atoi(fec_id);
    a->gi = gtk_combo_box_get_active(GTK_COMBO_BOX(a->gi_box));
    a->scatter = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->scatter_box));
    a->renderer = gtk_combo_box_get_active(GTK_COMBO_BOX(a->renderer_box));
    refresh_preview(a);
}

static void scatter_changed(GtkWidget *widget, gpointer data) {
    App *a=data;
    if (a->stopping) {
        g_signal_handlers_block_by_func(widget, scatter_changed, a);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(widget),a->scatter);
        g_signal_handlers_unblock_by_func(widget, scatter_changed, a);
        return;
    }
    a->scatter = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(widget));
    scatter_backend_set_enabled(a->scatter_backend, a->scatter);
    scatter_view_reset(&a->scatter_view);
    scatter_refresh(a);
    /* Do not rebuild stages while their PIDs/process groups are live. */
    char *text = describe(a);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->preview)), text, -1);
    g_free(text);
}

static void knucker_bandwidth_changed(GtkWidget *widget, gpointer data) {
    App *a=data;
    if (!knucker_source(a) || a->running) return;
    (void)widget;
    int index=gtk_combo_box_get_active(GTK_COMBO_BOX(a->knucker_band));
    if (index < 0) return;
    gtk_widget_set_visible(a->knucker_bw,index == 0);
    a->sr=1000*(index ? knucker_wide_khz[index-1] : gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->knucker_bw)));
    g_key_file_set_integer(a->config,"knucker","bandwidth",a->sr);
    refresh_preview(a);
}

static void populate_rates(App *a) {
    if (a->standard==STANDARD_AVM || direct_audio(a)) { a->sr=channel_bandwidth(a); return; }
    if (analog_tv(a)) return;
    gtk_widget_set_visible(a->sr_box,!hardware_ts_source(a) || a->source==SOURCE_RTL_DVBT);
    if (a->knucker_bw_row) gtk_widget_set_visible(a->knucker_bw_row,knucker_source(a));
    if (a->source==SOURCE_MT_EXPRESS) {
        gtk_label_set_text(GTK_LABEL(a->sr_label),"MT Express settings in Input");
        gtk_widget_set_sensitive(a->gi_box,FALSE);
        return;
    }
    if (a->source==SOURCE_RTL_DVBT) {
        gtk_label_set_text(GTK_LABEL(a->sr_label),"BW (MHz)");
        g_signal_handlers_block_by_func(a->sr_box,selection_changed,a);
        gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(a->sr_box));
        for (int mhz=6;mhz<=8;mhz++) {
            char label[8]; g_snprintf(label,sizeof(label),"%d",mhz);
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->sr_box),label);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),a->sr/1000000-6);
        g_signal_handlers_unblock_by_func(a->sr_box,selection_changed,a);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->gi_box),3);
        gtk_widget_set_sensitive(a->gi_box,FALSE);
        return;
    }
    if (knucker_source(a)) {
        gtk_label_set_text(GTK_LABEL(a->sr_label),"BW (kHz)");
        g_signal_handlers_block_by_func(a->knucker_bw,knucker_bandwidth_changed,a);
        int index=knucker_band_index(a->sr);
        g_signal_handlers_block_by_func(a->knucker_band,knucker_bandwidth_changed,a);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->knucker_band),index);
        g_signal_handlers_unblock_by_func(a->knucker_band,knucker_bandwidth_changed,a);
        if (index == 0) gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->knucker_bw),a->sr/1000);
        gtk_widget_set_visible(a->knucker_bw,index == 0);
        g_signal_handlers_unblock_by_func(a->knucker_bw,knucker_bandwidth_changed,a);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->gi_box),3);
        gtk_widget_set_sensitive(a->gi_box,FALSE);
        return;
    }
    if (a->sr_label) gtk_label_set_text(GTK_LABEL(a->sr_label), a->standard >= 2 ? "BW (Hz)" : "Symbol rate (sym/s)");
    const int *rates = a->standard == 4 ? dab_rates : a->standard == 3 ? t2_rates : a->standard == 2 ? terrestrial_rates : sat_rates;
    int count = a->standard >= 3 ? 1 : a->standard == 2 ? (int)G_N_ELEMENTS(terrestrial_rates) : (int)G_N_ELEMENTS(sat_rates), active = -1;
    g_signal_handlers_block_by_func(a->sr_box, selection_changed, a);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(a->sr_box));
    int default_index = 0;
    for (int i = 0; i < count; ++i) {
        if (a->standard < 2 && rates[i] == 125000) default_index = i;
        char *label = g_strdup_printf("%d", rates[i]);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->sr_box), label); g_free(label);
        if (rates[i] == a->sr) active = i;
    }
    if (active < 0 && a->standard < 3 && a->source==SOURCE_FILE && a->sr>0) {
        char *label=g_strdup_printf("%d",a->sr);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->sr_box),label); g_free(label);
        active=count;
    }
    if (active < 0) active = default_index;
    if (active<count) a->sr = rates[active];
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box), active);
    if (a->standard >= 3) { a->gi=3; gtk_combo_box_set_active(GTK_COMBO_BOX(a->gi_box),3); }
    gtk_widget_set_sensitive(a->gi_box, a->standard == 2);
    g_signal_handlers_unblock_by_func(a->sr_box, selection_changed, a);
}

/* Keep an incompatible saved selection visible so the user can correct it;
 * prevent choosing physically impossible rates from the popup. Start and CLI
 * validation use the same bandwidth calculation, including zero offset. */
static void rate_cell_data(GtkCellLayout *layout, GtkCellRenderer *cell,
        GtkTreeModel *model, GtkTreeIter *iter, gpointer data) {
    (void)layout; App *a=data;
    char *label=NULL;
    gtk_tree_model_get(model,iter,0,&label,-1);
    double width=label ? g_ascii_strtod(label,NULL)*(a->standard >= 2 ? 1 : 1.35) : NAN;
    gboolean valid=(!hardware_source(a) && receiver_offset(a)==0) || rx_bandwidth_fits(sources[a->source],
        g_key_file_get_double(a->config,sources[a->source],"sample_rate",NULL),receiver_offset(a),width);
    g_object_set(cell,"sensitive",valid,NULL);
    g_free(label);
}

static void constellation_changed(GtkWidget *widget, gpointer data);
static void populate_fecs(App *a) {
    g_signal_handlers_block_by_func(a->fec_box, selection_changed, a);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(a->fec_box));
    if (!valid_fec(a, a->fec)) a->fec = a->standard == 1 && a->constellation ? 1 : 0;
    for (int i = 0; i < (int)G_N_ELEMENTS(fecs); ++i) {
        if (!valid_fec(a, i)) continue;
        char *id = g_strdup_printf("%d", i);
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(a->fec_box), id, hardware_ts_source(a) ? "auto" : a->standard == 4 ? "auto (FIC)" : a->standard == 3 ? "auto (L1)" : fecs[i]);
        if (i == a->fec) gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), id);
        g_free(id);
    }
    gtk_widget_set_sensitive(a->fec_box, a->standard < 3 && !hardware_ts_source(a));
    g_signal_handlers_block_by_func(a->constellation_box, constellation_changed, a);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(a->constellation_box));
    if (hardware_ts_source(a)) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->constellation_box),"auto");
    else if (a->standard == 3) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->constellation_box),"auto (L1)");
    else for (unsigned i=0;i<G_N_ELEMENTS(constellations);++i)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->constellation_box),constellations[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->constellation_box),a->standard == 1 ? a->constellation : 0);
    g_signal_handlers_unblock_by_func(a->constellation_box, constellation_changed, a);
    if (a->t2_plp_box) gtk_widget_set_sensitive(a->t2_plp_box, a->standard == 3);
    if (a->t2_gpu_box) gtk_widget_set_sensitive(a->t2_gpu_box, a->standard == 3);
    if (a->bonding_box) gtk_widget_set_sensitive(a->bonding_box,a->standard==2);
    gtk_widget_set_sensitive(a->constellation_box, a->standard == 1 && !hardware_ts_source(a));
    if (a->ldpc_mode_box) {
        gboolean software_s2=a->standard==1 && !hardware_ts_source(a);
        gboolean soft=gtk_combo_box_get_active(GTK_COMBO_BOX(a->ldpc_mode_box))==0;
        gtk_widget_set_sensitive(a->ldpc_mode_box,software_s2);
        gtk_widget_set_sensitive(a->ldpc_workers_box,software_s2 && soft);
        gtk_widget_set_sensitive(a->ldpc_latency_box,software_s2 && soft);
#ifndef _WIN32
        gtk_widget_set_sensitive(a->s2_gpu_box,software_s2 && soft);
#endif
        gtk_widget_set_sensitive(a->s2_acquisition_box,software_s2);
    }
    g_signal_handlers_unblock_by_func(a->fec_box, selection_changed, a);
}

static void constellation_changed(GtkWidget *widget, gpointer data) {
    App *a = data;
    if (a->running) return;
    a->constellation = gtk_combo_box_get_active(GTK_COMBO_BOX(widget));
    populate_fecs(a); refresh_preview(a);
}

static void t2_plp_changed(GtkWidget *widget, gpointer data) {
    App *a = data;
    g_key_file_set_integer(a->config,"dvbt2","plp",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(widget)));
    refresh_preview(a);
}
static void t2_gpu_changed(GtkWidget *widget, gpointer data) {
    App *a = data;
    g_key_file_set_boolean(a->config,"dvbt2","gpu_ldpc",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(widget)));
    refresh_preview(a);
}
static void standard_changed(GtkWidget *widget, gpointer data) {
    App *a=data;
    const char *id=gtk_combo_box_get_active_id(GTK_COMBO_BOX(widget));
    if (!id) return;
    a->standard=choice(id,standards,G_N_ELEMENTS(standards),"standard");
    if (a->standard != 1) a->constellation = 0;
    if (a->standard >= 3) a->gi = 3;
    if (a->standard==4) {
        const char *section=sources[a->source];
        if (hardware_source(a)) {
            g_key_file_set_double(a->config,section,"lo_offset",0);
            store_dab_tuning(a);
            g_key_file_set_boolean(a->config,section,"filter_enabled",FALSE);
            double minimum=a->source==2 ? 4000000 : 2048000;
            if (g_key_file_get_double(a->config,section,"sample_rate",NULL)<minimum)
                g_key_file_set_double(a->config,section,"sample_rate",(a->source==2 || a->source==SOURCE_PLUTO) ? 4096000 : a->source==SOURCE_AIRSPYR2 ? 2500000 : 2048000);
        }
        tuning_refresh(a);
    }
    populate_rates(a); populate_fecs(a);
    fmatv_input_defaults(a);
    if (a->standard>=4 && a->source_box) source_changed(a->source_box,a);
    else if (a->frequency_box && converter_ranges_active(a)) {
        store_converter_tuning(a,moon_center(a));
        source_changed(a->source_box,a);
    } else if (a->frequency_box) {
        // Leaving DAB refreshes presentation without reselecting the source
        // or changing its sample rate or hardware settings.
        gtk_widget_set_sensitive(a->frequency_box,hardware_source(a));
        if (hardware_source(a)) {
            g_signal_handlers_block_by_func(a->frequency_box,source_changed,a);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),
                g_key_file_get_double(a->config,sources[a->source],"frequency",NULL)/1000.0);
            g_signal_handlers_unblock_by_func(a->frequency_box,source_changed,a);
        }
    }
    tuning_refresh(a);
    refresh_preview(a);
    // GTK grows a window for newly shown fields but retains its old size when
    // they disappear. Request the minimum; GTK enforces the visible content's
    // requisition, including the dialog buttons and window decorations.
    if (a->mode_dialog) gtk_window_resize(GTK_WINDOW(a->mode_dialog),1,1);
}
static void power_clicked(GtkWidget *w, gpointer data) {
    (void)w; App *a = data;
    if (a->stopping) return;
    if (a->running) stop_pipeline(a); else start_pipeline(a);
    power_refresh(a);
}
static gboolean window_close(GtkWidget *w, GdkEvent *event, gpointer data) {
    (void)w; (void)event; App *a = data; a->closing = TRUE;
    if (a->running) stop_pipeline(a); else gtk_main_quit();
    return TRUE;
}
static gboolean exit_signal(gpointer data) {
    App *a = data; a->closing = TRUE;
    if (a->running) stop_pipeline(a);
    else if (a->headless) g_main_loop_quit(a->loop);
    else gtk_main_quit();
    return G_SOURCE_CONTINUE;
}

static const char *switch_program(App *a, guint16 service) {
    if (!a->running || a->stopping || a->standard==4 || a->renderer!=RENDER_EMBEDDED ||
        !a->video_view.active || !a->scatter_backend)
        return "Program selection requires active DVB reception with the embedded player";
    TsInfoSnapshot snapshot = {0};
    ts_info_backend_snapshot(a->scatter_backend->information, &snapshot);
    gboolean found = FALSE;
    for (unsigned i = 0; i < snapshot.count; ++i) if (snapshot.services[i].id == service) found = TRUE;
    ts_info_snapshot_clear(&snapshot);
    if (!found) return "Service ID is absent from the current program list";
    GError *error = NULL;
    if (!video_view_select_program(&a->video_view, service, &error)) {
        status(a, error->message); g_clear_error(&error);
        stop_pipeline(a);
        return "The player could not switch programs";
    }
    ts_info_backend_select(a->scatter_backend->information, service);
    a->information.next_tick = 0;
    ts_info_view_tick(&a->information, a->scatter_backend->information);
    return NULL;
}

static void select_program(guint16 service, gpointer data) {
    switch_program(data, service);
}

static const char *hdmi_menu_side(App *a) {
    if (!a->hdmi_menu || !gtk_revealer_get_reveal_child(GTK_REVEALER(a->hdmi_menu))) return "off";
    return gtk_widget_get_halign(a->hdmi_menu)==GTK_ALIGN_END ? "right" : "left";
}

static void update_hdmi_menu(App *a) {
    if (!a->hdmi_menu || !gtk_revealer_get_reveal_child(GTK_REVEALER(a->hdmi_menu))) return;
    gint64 now=g_get_monotonic_time();
    if (now<a->hdmi_menu_refresh) return;
    a->hdmi_menu_refresh=now+250000;
    DecoderView *v=&a->decoder_view;
    gboolean fresh=a->standard!=4 && a->running && !a->stopping && v->status_time &&
        now-v->status_time<2*G_USEC_PER_SEC;
    gboolean satellite=a->standard<2;
    double db=satellite ? v->status.mer_db : v->status.snr_db;
    char quality[32]="—";
    if (fresh && isfinite(db)) g_snprintf(quality,sizeof(quality),"%.1f dB",db);
    gboolean service=fresh && v->service_valid;
    char *text=g_strdup_printf("%.6f MHz\n%s\n%s   %d %s\nFEC   %s%s%s\n%s   %s\nProvider   %s\nService   %s",
        configured_channel_hz(a)/1e6,standards[a->standard],satellite ? "SR" : "BW",a->sr,
        satellite ? "sym/s" : "Hz",fresh && *v->status.fec ? v->status.fec : "—",
        satellite ? "" : "\nGI   ", satellite ? "" : fresh && *v->status.guard ? v->status.guard : "—",
        satellite ? "MER" : "SNR",quality,service && *v->selected_provider ? v->selected_provider : "—",
        service && *v->selected_service ? v->selected_service : "—");
    if (g_strcmp0(gtk_label_get_text(GTK_LABEL(a->hdmi_menu_label)),text))
        gtk_label_set_text(GTK_LABEL(a->hdmi_menu_label),text);
    g_free(text);

    const TsInfoSnapshot *catalog=&a->information.snapshot;
    unsigned count=a->running && !a->stopping && a->standard!=4 && a->scatter_backend ? catalog->count : 0;
    guint16 playing=a->video_view.active && a->video_view.local_display ? a->video_view.program : 0;
    GString *list=g_string_new("<b>Programs</b>");
    /* Keep the playing service visible even on a multiplex with many services. */
    for (int pass=0;pass<2;++pass) {
        for (unsigned i=0;i<count;++i) {
            const TsInfoService *service=&catalog->services[i];
            gboolean selected=playing && service->id==playing;
            if (selected!=(pass==0)) continue;
            if (selected) g_string_append(list,"\n<span foreground='#76ef97'><b>▶ ");
            else g_string_append_c(list,'\n');
            g_string_append_printf(list,"%u  ",service->id);
            char *name=g_markup_escape_text(*service->name ? service->name : "Unknown name",-1);
            g_string_append(list,name);
            g_free(name);
            if (selected) g_string_append(list,"</b></span>");
        }
    }
    if (!count) g_string_append(list,"\n—");
    if (g_strcmp0(gtk_label_get_label(GTK_LABEL(a->hdmi_programs)),list->str))
        gtk_label_set_markup(GTK_LABEL(a->hdmi_programs),list->str);
    g_string_free(list,TRUE);
}

static gboolean refresh_network_info(gpointer data) {
    App *a = data;
    if (a->network_dialog) {
        char *text = status_http_network_info(a->status_http);
        if (g_strcmp0(gtk_label_get_text(GTK_LABEL(a->network_label)), text))
            gtk_label_set_text(GTK_LABEL(a->network_label), text);
        if (a->network_overlay)
            gtk_label_set_text(GTK_LABEL(a->network_overlay), text);
        g_free(text);
    }
    return G_SOURCE_CONTINUE;
}

static void network_dialog_destroyed(GtkWidget *dialog, gpointer data) {
    (void)dialog;
    App *a = data;
    a->network_dialog = a->network_label = NULL;
    g_clear_handle_id(&a->network_refresh_timer, g_source_remove);
    if (a->network_overlay) gtk_widget_hide(a->network_overlay);
}

static void set_network_info_visible(App *a, gboolean visible) {
    if (!visible) {
        if (a->network_dialog) gtk_widget_destroy(a->network_dialog);
        return;
    }
    if (!a->network_dialog) {
        a->network_dialog = gtk_dialog_new_with_buttons("Network information", GTK_WINDOW(a->window),
            GTK_DIALOG_DESTROY_WITH_PARENT, "_Close", GTK_RESPONSE_CLOSE, NULL);
        a->network_label = gtk_label_new(NULL);
        gtk_label_set_selectable(GTK_LABEL(a->network_label), TRUE);
        gtk_label_set_xalign(GTK_LABEL(a->network_label), 0);
        GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(a->network_dialog));
        gtk_container_set_border_width(GTK_CONTAINER(content), 16);
        gtk_box_pack_start(GTK_BOX(content), a->network_label, TRUE, TRUE, 0);
        g_signal_connect_swapped(a->network_dialog, "response", G_CALLBACK(gtk_widget_destroy), a->network_dialog);
        g_signal_connect(a->network_dialog, "destroy", G_CALLBACK(network_dialog_destroyed), a);
        a->network_refresh_timer = g_timeout_add_seconds(5, refresh_network_info, a);
    }
    refresh_network_info(a);
    gtk_widget_show_all(a->network_dialog);
    gtk_window_present(GTK_WINDOW(a->network_dialog));
    if (a->network_overlay) gtk_widget_show(a->network_overlay);
}

static void network_info_clicked(GtkButton *button, gpointer data) {
    (void)button;
    App *a = data;
    set_network_info_visible(a, !a->network_dialog);
}

static gboolean hdmi_monitor(App *a,int monitor) {
    if (!video_view_hdmi_monitor(&a->video_view,monitor)) return FALSE;
    if (!monitor || a->hdmi_menu) return TRUE;
    GtkOverlay *overlay=GTK_OVERLAY(a->video_view.hdmi_overlay);
    ts_info_view_add_eit_overlay(&a->information,overlay);
    gtk_overlay_add_overlay(overlay,ts_info_view_create_hdmi_page(&a->information));
    scatter_view_add_hdmi_overlay(&a->scatter_view,overlay);
    a->hdmi_menu=gtk_revealer_new();
    a->hdmi_menu_label=gtk_label_new("");
    GtkWidget *panel=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
    GtkWidget *title=gtk_label_new("Linrad DVB");
    GtkWidget *build_id=gtk_label_new("Build ID: " LINRAD_BUILD_ID);
    gtk_label_set_xalign(GTK_LABEL(build_id),0);
    gtk_label_set_xalign(GTK_LABEL(title),0);
    gtk_container_add(GTK_CONTAINER(a->hdmi_menu),panel);
    gtk_box_pack_start(GTK_BOX(panel),title,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(panel),build_id,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(panel),a->hdmi_menu_label,FALSE,FALSE,0);
    a->hdmi_power=gtk_label_new(NULL);
    gtk_widget_set_name(a->hdmi_power,"hdmi-power");
    gtk_label_set_xalign(GTK_LABEL(a->hdmi_power),0);
    g_object_add_weak_pointer(G_OBJECT(a->hdmi_power),(gpointer *)&a->hdmi_power);
    gtk_box_pack_start(GTK_BOX(panel),a->hdmi_power,FALSE,FALSE,0);
    gtk_revealer_set_transition_duration(GTK_REVEALER(a->hdmi_menu),220);
    g_object_add_weak_pointer(G_OBJECT(a->hdmi_menu),(gpointer *)&a->hdmi_menu);
    gtk_widget_set_halign(a->hdmi_menu,GTK_ALIGN_START);
    gtk_widget_set_valign(a->hdmi_menu,GTK_ALIGN_FILL);
    gtk_label_set_yalign(GTK_LABEL(a->hdmi_menu_label),0);
    gtk_label_set_xalign(GTK_LABEL(a->hdmi_menu_label),0);
    gtk_label_set_width_chars(GTK_LABEL(a->hdmi_menu_label),24);
    gtk_label_set_max_width_chars(GTK_LABEL(a->hdmi_menu_label),32);
    gtk_label_set_line_wrap(GTK_LABEL(a->hdmi_menu_label),TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(a->hdmi_menu_label),PANGO_WRAP_WORD_CHAR);
    GtkCssProvider *style=gtk_css_provider_new();
    gtk_widget_set_name(title,"hdmi-menu-title");
    gtk_widget_set_name(build_id,"hdmi-menu-build");
    gtk_css_provider_load_from_data(style,
        "box { background-color: rgba(0,0,0,0.78); padding: 40px 48px; }"
        "label { color: white; font: 20px Sans; }"
        "#hdmi-menu-title { font-weight: bold; }"
        "#hdmi-menu-build { font-size: 13px; padding-bottom: 6px; border-bottom: 1px solid rgba(255,255,255,0.75); }"
        "#hdmi-programs { font-size: 17px; }"
        "#hdmi-power { padding: 3px 10px; font-size: 17px; font-weight: bold; border-style: solid; border-width: 1px; }"
        ".hdmi-preset { background-color: #373b40; padding: 3px 10px; font-size: 17px; }"
        ".hdmi-preset:selected { background-color: #176c39; color: white; }",
        -1,NULL);
    GtkWidget *styled[]={panel,title,build_id,a->hdmi_menu_label,a->hdmi_power};
    for (unsigned i=0;i<G_N_ELEMENTS(styled);++i)
        gtk_style_context_add_provider(gtk_widget_get_style_context(styled[i]),GTK_STYLE_PROVIDER(style),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    for (unsigned i=0;i<G_N_ELEMENTS(a->hdmi_preset_rows);++i) {
        GtkWidget *row=gtk_label_new(NULL);
        a->hdmi_preset_rows[i]=row;
        gtk_label_set_xalign(GTK_LABEL(row),0);
        gtk_label_set_ellipsize(GTK_LABEL(row),PANGO_ELLIPSIZE_END);
        GtkStyleContext *context=gtk_widget_get_style_context(row);
        gtk_style_context_add_class(context,"hdmi-preset");
        gtk_style_context_add_provider(context,GTK_STYLE_PROVIDER(style),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        gtk_box_pack_start(GTK_BOX(panel),row,FALSE,FALSE,0);
    }
    power_refresh(a);
    GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    a->hdmi_programs=gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(a->hdmi_programs),0);
    gtk_label_set_yalign(GTK_LABEL(a->hdmi_programs),0);
    gtk_label_set_ellipsize(GTK_LABEL(a->hdmi_programs),PANGO_ELLIPSIZE_END);
    gtk_widget_set_name(a->hdmi_programs,"hdmi-programs");
    gtk_style_context_add_provider(gtk_widget_get_style_context(a->hdmi_programs),GTK_STYLE_PROVIDER(style),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    gtk_container_add(GTK_CONTAINER(scroll),a->hdmi_programs);
    gtk_box_pack_start(GTK_BOX(panel),scroll,TRUE,TRUE,0);
    presets_refresh(a);
    g_object_unref(style);
    gtk_overlay_add_overlay(overlay,a->hdmi_menu);
    gtk_widget_show_all(a->hdmi_menu);
    a->network_overlay = gtk_label_new(NULL);
    g_object_add_weak_pointer(G_OBJECT(a->network_overlay), (gpointer *)&a->network_overlay);
    gtk_widget_set_no_show_all(a->network_overlay, TRUE);
    gtk_widget_set_halign(a->network_overlay, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(a->network_overlay, GTK_ALIGN_CENTER);
    GtkCssProvider *network_style = gtk_css_provider_new();
    gtk_css_provider_load_from_data(network_style,
        "label { color: white; background-color: rgba(0,0,0,0.88); padding: 18px 28px; font: bold 28px Sans; }",
        -1, NULL);
    gtk_style_context_add_provider(gtk_widget_get_style_context(a->network_overlay),
        GTK_STYLE_PROVIDER(network_style), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(network_style);
    gtk_overlay_add_overlay(overlay, a->network_overlay);
    gtk_overlay_set_overlay_pass_through(overlay, a->network_overlay, TRUE);
    if (a->network_dialog) {
        refresh_network_info(a);
        gtk_widget_show(a->network_overlay);
    }
    return TRUE;
}

static gboolean decoder_tick(gpointer data) {
    App *a=data;
    if (a->scatter_backend) dsmcc_messages_expire(&a->messages);
    update_hdmi_menu(a);
    if (a->standard==STANDARD_AVM) {
        gboolean receiving=a->running && !a->stopping;
        decoder_view_tick(&a->decoder_view,receiving,standards[a->standard]);
        avm_service_tick(&a->avm_service,receiving);
        gint64 cutoff=g_get_monotonic_time()-3*G_USEC_PER_SEC;
        video_view_hdmi_update(&a->video_view,receiving && a->avm_service.acquired>cutoff,
                               receiving && a->avm_service.valid>cutoff);
        if (receiving && a->video_view.active && video_view_failed(&a->video_view) && !a->replay_eof) {
            a->exit_code=1;
            status(a,"AVM player output failed");
            stop_pipeline(a);
        }
        return G_SOURCE_CONTINUE;
    }
    if (a->standard==STANDARD_DIGINICAM && a->pzn_service) {
        gboolean fresh=pzn_fresh(a);
        int sync=fresh ? a->pzn_sync : 0, audio=fresh ? a->pzn_detected : 0;
        const char *lamp_names[]={"Frame sync","Audio CRC"};
        const gboolean locks[]={sync!=0,audio!=0};
        for (unsigned i=0;i<G_N_ELEMENTS(locks);i++) {
            char markup[96];
            g_snprintf(markup,sizeof(markup),"<span foreground='%s'>●</span> %s",
                       locks[i] ? "#39b54a" : "#888888",lamp_names[i]);
            gtk_label_set_markup(GTK_LABEL(a->pzn_lamps[i]),markup);
        }
        char seq[8],header[12],good[16],bad[16];
        g_snprintf(seq,sizeof(seq),"%u",a->pzn_sequence);
        g_snprintf(header,sizeof(header),"0x%04X",a->pzn_aux);
        g_snprintf(good,sizeof(good),"%u",a->pzn_good);
        g_snprintf(bad,sizeof(bad),"%u",a->pzn_bad);
        char mer[32]="—";
        if (sync && isfinite(a->pzn_mer_db))
            g_snprintf(mer,sizeof(mer),"%.1f dB",a->pzn_mer_db);
        else if (sync && a->pzn_mer_db==INFINITY)
            g_strlcpy(mer,"∞ dB",sizeof(mer));
        const char *values[]={pzn_labels[a->pzn_selection],sync ? pzn_labels[sync] : "—",
            audio && *a->pzn_id ? a->pzn_id : "—",audio ? seq : "—",audio ? header : "—",
            fresh ? good : "—",fresh ? bad : "—",mer};
        for (unsigned i=0;i<G_N_ELEMENTS(values);i++)
            gtk_label_set_text(GTK_LABEL(a->pzn_values[i]),values[i]);
    }
    if (a->standard==STANDARD_NICAM || a->standard==STANDARD_DIGINICAM) {
        decoder_view_tick(&a->decoder_view,a->running && !a->stopping,standards[a->standard]);
        video_view_hdmi_update(&a->video_view,FALSE,FALSE);
        return G_SOURCE_CONTINUE;
    }
    if (broadcast_radio(a)) {
        decoder_view_tick(&a->decoder_view,a->running && !a->stopping,standards[a->standard]);
        return G_SOURCE_CONTINUE;
    }
    if (analog_tv(a)) {
        VideoView *v=&a->video_view;
        g_mutex_lock(&v->mutex);
        gboolean fresh=a->running && !a->stopping && v->ready &&
            g_get_monotonic_time()-v->frame_time < 500000;
        FmatvFieldInfo info=v->analog_info;
        guint64 fields=v->analog_fields;
        gboolean stacking=v->framestack_enabled;
        unsigned depth=v->stack_depth;
        unsigned stacked=stacking && !v->framestack_reset ? v->stack_fields : 0;
        unsigned flags=info.detected;
        g_mutex_unlock(&v->mutex);
        if (a->analog_service.stack) {
            gboolean running=a->running && !a->stopping;
            double rate=g_key_file_get_double(a->config,sources[a->source],"sample_rate",NULL);
            const char *mode=a->standard==STANDARD_AMATV ? "AM - C3F" : fmatv_detector_names[fresh ? info.fm_mode : a->fmatv_detector];
            if (a->standard==STANDARD_AMATV && fresh && (info.enabled&AMATV_CARRIER))
                mode=(flags&AMATV_CARRIER) ? "AM - C3F · Synchronous" : "AM - C3F · Envelope (acquiring)";
            if (a->standard==STANDARD_AMATV && fresh && (info.enabled&AMATV_HYBRID))
                mode=(flags&AMATV_CARRIER) ? "AM - C3F · Hybrid" : "AM - C3F · Hybrid (envelope)";
            GtkLabel *detector=GTK_LABEL(a->analog_service.detector);
            if (strcmp(gtk_label_get_text(detector),mode)) gtk_label_set_text(detector,mode);
            int hz=a->standard==STANDARD_AMATV ? amatv_sound_hz(a) : 0;
            unsigned enabled=hz ? amatv_detectors(rate,fmatv_bandwidth(a),hz) : fmatv_detectors(rate,fmatv_bandwidth(a));
            if (hz && (info.am.sound_100khz*100000!=hz || info.am.secam!=amatv_secam(a)))
                fresh=FALSE;
            if (fresh) enabled &= info.enabled;
            a->analog_service.sound_hz=hz;
            a->analog_service.secam=hz && amatv_secam(a);
            fmatv_service_update(&a->analog_service,running ? enabled | (stacking ? FMATV_STACK : 0) : 0,
                fresh ? flags : 0,fresh ? &info : NULL,running ? fields : 0,running ? stacked : 0,depth);
        }
        video_view_hdmi_update(v,fresh,fresh);
        gint64 second=g_get_real_time()/G_USEC_PER_SEC;
        if (a->analog_service.caption && second!=a->analog_service.caption_second) {
            a->analog_service.caption_second=second;
            GDateTime *utc=g_date_time_new_from_unix_utc(second);
            char *stamp=g_date_time_format(utc,"%Y-%m-%d %H:%M:%S UTC");
            char *call=g_key_file_get_string(a->config,"logging","my_callsign",NULL);
            char *locator=g_key_file_get_string(a->config,"logging","my_locator",NULL);
            char *caption=g_strconcat(stamp,call && *call ? "  " : "",call ? call : "",
                locator && *locator ? "  " : "",locator ? locator : "",NULL);
            gtk_label_set_text(GTK_LABEL(a->analog_service.caption),caption);
            g_free(caption); g_free(call); g_free(locator); g_free(stamp); g_date_time_unref(utc);
        }
        if (a->running && !a->stopping && video_view_failed(v)) {
            a->exit_code=1; status(a,"Analog TV video stream interrupted"); stop_pipeline(a);
        }
        return G_SOURCE_CONTINUE;
    }
    if (a->standard==4) {
        video_view_hdmi_update(&a->video_view,FALSE,FALSE);
        dab_view_tick(&a->dab,a->running && !a->stopping);scatter_refresh(a);
        return G_SOURCE_CONTINUE;
    }
    a->information.eit_utc=a->source==SOURCE_FILE ? (gint64)a->moon_sample_utc : g_get_real_time()/G_USEC_PER_SEC;
    ts_info_view_tick(&a->information, a->running && !a->stopping && a->scatter_backend ?
        a->scatter_backend->information : NULL);
    if (!a->stopping) scatter_view_tick(&a->scatter_view, a->scatter_backend);
    if (a->running && !a->stopping && (video_view_failed(&a->video_view) ||
        (a->scatter_backend && g_atomic_int_get(&a->scatter_backend->relay_failed)))) {
        a->exit_code = 1; status(a, "Video / UDP output failed; check the VLC plugins and received stream.");
        stop_pipeline(a);
    }
    {
        a->decoder_view.selected_service[0]=a->decoder_view.selected_provider[0]=0;
        a->decoder_view.selected_video_codec[0]=a->decoder_view.selected_audio_codec[0]=0;
        a->decoder_view.service_valid=FALSE;
        a->decoder_view.selected_service_id=0;
        if (a->running && !a->stopping && a->scatter_backend) {
            TsInfoSnapshot snapshot={0};
            ts_info_backend_snapshot(a->scatter_backend->information,&snapshot);
            gboolean can_select = a->renderer == RENDER_EMBEDDED && a->video_view.active;
            if (can_select && !a->scatter && snapshot.count) {
                gboolean found = FALSE;
                for (unsigned i = 0; i < snapshot.count; ++i)
                    if (snapshot.services[i].id == a->video_view.program) found = TRUE;
                if (!found) {
                    select_program(snapshot.services[0].id, a);
                    ts_info_snapshot_clear(&snapshot);
                    ts_info_backend_snapshot(a->scatter_backend ? a->scatter_backend->information : NULL, &snapshot);
                }
            }
            program_view_update(&a->programs, &snapshot, a->video_view.program, can_select && !a->stopping);
            g_strlcpy(a->decoder_view.selected_video_codec,snapshot.video_codec,sizeof(a->decoder_view.selected_video_codec));
            g_strlcpy(a->decoder_view.selected_audio_codec,snapshot.audio_codec,sizeof(a->decoder_view.selected_audio_codec));
            for (unsigned i=0;i<snapshot.count;++i) if (snapshot.services[i].id==snapshot.selected) {
                g_strlcpy(a->decoder_view.selected_service,snapshot.services[i].name,sizeof(a->decoder_view.selected_service));
                g_strlcpy(a->decoder_view.selected_provider,snapshot.services[i].provider,sizeof(a->decoder_view.selected_provider));
                a->decoder_view.selected_service_id=snapshot.selected;
                a->decoder_view.service_valid=snapshot.pmt_seen;
            }
            ts_info_snapshot_clear(&snapshot);
        }
    }
    a->decoder_view.rtl_dvbt=a->source==SOURCE_RTL_DVBT;
    a->decoder_view.hardware_ts=hardware_ts_source(a);
    a->decoder_view.mt_expected_khz=a->source==SOURCE_MT_EXPRESS ? configured_channel_hz(a)/1000 : 0;
    if (a->decoder_view.hardware_ts) {
        DecoderStatus *status=&a->decoder_view.status;
        if ((a->batc_receiver || a->source==SOURCE_RTL_DVBT || a->source==SOURCE_MT_EXPRESS) && a->scatter_backend) {
            ScatterBackend *relay=a->scatter_backend;
            g_mutex_lock(&relay->mutex);
            guint64 packets=relay->received_bytes/188;
            status->written_packets=MIN(relay->written_bytes/188,G_MAXUINT32);
            gboolean recent=relay->last_input && g_get_monotonic_time()-relay->last_input<2*G_USEC_PER_SEC;
            g_mutex_unlock(&relay->mutex);
            status->packets=MIN(packets,G_MAXUINT32);
            status->lock_valid|=DECODER_TS;
            if (recent) status->locks|=DECODER_TS; else status->locks&=~DECODER_TS;
        }
        gboolean service=a->decoder_view.service_valid && (status->locks & DECODER_TS) &&
            (!a->batc_receiver || (status->locks & DECODER_OFDM));
        status->lock_valid|=DECODER_SERVICE;
        if (service) status->locks|=DECODER_SERVICE; else status->locks&=~DECODER_SERVICE;
        g_strlcpy(status->service,service ? a->decoder_view.selected_service : "",sizeof(status->service));
        g_strlcpy(status->provider,service ? a->decoder_view.selected_provider : "",sizeof(status->provider));
    }
    decoder_view_tick(&a->decoder_view, a->running && !a->stopping, standards[a->standard]);
    if (a->video_view.hdmi_window) {
        DecoderStatus *s = &a->decoder_view.status;
        gboolean fresh = a->running && !a->stopping && a->decoder_view.status_time &&
            g_get_monotonic_time() - a->decoder_view.status_time < 2 * G_USEC_PER_SEC;
        unsigned locks = fresh ? s->locks : 0;
        if (s->satellite || a->decoder_view.hardware_ts) locks &= s->lock_valid;
        /* Decoded TS can arrive in bursts between demodulator reports. */
        if (a->running && !a->stopping && a->scatter_backend) {
            g_mutex_lock(&a->scatter_backend->mutex);
            gint64 last_ts = a->scatter_backend->last_input;
            g_mutex_unlock(&a->scatter_backend->mutex);
            if (last_ts && g_get_monotonic_time() - last_ts < G_USEC_PER_SEC)
                locks |= DECODER_TS;
        }
        video_view_hdmi_update(&a->video_view, locks & DECODER_OFDM, locks & (DECODER_FEC | DECODER_TS));
    }
    return G_SOURCE_CONTINUE;
}

static void moon_view_refresh(App *a);
static gboolean monitor_tick(gpointer data) {
    App *a = data;
    if (a->moon_dialog && gtk_widget_get_visible(a->moon_dialog) &&
        g_get_monotonic_time()-a->moon_view_tick>=G_USEC_PER_SEC) moon_view_refresh(a);
    if (a->replay_wait_until) replay_countdown_refresh(a);
    presets_refresh(a);
    const char *section = sources[a->source];
    gboolean mt=a->source==SOURCE_MT_EXPRESS;
    if (mt!=a->iq_view.mt_scan) {
        a->iq_view.mt_scan=mt;
        a->iq_view.rows=0;
        if (a->iq_view.area) iq_view_tooltip(&a->iq_view);
        if (a->iq_view.level_buttons[0]) iq_view_level_refresh(&a->iq_view);
    }
    a->iq_view.active = (!hardware_ts_source(a) || (mt && mt_setting(a,"scan"))) && a->running && !a->stopping;
    if (mt && !a->iq_view.active) a->iq_view.rows=0;
    a->iq_view.bandwidth = g_key_file_get_double(a->config, section, "filter_bandwidth", NULL);
    a->iq_view.enabled = g_key_file_get_boolean(a->config, section, "filter_enabled", NULL);
    a->iq_view.receiver_offset = effective_offset(a);
    double center = g_key_file_get_double(a->config, section, "frequency", NULL)
        + g_key_file_get_double(a->config, section, "lo_offset", NULL);
    double rate = g_key_file_get_double(a->config, section, "sample_rate", NULL);
    if (mt) { center=g_key_file_get_double(a->config,section,"frequency",NULL); rate=(MT_SCAN_POINTS-1)*MT_SCAN_STEP_KHZ*1000.0; }
    if (center != a->iq_view.center || rate != a->iq_view.rate) {
        a->iq_view.rows = 0; a->iq_view.last_frame = 0;
    }
    AvmSpectrum *detail=&a->iq_view.avm;
    detail->channel_width=avm_tuning_waterfall(a) ? avm_bandwidth[a->avm_profile] : 0;
    double width=4*detail->channel_width;
    if (!a->iq_view.active || detail->width!=width || detail->shift!=a->iq_view.receiver_offset ||
        detail->rate!=rate || center!=a->iq_view.center) detail->received=0;
    detail->width=width; detail->shift=a->iq_view.receiver_offset; detail->rate=rate;
    a->iq_view.center = center; a->iq_view.rate = rate;
    usb_source_refresh(a);
    a->iq_view.usb_enabled=usb_receiver_running(a->usb_receiver);
    a->iq_view.monitor_mode=usb_receiver_mode(a->usb_receiver);
    a->iq_view.usb_frequency=usb_receiver_frequency(a->usb_receiver);
    if (a->usb_status && usb_receiver_running(a->usb_receiver)) {
        char message[512]; usb_receiver_status(a->usb_receiver,message,sizeof(message));
        gtk_label_set_text(GTK_LABEL(a->usb_status),message);
        MonitorMode mode=a->iq_view.monitor_mode;
        char *tip=g_strdup_printf("%s · Page Up / Page Down: %s\n%s",monitor_name(mode),
            mode==MONITOR_USB ? "-100 / +100 Hz" : "-2.5 / +2.5 kHz",message);
        GtkWidget *button=mode==MONITOR_FM_DATA ? a->fm_data_toggle : mode==MONITOR_FM ? a->fm_toggle : a->usb_toggle;
        gtk_widget_set_tooltip_text(button,tip); g_free(tip);
    }
    SignalMeter *meter=&a->iq_view.meter;
    signal_meter_source(meter,a->source==SOURCE_MT_EXPRESS);
    if (meter->mt) {
        signal_meter_configure(meter,a->running && !a->stopping,FALSE,0,0,center,a->sr);
        double stamp=a->decoder_view.status_time/1e6;
        if (a->decoder_view.mt_valid && stamp>meter->last && g_get_monotonic_time()/1e6-stamp<1.5)
            signal_meter_accumulate(meter,pow(10,a->decoder_view.mt_rf_input_dbm/10.0),stamp);
    }
    iq_view_receive(&a->iq_view);
    return G_SOURCE_CONTINUE;
}

static GtkWidget *combo(GtkWidget *grid, const char *label, int row, const char *const *values, int n, int active) {
    GtkWidget *l = gtk_label_new(label), *box = gtk_combo_box_text_new();
    gtk_widget_set_halign(l, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), l, 0, row, 1, 1); gtk_grid_attach(GTK_GRID(grid), box, 1, row, 1, 1);
    for (int i = 0; i < n; ++i) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(box), values[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(box), active); return box;
}

static GtkWidget *text_panel(GtkWidget *parent, const char *title, int height) {
    GtkWidget *frame = gtk_frame_new(title), *scroll = gtk_scrolled_window_new(NULL, NULL), *view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE); gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE); gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_container_add(GTK_CONTAINER(scroll), view); gtk_container_add(GTK_CONTAINER(frame), scroll);
    gtk_widget_set_size_request(frame, -1, height); gtk_box_pack_start(GTK_BOX(parent), frame, TRUE, TRUE, 0);
    return view;
}

static GtkWidget *spin(GtkWidget *grid, const char *label, int row, double low, double high, double step) {
    GtkWidget *l = gtk_label_new(label), *w = gtk_spin_button_new_with_range(low, high, step);
    gtk_widget_set_halign(l, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), l, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), w, 1, row, 1, 1);
    return w;
}

/* Keep older Linrad-only configuration files usable. */
static void source_defaults(App *a) {
#ifdef HAVE_RTL_DVBT
    char *exe=g_file_read_link("/proc/self/exe",NULL);
    char *dir=exe ? g_path_get_dirname(exe) : g_strdup("build");
    char *helper=g_build_filename(dir,"rtl_dvbt_rx",NULL);
    if (!g_key_file_has_key(a->config,"paths","rtl_dvbt",NULL))
        g_key_file_set_string(a->config,"paths","rtl_dvbt",helper);
    g_free(helper); g_free(dir); g_free(exe);
    const char *rtl_keys[]={"frequency","bandwidth","device"};
    const char *rtl_defaults[]={"436100000","8000000",""};
    for (guint i=0;i<G_N_ELEMENTS(rtl_keys);i++)
        if (!g_key_file_has_key(a->config,"rtl_dvbt",rtl_keys[i],NULL))
            g_key_file_set_string(a->config,"rtl_dvbt",rtl_keys[i],rtl_defaults[i]);
    for (guint i=0;i<G_N_ELEMENTS(rtl_dvbt_options);i++)
        if (!g_key_file_has_key(a->config,"rtl_dvbt",rtl_dvbt_options[i].key,NULL))
            g_key_file_set_string(a->config,"rtl_dvbt",rtl_dvbt_options[i].key,"auto");
#endif
    int emphasis=g_key_file_get_integer(a->config,"wbfm","deemphasis_us",NULL);
    if (!g_key_file_has_key(a->config,"wbfm","deemphasis_us",NULL) ||
        (emphasis!=0 && emphasis!=50 && emphasis!=75))
        g_key_file_set_integer(a->config,"wbfm","deemphasis_us",50);
#ifdef HAVE_MT_EXPRESS
    const char *mt_keys[]={"standard","symbol_rate","input_b","s1_rate","s2_modcod","search_khz","detector1","detector2","scan"};
    for (unsigned i=0;i<G_N_ELEMENTS(mt_loop_keys);++i)
        if (!g_key_file_has_key(a->config,"mt_express",mt_loop_keys[i],NULL))
            g_key_file_set_integer(a->config,"mt_express",mt_loop_keys[i],-1);
    const int mt_defaults[]={2,5000000,1,0,0,0,0,2,1};
    for (unsigned i=0;i<G_N_ELEMENTS(mt_keys);++i)
        if (!g_key_file_has_key(a->config,"mt_express",mt_keys[i],NULL))
            g_key_file_set_integer(a->config,"mt_express",mt_keys[i],mt_defaults[i]);
    if (!g_key_file_has_key(a->config,"mt_express","frequency",NULL))
        g_key_file_set_double(a->config,"mt_express","frequency",1291e6);
    char *executable=g_file_read_link("/proc/self/exe",NULL);
    char *directory=executable ? g_path_get_dirname(executable) : g_strdup("build");
    char *worker_path=g_build_filename(directory,"mt_express_rx",NULL);
    g_key_file_set_string(a->config,"paths","mt_express",worker_path);
    g_free(worker_path); g_free(directory); g_free(executable);
#endif
#ifdef HAVE_KNUCKER
    if (!g_key_file_has_key(a->config,"paths","knucker",NULL)) {
#if defined(HAVE_LOCAL_KNUCKER) && !defined(__arm__) && !defined(__aarch64__)
        char *exe=g_file_read_link("/proc/self/exe",NULL);
        char *dir=exe ? g_path_get_dirname(exe) : g_strdup("build");
        char *worker=g_build_filename(dir,"knucker_rx",NULL);
        g_free(dir); g_free(exe);
#else
        char *worker=g_build_filename(g_get_home_dir(),"ryde-build","configs","dvbt","CombiTunerExpress",NULL);
        if (!g_file_test(worker,G_FILE_TEST_IS_REGULAR)) {
            g_free(worker);
            worker=g_strdup("/home/pi/dvbt/CombiTunerExpress");
        }
#endif
        g_key_file_set_string(a->config,"paths","knucker",worker);
        g_free(worker);
    }
    if (!g_key_file_has_key(a->config,"knucker","frequency",NULL))
        g_key_file_set_integer(a->config,"knucker","frequency",437000000);
    if (!g_key_file_has_key(a->config,"knucker","bandwidth",NULL))
        g_key_file_set_integer(a->config,"knucker","bandwidth",333000);
#endif
    /* Old aggregate gain numbers had a different meaning. Preserve the old
     * value for reference and start the new policy at LNA32/VGA12 in memory.
     * The active INI is only updated by the existing explicit save action. */
    if (!g_key_file_has_key(a->config,"hackrf","gain_policy",NULL)) {
        if (g_key_file_has_key(a->config,"hackrf","gain",NULL))
            g_key_file_set_double(a->config,"hackrf","legacy_soapy_gain",
                g_key_file_get_double(a->config,"hackrf","gain",NULL));
        g_key_file_set_string(a->config,"hackrf","gain_policy","lna_first");
        g_key_file_set_integer(a->config,"hackrf","gain",HACKRF_GAIN_DEFAULT);
    }
    HackrfGain hg=hackrf_gain(g_key_file_get_double(a->config,"hackrf","gain",NULL));
    g_key_file_set_integer(a->config,"hackrf","gain",hg.lna+hg.vga);
    if (!g_key_file_has_key(a->config,"hackrf","rf_amp",NULL))
        g_key_file_set_string(a->config,"hackrf","rf_amp","auto");
    if (!g_key_file_has_key(a->config,"b210","clock_source",NULL))
        g_key_file_set_string(a->config,"b210","clock_source","internal");
    const char *dk[]={"channel","profile","channel_filter","audio_device","mixer_enabled","lo_output_enabled","if_hz","rx_input","lo_port","free_tuning","frequency_hz"};
    const char *dv[]={"12C","normal","true","default","false","false","53000000","RX1","TRX1","false","227360000"};
    for (unsigned i=0;i<G_N_ELEMENTS(dk);++i)
        if (!g_key_file_has_key(a->config,"dab",dk[i],NULL)) g_key_file_set_string(a->config,"dab",dk[i],dv[i]);
    const char *worker_keys[]={"avm","dab"};
    for (unsigned i=0;i<G_N_ELEMENTS(worker_keys);++i) {
        if (g_key_file_has_key(a->config,"paths",worker_keys[i],NULL)) continue;
        char *exe=g_file_read_link("/proc/self/exe",NULL);
        char *dir=exe ? g_path_get_dirname(exe) : g_strdup("build");
        char *name=g_strconcat(worker_keys[i],"_worker",
#ifdef _WIN32
            ".exe",
#endif
            NULL);
        char *worker=g_build_filename(dir,name,NULL);
        g_key_file_set_string(a->config,"paths",worker_keys[i],worker);
        g_free(name); g_free(worker); g_free(dir); g_free(exe);
    }
    if (!g_key_file_has_key(a->config,"dvbt2","plp",NULL))
        g_key_file_set_integer(a->config,"dvbt2","plp",-1);
    if (!g_key_file_has_key(a->config,"dvbt2","gpu_ldpc",NULL))
        g_key_file_set_boolean(a->config,"dvbt2","gpu_ldpc",FALSE);
    if (!g_key_file_has_key(a->config,"leandvb","gpu_ldpc",NULL))
        g_key_file_set_boolean(a->config,"leandvb","gpu_ldpc",FALSE);
    const char *srt_keys[] = {"url", "loss_timeout_ms", "retry_interval_ms", "fps", "video_bitrate_kbps", "x264_preset", "video_threads", "filter_threads"};
    const char *srt_values[] = {"", "2000", "2000", "25", "4000", "veryfast", "0", "0"};
    for (unsigned i = 0; i < G_N_ELEMENTS(srt_keys); ++i)
        if (!g_key_file_has_key(a->config, "srt", srt_keys[i], NULL))
            g_key_file_set_string(a->config, "srt", srt_keys[i], srt_values[i]);
    if (!g_key_file_has_key(a->config, "paths", "ffmpeg", NULL))
        g_key_file_set_string(a->config, "paths", "ffmpeg", "ffmpeg");
    const char *lean_keys[]={"backend","ldpc_mode","helpers","latency","acquisition"};
    const char *lean_values[]={"embedded","soft","1","auto","auto"};
    for (unsigned i=0;i<G_N_ELEMENTS(lean_keys);++i)
        if (!g_key_file_has_key(a->config,"leandvb",lean_keys[i],NULL))
            g_key_file_set_string(a->config,"leandvb",lean_keys[i],lean_values[i]);
    const char *usb_keys[]={"tci_bind","tci_port","audio_device","pcm_udp_enabled","pcm_udp_host","pcm_udp_port","tci_level_db"};
    const char *usb_values[]={"127.0.0.1","40031","default","false","127.0.0.1","7355","0"};
    for (unsigned i=0;i<G_N_ELEMENTS(usb_keys);++i)
        if (!g_key_file_has_key(a->config,"usb",usb_keys[i],NULL))
            g_key_file_set_string(a->config,"usb",usb_keys[i],usb_values[i]);
    const char *udp_keys[] = {"udp_enabled", "udp_host", "udp_port", "dsmcc_enabled", "dsmcc_host", "dsmcc_port", "uecp_enabled", "uecp_host", "uecp_port", "rtp_enabled", "rtp_host", "rtp_port"};
    const char *udp_values[] = {"false", "127.0.0.1", "1234", "false", "127.0.0.1", "1235", "false", "127.0.0.1", "5006", "false", "127.0.0.1", "5004"};
    for (unsigned i = 0; i < G_N_ELEMENTS(udp_keys); ++i)
        if (!g_key_file_has_key(a->config, "renderer", udp_keys[i], NULL))
            g_key_file_set_string(a->config, "renderer", udp_keys[i], udp_values[i]);
    const char *file_keys[]={"path","input_format","format","sample_rate","header_bytes","frequency","metadata"};
    const char *file_values[]={"","s16","s16","250000","0","0","No metadata loaded; check the settings."};
    for (unsigned i=0; i<G_N_ELEMENTS(file_keys); ++i)
        if (!g_key_file_has_key(a->config,"file",file_keys[i],NULL))
            g_key_file_set_string(a->config,"file",file_keys[i],file_values[i]);
    if (!g_key_file_has_key(a->config,"paths","iq_file",NULL)) {
        char *exe=g_file_read_link("/proc/self/exe",NULL);
        char *dir=exe ? g_path_get_dirname(exe) : g_build_filename(a->directory,"build",NULL);
        char *player=g_build_filename(dir,"iq_file_to_stdout",NULL);
        g_key_file_set_string(a->config,"paths","iq_file",player);
        g_free(exe); g_free(dir); g_free(player);
    }
    const char *keys[] = {"sample_rate", "frequency", "gain", "args", "images", "antenna", "format"};
    const char *values[] = {"10000000", "437000000", "30", "", "", "TX/RX", "s16"};
    const char *sdriq_values[] = {"111111", "28000000", "10", "driver=rfspace,sdr-iq=/dev/ttyUSB0", "", "", "s16"};
    const char *rtlsdr_values[] = {"2400000", "437000000", "30", "driver=rtlsdr", "", "RX", "u8"};
    const char *pluto_values[] = {"4096000", "437000000", "30", "", "", "A_BALANCED", "s16"};
    const char *lime_values[] = {"10000000", "437000000", "30", "", "", "AUTO", "s16"};
    const char *funcube_values[] = {"192000", "437000000", "20", "lna=1,mixer=1", "", "", "s16"};
    const char *rsp_values[] = {"2000000", "144600000", "40", "driver=sdrplay", "", "", "s16"};
    const char *airspyr2_values[] = {"10000000", "437000000", "30", "driver=airspy", "", "RX", "s16"};
    const char *airspyhf_values[] = {"768000", "144600000", "0", "driver=airspyhf", "", "", "s16"};
    const char *afedri_values[] = {"1010526", "28000000", "14", "", "", "", "s16"};
    const char *net_keys[] = {"ip", "port", "bind"};
    const char *net_values[] = {"192.168.0.118", "50005", "0.0.0.0"};
    for (int i = 0; i < 3; ++i)
        if (!g_key_file_has_key(a->config, "afedri", net_keys[i], NULL))
            g_key_file_set_string(a->config, "afedri", net_keys[i], net_values[i]);
    for (int j = 1; j < SOURCE_FILE; ++j)
        for (int i = 0; i < 7; ++i)
            if (!g_key_file_has_key(a->config, sources[j], keys[i], NULL))
                g_key_file_set_string(a->config, sources[j], keys[i], j == SOURCE_PLUTO ? pluto_values[i] : j == SOURCE_AIRSPYR2 ? airspyr2_values[i] : j == SOURCE_AIRSPYHF ? airspyhf_values[i] : rx_rsp(sources[j]) ? rsp_values[i] : j == SOURCE_LIME ? lime_values[i] : j == SOURCE_FCDPP ? funcube_values[i] : j == SOURCE_RTLSDR ? rtlsdr_values[i] : j == SOURCE_AFEDRI ? afedri_values[i] : j == 3 ? sdriq_values[i] : i == 6 && j == 1 ? "u8" : values[i]);
    for (int j = 1; j < SOURCE_FILE; ++j) {
        if (!g_key_file_has_key(a->config, sources[j], "lo_offset", NULL))
            g_key_file_set_double(a->config, sources[j], "lo_offset", 0);
        if (!g_key_file_has_key(a->config, sources[j], "tune_step", NULL))
            g_key_file_set_double(a->config, sources[j], "tune_step", 1000);
    }
    for (int j = 0; j < (int)G_N_ELEMENTS(sources); ++j) {
        if (!g_key_file_has_key(a->config, sources[j], "filter_bandwidth", NULL))
            g_key_file_set_integer(a->config, sources[j], "filter_bandwidth", 50000);
        if (!g_key_file_has_key(a->config, sources[j], "filter_enabled", NULL))
            g_key_file_set_boolean(a->config, sources[j], "filter_enabled", FALSE);
    }
    if (!g_key_file_has_key(a->config, "paths", "sdr", NULL))
        g_key_file_set_string(a->config, "paths", "sdr", "build/sdr_to_stdout");
    if (!g_key_file_has_key(a->config, "paths", "vlc", NULL))
        g_key_file_set_string(a->config, "paths", "vlc", "vlc");
    if (!g_key_file_has_key(a->config, "paths", "ffplay", NULL))
        g_key_file_set_string(a->config, "paths", "ffplay", "ffplay");
    if (!g_key_file_has_key(a->config, "ffplay", "args", NULL))
        g_key_file_set_string(a->config, "ffplay", "args", ffplay_args);
    if (!g_key_file_has_key(a->config, "ffplay", "gpu_program", NULL))
#ifdef _WIN32
        g_key_file_set_string(a->config, "ffplay", "gpu_program", "ffplay.exe");
#else
        g_key_file_set_string(a->config, "ffplay", "gpu_program", "/usr/bin/ffplay");
#endif
    if (!g_key_file_has_key(a->config, "ffplay", "gpu_device", NULL))
        g_key_file_set_string(a->config, "ffplay", "gpu_device", "NVIDIA");
    if (!g_key_file_has_key(a->config, "paths", "custom_renderer", NULL))
        g_key_file_set_string(a->config, "paths", "custom_renderer", "mpv");
    if (!g_key_file_has_key(a->config, "renderer", "args", NULL))
        g_key_file_set_string(a->config, "renderer", "args", "{input}");
    if (!g_key_file_has_key(a->config, "renderer", "output_file", NULL))
        g_key_file_set_string(a->config, "renderer", "output_file", "capture.ts");
}

static void bonding_changed(GtkToggleButton *button,gpointer data);


/* Validate everything first; selecting a bad file leaves the current receiver intact. */
static gboolean select_iq_file(App *a, const char *path, GError **error) {
    IQFileInfo info;
    if (!iq_file_read_info(path,&info,error)) return FALSE;
    int standard=*info.standard ? find_choice(info.standard,standards,G_N_ELEMENTS(standards)) : a->standard;
    int constellation=*info.constellation ? find_choice(info.constellation,constellations,G_N_ELEMENTS(constellations)) : 0;
    int fec=*info.fec ? find_choice(info.fec,fecs,G_N_ELEMENTS(fecs)) : 0;
    int gi=*info.gi ? find_choice(info.gi,guards,G_N_ELEMENTS(guards)) : 0;
    int sr=info.symbol_rate ? info.symbol_rate : standard!=a->standard ? (standard==3 ? 8000000 : standard==2 ? 150000 : 125000) : a->sr;
    if (standard == 3) { constellation=0; fec=0; gi=3; }
    App candidate={.standard=standard,.constellation=constellation,.fec=fec};
    if (standard<0 || constellation<0 || fec<0 || gi<0 ||
        (standard!=1 && constellation!=0) || !valid_fec(&candidate,fec)) {
        g_set_error_literal(error,G_OPTION_ERROR,G_OPTION_ERROR_BAD_VALUE,"Unsupported DVB mode, modulation, FEC or guard interval in metadata");
        iq_file_info_clear(&info); return FALSE;
    }
    char *fallback=setting(a,"file","input_format");
    const char *format=*info.format ? info.format : fallback;
    int rate=info.sample_rate ? info.sample_rate : integer_setting(a,"file","sample_rate",1,100000000);
    guint64 samples;
    if ((standard==3 && (sr!=8000000 || rate<8000000 || rate>20000000)) || rate<1 || rate>100000000 || !iq_file_validate(info.path,format,info.header_bytes,&samples,error)) {
        if (error && !*error) g_set_error_literal(error,G_OPTION_ERROR,G_OPTION_ERROR_BAD_VALUE,"Invalid sample rate");
        g_free(fallback); iq_file_info_clear(&info); return FALSE;
    }
    g_key_file_set_string(a->config,"file","path",info.path);
    g_key_file_set_string(a->config,"file","input_format",format);
    g_key_file_set_string(a->config,"file","format",!strcmp(format,"u8") ? "u8" : "s16");
    g_key_file_set_integer(a->config,"file","sample_rate",rate);
    g_key_file_set_integer(a->config,"file","header_bytes",info.header_bytes);
    g_key_file_set_double(a->config,"file","frequency",info.has_frequency ? info.frequency : 0);
    g_key_file_set_boolean(a->config,"file","filter_enabled",FALSE);
    g_key_file_set_integer(a->config,"file","filter_bandwidth",CLAMP((int)MIN(sr*1.35,100000000),MAX(10,(rate+255)/256),MAX(10,(int)(rate*.95))));
    char *message=info.metadata_path ? g_strdup_printf("Metadata: %s%s",info.metadata_path,
        !info.sample_rate || !*info.format ? " · check sample rate and format" : "") :
        g_strdup("No JSON metadata. Check the sample rate, format and DVB settings before playback.");
    g_key_file_set_string(a->config,"file","metadata",message); g_free(message);
    a->source=SOURCE_FILE; a->standard=standard; a->constellation=constellation; a->fec=fec; a->gi=gi; a->sr=sr;
    if (a->bonding_box) {
        g_signal_handlers_block_by_func(a->bonding_box,bonding_changed,a);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->bonding_box),g_key_file_get_boolean(a->config,"dvbt","disable_bonding",NULL));
        g_signal_handlers_unblock_by_func(a->bonding_box,bonding_changed,a);
    }
    g_free(fallback); iq_file_info_clear(&info); return TRUE;
}

static void file_options_changed(GtkWidget *widget, gpointer data);
static void file_controls_refresh(App *a) {
    GtkWidget *widgets[]={a->file_format,a->file_header,a->file_center,a->file_minute};
    for (unsigned i=0; i<G_N_ELEMENTS(widgets); ++i) g_signal_handlers_block_by_func(widgets[i],file_options_changed,a);
    char *path=setting(a,"file","path"), *format=setting(a,"file","input_format"), *metadata=setting(a,"file","metadata");
    gtk_entry_set_text(GTK_ENTRY(a->file_path),path);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->file_minute),g_key_file_get_boolean(a->config,"file","start_next_minute",NULL));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->file_format),find_choice(format,file_formats,G_N_ELEMENTS(file_formats)));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->file_header),integer_setting(a,"file","header_bytes",0,100000000));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->file_center),g_key_file_get_double(a->config,"file","frequency",NULL)/1e6);
    GError *error=NULL; guint64 samples;
    char *resolved=g_canonicalize_filename(path,a->directory), *text;
    int rate=integer_setting(a,"file","sample_rate",1,100000000);
    if (*path && iq_file_validate(resolved,format,gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->file_header)),&samples,&error))
        text=g_strdup_printf("%.3f s · %d samples/s · %s → %s\n%s",(double)samples/rate,rate,format,!strcmp(format,"u8") ? "u8" : "s16",metadata);
    else text=g_strdup(error ? error->message : "Select an IQ file. Click Play file at the top right to start playback.");
    gtk_label_set_text(GTK_LABEL(a->file_details),text);
    for (unsigned i=0; i<G_N_ELEMENTS(widgets); ++i) g_signal_handlers_unblock_by_func(widgets[i],file_options_changed,a);
    g_clear_error(&error); g_free(text); g_free(path); g_free(resolved); g_free(format); g_free(metadata);
}
static void file_options_changed(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    if (a->running) return;
    int format=gtk_combo_box_get_active(GTK_COMBO_BOX(a->file_format));
    if (format<0) return;
    g_key_file_set_boolean(a->config,"file","start_next_minute",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->file_minute)));
    g_key_file_set_string(a->config,"file","input_format",file_formats[format]);
    g_key_file_set_string(a->config,"file","format",format==1 ? "u8" : "s16");
    g_key_file_set_integer(a->config,"file","header_bytes",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->file_header)));
    g_key_file_set_double(a->config,"file","frequency",gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->file_center))*1e6);
    source_changed(a->source_box,a);
}
static void file_selection_sync(App *a) {
    g_signal_handlers_block_by_func(a->source_box,source_changed,a);
    g_signal_handlers_block_by_func(a->standard_box,standard_changed,a);
    g_signal_handlers_block_by_func(a->constellation_box,constellation_changed,a);
    g_signal_handlers_block_by_func(a->gi_box,selection_changed,a);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),a->source);
    select_standard(a->standard_box,a->standard);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->constellation_box),a->constellation);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->gi_box),a->gi);
    populate_rates(a); populate_fecs(a);
    g_signal_handlers_unblock_by_func(a->source_box,source_changed,a);
    g_signal_handlers_unblock_by_func(a->standard_box,standard_changed,a);
    g_signal_handlers_unblock_by_func(a->constellation_box,constellation_changed,a);
    g_signal_handlers_unblock_by_func(a->gi_box,selection_changed,a);
    source_changed(a->source_box,a);
}
static void choose_iq_file(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    if (a->running) return;
    GtkWidget *chooser=gtk_file_chooser_dialog_new("Open IQ file",GTK_WINDOW(a->config_dialog),GTK_FILE_CHOOSER_ACTION_OPEN,
        "Cancel",GTK_RESPONSE_CANCEL,"Open",GTK_RESPONSE_ACCEPT,NULL);
    GtkFileFilter *filter=gtk_file_filter_new(); gtk_file_filter_set_name(filter,"IQ files");
    const char *patterns[]={"*.iq","*.raw","*.cf32","*.fc32","*.s16","*.u8"};
    for (unsigned i=0; i<G_N_ELEMENTS(patterns); ++i) gtk_file_filter_add_pattern(filter,patterns[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(chooser),filter);
    filter=gtk_file_filter_new(); gtk_file_filter_set_name(filter,"All files"); gtk_file_filter_add_pattern(filter,"*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(chooser),filter);
    char *current=setting(a,"file","path");
    if (*current) gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(chooser),current);
    g_free(current);
    if (gtk_dialog_run(GTK_DIALOG(chooser))==GTK_RESPONSE_ACCEPT) {
        char *path=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        GError *error=NULL;
        if (select_iq_file(a,path,&error)) { file_selection_sync(a); status(a,"IQ file loaded. Check Mode; click Play file to play in real time."); }
        else {
            GtkWidget *message=gtk_message_dialog_new(GTK_WINDOW(a->config_dialog),GTK_DIALOG_MODAL,
                GTK_MESSAGE_ERROR,GTK_BUTTONS_CLOSE,"%s",error->message);
            gtk_dialog_run(GTK_DIALOG(message)); gtk_widget_destroy(message); g_clear_error(&error);
        }
        g_free(path);
    }
    gtk_widget_destroy(chooser);
}

static GtkWidget *entry_field(GtkWidget *grid, const char *label, int row, App *a,
                              const char *section, const char *key) {
    GtkWidget *entry = gtk_entry_new(), *caption = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    gtk_grid_attach(GTK_GRID(grid), caption, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), entry, 1, row, 1, 1);
    gtk_widget_set_hexpand(entry, TRUE);
    char *value = setting(a, section, key);
    gtk_entry_set_text(GTK_ENTRY(entry), value); g_free(value);
    return entry;
}

#ifdef HAVE_RTL_DVBT
static void rtl_input_changed(GtkComboBox *box, gpointer data) {
    App *a=data;
    const char *key="device";
    for (guint i=0;i<G_N_ELEMENTS(rtl_dvbt_options);i++)
        if (GTK_WIDGET(box)==a->rtl_options[i]) key=rtl_dvbt_options[i].key;
    const char *value=gtk_combo_box_get_active_id(box);
    if (value) g_key_file_set_string(a->config,"rtl_dvbt",key,value);
    if (a->source==SOURCE_RTL_DVBT && !a->running) refresh_preview(a);
}

static void rtl_devices_refresh(GtkWidget *button, gpointer data) {
    (void)button;
    App *a=data;
    GtkComboBoxText *box=GTK_COMBO_BOX_TEXT(a->rtl_device);
    char *saved=setting(a,"rtl_dvbt","device");
    g_signal_handlers_block_by_func(box,rtl_input_changed,a);
    gtk_combo_box_text_remove_all(box);
    gtk_combo_box_text_append(box,"","Auto (single frontend)");
    GPtrArray *devices=rtl_dvbt_devices();
    for (guint i=0;i<devices->len;i++) {
        RtlDvbDevice *dev=devices->pdata[i];
        gtk_combo_box_text_append(box,dev->selector,dev->name);
    }
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(box),saved)) {
        char *label=g_strdup_printf("%s (unavailable)",saved);
        gtk_combo_box_text_append(box,saved,label);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(box),saved);
        g_free(label);
    }
    g_signal_handlers_unblock_by_func(box,rtl_input_changed,a);
    g_ptr_array_unref(devices); g_free(saved);
}
#endif

static void knucker_program_changed(GtkEditable *entry, gpointer data) {
    App *a=data;
    g_key_file_set_string(a->config,"paths","knucker",gtk_entry_get_text(GTK_ENTRY(entry)));
    if (!a->running) refresh_preview(a);
}

static void hardware_entry_changed(GtkWidget *widget, gpointer data) {
    App *a = data;
    const char *keys[] = {"args", "images", "antenna"};
    const char *net_keys[] = {"ip", "port", "bind"};
    for (int source = 1; source < SOURCE_FILE; ++source)
        for (int field = 0; field < 3; ++field)
            if (widget == a->hardware_entries[source][field])
                g_key_file_set_string(a->config, sources[source], source == SOURCE_AFEDRI ? net_keys[field] : keys[field],
                                     gtk_entry_get_text(GTK_ENTRY(widget)));
    if (!a->running) refresh_preview(a);
}

static gboolean apply_hardware(App *a) {
    if (a->running) return TRUE;
    if (a->source == SOURCE_AFEDRI) {
        struct in_addr addr;
        const char *net_ip = gtk_entry_get_text(GTK_ENTRY(a->hardware_entries[SOURCE_AFEDRI][0]));
        const char *port = gtk_entry_get_text(GTK_ENTRY(a->hardware_entries[SOURCE_AFEDRI][1]));
        const char *bind = gtk_entry_get_text(GTK_ENTRY(a->hardware_entries[SOURCE_AFEDRI][2]));
        char *end; errno = 0;
        long value = strtol(port, &end, 10);
        if (inet_pton(AF_INET, net_ip, &addr) != 1 || inet_pton(AF_INET, bind, &addr) != 1 ||
            errno || end == port || *end || value < 1 || value > 65535) {
            GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(a->config_dialog), GTK_DIALOG_MODAL,
                GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Enter valid Afedri IPv4 addresses and a TCP / UDP port from 1 to 65535.");
            gtk_dialog_run(GTK_DIALOG(dialog)); gtk_widget_destroy(dialog); return FALSE;
        }
    }
    const char *ip = gtk_entry_get_text(GTK_ENTRY(a->ip_box));
    struct in_addr address;
    if (inet_pton(AF_INET, ip, &address) != 1) {
        GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(a->config_dialog), GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Enter a valid IPv4 address for Linrad.");
        gtk_dialog_run(GTK_DIALOG(dialog)); gtk_widget_destroy(dialog);
        gtk_widget_grab_focus(a->ip_box); return FALSE;
    }
    GtkWidget *fields[] = {a->rate_box, a->port_box, a->header_box, a->center_box,
                           a->frequency_box, a->offset_box, a->step_box, a->file_header, a->file_center};
    for (unsigned i=0; i<G_N_ELEMENTS(fields); ++i)
        if (gtk_widget_is_sensitive(fields[i])) gtk_spin_button_update(GTK_SPIN_BUTTON(fields[i]));
    g_key_file_set_string(a->config, "linrad", "ip", ip);
    g_key_file_set_integer(a->config, "linrad", "port", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->port_box)));
    g_key_file_set_integer(a->config, "linrad", "header_bytes", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->header_box)));
    g_key_file_set_double(a->config, "linrad", "frequency", gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->center_box))*1e6);
    refresh_preview(a); return TRUE;
}

static void config_response(GtkDialog *dialog, gint response, gpointer data) {
    (void)response;
    if (apply_hardware(data)) gtk_widget_hide(GTK_WIDGET(dialog));
}

static gboolean config_close(GtkWidget *widget, GdkEvent *event, gpointer data) {
    (void)event;
    config_response(GTK_DIALOG(widget), GTK_RESPONSE_CLOSE, data); return TRUE;
}

static void pluto_buffer_changed(GtkComboBox *box, gpointer data) {
    App *a=data;
    const char *samples=gtk_combo_box_get_active_id(box);
    if (a->running || !samples) return;
    g_key_file_set_integer(a->config,"pluto","iio_buffer_samples",atoi(samples));
    refresh_preview(a);
}

static void add_pluto_buffer_combo(GtkWidget *grid, App *a) {
    GtkWidget *box=combo(grid,"IIO buffer (complex samples)",1,NULL,0,-1);
    const char *sizes[]={"16384","32768","65536","131072","262144","524288","1048576"};
    for (unsigned i=0;i<G_N_ELEMENTS(sizes);++i)
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(box),sizes[i],sizes[i]);

    int samples=g_key_file_get_integer(a->config,"pluto","iio_buffer_samples",NULL);
    char id[16];
    g_snprintf(id,sizeof(id),"%d",samples>0 && samples<=1048576 ? samples : 65536);
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(box),id)) {
        /* Preserve valid INI sizes outside the preset list. */
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(box),id,id);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(box),id);
    }
    g_signal_connect(box,"changed",G_CALLBACK(pluto_buffer_changed),a);
}

static void b210_clock_changed(GtkComboBox *box, gpointer data) {
    App *a=data;
    const char *clock=gtk_combo_box_get_active_id(box);
    if (a->running || !clock) return;
    g_key_file_set_string(a->config,"b210","clock_source",clock);
    refresh_preview(a);
}

static void b210_port_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int index=gtk_combo_box_get_active(box);
    if (index<0 || a->running) return;
    if (a->standard==4) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->dab_input_box),index);
    } else {
        g_key_file_set_string(a->config,"b210","rx_input",b210_ports[index]);
        refresh_preview(a);
    }
}

static void show_config(GtkWidget *widget, gpointer data) {
    (void)widget; App *a = data;
    char *port=b210_receive_port(a);
    g_signal_handlers_block_by_func(a->b210_input_box,b210_port_changed,a);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->b210_input_box),find_choice(port,b210_ports,G_N_ELEMENTS(b210_ports)));
    g_signal_handlers_unblock_by_func(a->b210_input_box,b210_port_changed,a);
    g_free(port);
    gtk_widget_show_all(a->config_dialog);
    /* GtkStack ignores requests for pages that are still hidden during
     * construction. Select again after showing them, including while running. */
    gtk_stack_set_visible_child_name(GTK_STACK(a->hardware_stack), sources[a->source]);
    input_fields_visible(a);
    gtk_window_present(GTK_WINDOW(a->config_dialog));
}

static GtkWidget *about_label(GtkWidget *box, const char *text, const char *style) {
    GtkWidget *label=gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label),0);
    gtk_label_set_line_wrap(GTK_LABEL(label),TRUE);
    /* A minimum paragraph width prevents GTK from requesting the height
     * needed to wrap the entire paragraph into a narrow column. */
    if (!style || !strcmp(style,"about-meta")) gtk_label_set_width_chars(GTK_LABEL(label),76);
    gtk_label_set_max_width_chars(GTK_LABEL(label),76);
    gtk_label_set_selectable(GTK_LABEL(label),TRUE);
    if (style) gtk_style_context_add_class(gtk_widget_get_style_context(label),style);
    gtk_box_pack_start(GTK_BOX(box),label,FALSE,FALSE,0);
    return label;
}

static void about_link(GtkWidget *box, const char *title, const char *uri) {
    GtkWidget *link=gtk_link_button_new_with_label(uri,title);
    gtk_widget_set_halign(link,GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box),link,FALSE,FALSE,0);
}

static void populate_help(GtkWidget *box) {
    about_label(box,"Presets: the ten buttons below the constellation load saved receiver settings. "
        "Use Presets in the menu to edit their labels and save current settings to each slot. "
        "Selecting a preset stops reception; click Start SDR to receive. A green button marks "
        "the selected preset. Changing settings clears that selection. W still saves the regular INI.",NULL);
    about_label(box,"Receiver controls","about-heading");
    about_label(box,"Power: start / stop reception. Input: Linrad, SDR hardware or IQ-file playback. "
        "Mode: select AVM, DVB, AM-ATV or FM-ATV television, or DAB, WBFM-CCIR, WBFM-OIRT, NICAM-728 or digiNICAM radio. WBFM de-emphasis can be set to 50 µs, 75 µs or off. "
        "For DVB-S2, choose Soft-decision LDPC or Bit-flipping, 1–8 LDPC workers, "
        "and automatic acquisition/processing based on symbol rate: up to 333 ksym/s, "
        "continuous search and low latency; above that, normal search and throughput. "
        "Manual overrides are available. W saves these settings.",NULL);
    about_label(box,"Output → Renderer: embedded video, UDP, SRT, external player or MPEG-TS file. "
        "Output → Program Map Table (PMT) shows the program streams. Configure SRT output under [srt] in the INI file. "
        "Spectrum controls: IQ filter, IQ recording, TSscatterFix, USB / FM / FM-DATA, "
        "Service info / EPG / Teletext. In DAB, TII opens the transmitter-code table; "
        "green indicates received codes, and a green check marks an ensemble/TII combination "
        "already saved in the reception log. TCI: monitor audio and control connection.",NULL);
    about_label(box,"GPU video playback: select Embedded player in Output → Renderer, then click "
        "Extern op GPU below Received video during DVB reception. This switches to external "
        "FFplay with NVIDIA CUDA decoding and Vulkan rendering while the SDR and DVB decoder "
        "keep running. Terug in venster, or closing FFplay, returns to embedded VLC. "
        "Requires an FFplay build with CUDA and Vulkan/libplacebo support. "
        "DAB uses its own audio player and station slideshow.",NULL);
    about_label(box,"Reception log and station settings","about-heading");
    about_label(box,"The Log button beside FM-DATA opens a reception entry for review and saving. "
        "In DAB, use TII to log a confirmed transmitter code. Nothing is logged automatically. "
        "Log → RX log lets you view, sort and edit the CSV log, then export selected or all "
        "receptions as ADIF. Use Log → Contests to prepare an edition and band codes, then export its QSOs from the RX log.",NULL);
    about_label(box,"Log → My Station saves your callsign, locator and contest contact email. "
        "Log → Bearing calculates approximate distance and initial antenna bearing from "
        "My Locator to another Maidenhead locator, measured clockwise from true north. "
        "Log → Application log opens receiver and decoder diagnostics (Alt+L).",NULL);
    about_label(box,"Keyboard shortcuts","about-heading");
    GtkWidget *grid=gtk_grid_new();
    gtk_widget_set_name(grid,"about-shortcuts");
    gtk_box_pack_start(GTK_BOX(box),grid,FALSE,FALSE,0);
    const char *shortcuts[][2]={
        {"Key","Description"},
        {"Alt+I / Alt+M / Alt+R / Alt+T / Alt+L / Alt+A","Open Input / Mode / Renderer / TCI / Application log / About"},
        {"R","Reset TSscatterFix reconstruction"},
        {"M","Mute / unmute speakers (DVB, DAB and USB / FM / FM-DATA); TCI audio continues"},
        {"U","USB receiver (3 kHz), speaker and TCI on/off"},
        {"F","FM receiver (12.5 kHz), speaker and TCI on/off"},
        {"D","FM-DATA receiver (20 kHz), flat audio to speaker and TCI on/off"},
        {"Page Up / Page Down","Tune monitor down / up: USB 100 Hz, FM / FM-DATA 2.5 kHz"},
        {"Click spectrum","Tune the active USB / FM / FM-DATA monitor at the clicked frequency"},
        {"← / →","Decrease / increase receive frequency; previous / next channel in DAB, or tuning step with Free frequency"},
        {"↑ / ↓","Increase / decrease gain"},
        {"[ / ]","Narrow / widen the IQ bandpass filter"},
        {"W","Save settings, including spectrum and waterfall"},
        {"P","Save the entire main window as a PNG screenshot"},
        {"Q","Quit Linrad DVB"}
    };
    for (unsigned row=0;row<G_N_ELEMENTS(shortcuts);++row) {
        for (int column=0;column<2;++column) {
            GtkWidget *cell=gtk_label_new(shortcuts[row][column]);
            gtk_label_set_xalign(GTK_LABEL(cell),column ? 0 : .5);
            gtk_label_set_line_wrap(GTK_LABEL(cell),TRUE);
            gtk_style_context_add_class(gtk_widget_get_style_context(cell),
                row==0 ? "about-table-heading" : column==0 ? "about-key" : "about-description");
            if (column==0) gtk_label_set_width_chars(GTK_LABEL(cell),14);
            else {
                gtk_widget_set_hexpand(cell,TRUE);
                gtk_label_set_max_width_chars(GTK_LABEL(cell),48);
            }
            gtk_grid_attach(GTK_GRID(grid),cell,column,row,1,1);
        }
    }
    about_label(box,"Shortcuts work in the main window, including lowercase keys and during reception. "
        "In settings dialogs, keys remain available for text entry.","about-meta");
    about_label(box,"When using Linrad, adjust frequency and gain in Linrad itself.","about-meta");
    about_label(box,"Screenshots are saved beside the INI file as "
        "linrad-dvb-[UTC timestamp]-[mode]-[SR or BW]-[frequency in whole kHz].png. "
        "SR is in symbols/s; BW is in Hz. "
        "For Linrad input, the frequency is the value entered in Input.","about-meta");
    about_label(box,"Command-line reference","about-heading");
    about_label(box,"./build/linrad_dvb --help\n"
        "./build/linrad_dvb --source linrad --standard DVB-S2 --sr 125000 --fec 1/2 --print-pipeline\n"
        "./build/linrad_dvb --source b210 --standard DAB --print-pipeline\n"
        "./build/linrad_dvb --config linrad-dvb.ini --run\n"
        "./build/linrad_dvb --decoder-worker=leansdr --help\n"
        "./build/linrad_dvb --decoder-worker=dvbt --help\n"
        "./build/linrad_dvb --decoder-worker=dvbt2 --help\n"
        "./build/ldpc_tool --help\n"
        "./build/ldpc_tool --version",NULL);
    about_label(box,"Use --print-pipeline to inspect the configured commands without starting reception. "
        "--run starts reception without the GUI; Ctrl+C stops it. LDPC preferences live in "
        "Mode / [leandvb] in the INI file. Decoder-worker options are for direct IQ-to-TS use.","about-meta");
}

static void populate_about(GtkWidget *box) {
    about_label(box,"Linrad DVB","about-title");
    about_label(box,LINRAD_BUILD_SUMMARY LINRAD_COMPILED_TEXT,"about-meta");
    if (strcmp(LINRAD_GIT_COMMIT,"unknown"))
        about_link(box,"View source commit on GitHub",
            "https://github.com/pe1itr/sdr-dvb-pipelines/commit/" LINRAD_GIT_COMMIT);
    about_label(box,"Linrad DVB is a receiver for digital amateur television under weak-signal "
        "conditions (DVB-S, DVB-S2 and narrowband DVB-T), supported 8 MHz DVB-T2 broadcasts "
        "and DAB/DAB+ and WBFM radio. It is developed and maintained by Rob Hardenberg / PE1ITR, "
        "building on the work of the authors and projects credited in Acknowledgements below.",NULL);
    about_link(box,"Full credits, source origins and licenses",
        "https://github.com/pe1itr/sdr-dvb-pipelines/blob/main/docs/credits.md");
    about_label(box,"The project began as a decoder for Linrad's network IQ output and later "
        "became a standalone receiver with direct SDR support. Its name acknowledges "
        "Linrad and its author, Leif Åsbrink / SM5BSZ. Linrad input remains supported.",NULL);
    about_label(box,"DAB is implemented as a separate receiver component, developed from "
        "Rob Hardenberg / PE1ITR's own dab-monitor. It provides Band III channel tuning, "
        "DAB+ audio, station selection, MOT slideshow, constellation and ensemble information, "
        "country identification and TII reception logging. Normal, weak-signal and aircraft-scatter "
        "profiles, free-frequency tuning and the B210 fixed-IF / LO-output option are available. "
        "DAB+ audio requires FAAD2 and an audio output backend.",NULL);
    about_label(box,"TSscatterFix is a utility that uses machine learning to reconstruct recurring "
        "elements in static test patterns from fragments of the received "
        "MPEG-TS stream. It is designed specifically for (D)ATV contests.",NULL);
    about_label(box,"Copyright (c) 2026 Rob Hardenberg / PE1ITR. "
        "Linrad DVB is free software under GNU GPL version 3 only (GPL-3.0-only). "
        "You may use, modify and redistribute it under those terms. "
        "Provided without warranty. Bundled components retain their own license notices.",NULL);
    about_link(box,"Project source and documentation","https://github.com/pe1itr/sdr-dvb-pipelines");
    about_link(box,"GNU General Public License version 3","https://www.gnu.org/licenses/gpl-3.0.html");
    about_label(box,"Acknowledgements","about-heading");
#ifdef HAVE_KNUCKER
    about_label(box,"BATC Knucker: Charles G4GUO developed CombiTunerExpress. "
        "Mike G0MJW designed the receiver PCB. The British Amateur Television Club "
        "provides the Raspberry Pi executable through its Ryde repository.",NULL);
    about_link(box,"BATC Knucker project","https://wiki.batc.org.uk/Knucker#Software");
#endif
    about_label(box,"LeanSDR / LeanDVB: pabr@pabr.org, DVB-S/S2 demodulation (GPL-3.0-or-later). "
        "LDPC: Ahmet Inan (xdsopl), with the external decoder adaptation by pabr@pabr.org (0BSD). "
        "DVB-S2 acquisition corrections: Ondřej OK1CDJ, LeanDVB issue #41. "
        "DVB-T / rbdvbt, TSscatterFix, DAB / dab-monitor and DVB-T bonding: "
        "Rob Hardenberg / PE1ITR. The DVB-T project also acknowledges gr-dvbt and "
        "LeanSDR as implementation and testing references.",NULL);
    about_label(box,"DVB-T2: based on the OnAir receiver by Kristijonas Adomaitis / adswill "
        "and contributors, including its receiver core and CPU/GPU FEC implementations (GPL-3.0). "
        "The P1 tables inherited through OnAir originate from gr-dvbt2 by "
        "Ron Economos / W6RZ (GPL-3.0-or-later). "
        "DAB also reuses OnAir's generic polyphase resampler and DSP support. "
        "Rob Hardenberg maintains the integration, local fixes and optimizations. "
        "The optional Linux DVB-S2 GPU helper also reuses OnAir's LDPC and Vulkan code.",NULL);
    about_label(box,"DAB/DAB+ demodulation and transport: Rob Hardenberg's libdxdabsdr, "
        "developed from dab-monitor. AAC audio decoding: FAAD2 (GPL-2.0-or-later). "
        "Code from FAAD2 is copyright (c) Nero AG, www.nero.com. "
        "Audio output uses ALSA on Linux and PortAudio on Windows; "
        "sample-rate conversion also uses libsamplerate.",NULL);
    about_link(box,"Linrad · Leif Åsbrink / SM5BSZ","https://www.sm5bsz.com/linuxdsp/linrad.htm");
    about_link(box,"LeanSDR / LeanDVB · pabr","https://github.com/pabr/leansdr");
    about_link(box,"LDPC · Ahmet Inan (xdsopl)","https://github.com/xdsopl/LDPC");
    about_link(box,"LDPC helper adaptation · pabr","https://github.com/pabr/xdsopl-LDPC-pabr");
    about_link(box,"Acquisition patch · Ondřej OK1CDJ (issue #41)","https://github.com/pabr/leansdr/issues/41");
    about_link(box,"OnAir · DVB-T2 receiver and shared DAB resampler","https://github.com/adswill/OnAir");
    about_link(box,"gr-dvbt2 · Ron Economos / W6RZ, inherited P1 tables","https://github.com/drmpeg/gr-dvbt2");
    about_link(box,"FAAD2 · AAC decoder","https://github.com/knik0/faad2");
    about_label(box,"Also built on Linrad, GTK / GLib, libVLC, FFmpeg, FFTW, libzvbi, "
        "FAAD2, ALSA, libsamplerate, json-c, SoapySDR, UHD, libiio, hidapi, PortAudio "
        "and optional LimeSuite. "
        "Thanks also to the SoapySDR driver and device-library authors, including "
        "HackRF, RFSPACE, RTL-SDR, SDRplay and Airspy support.",NULL);
    about_label(box,"Source provenance, local changes and license texts are included under "
        "third_party/ and components/ (ORIGIN, component READMEs and DVB-T2 UPSTREAM.json). "
        "See LICENSE, NOTICE and docs/credits.md for licensing and acknowledgements. "
        "make package copies the project and bundled decoder/recovery licenses into build/.","about-meta");
}

static void show_reference(GtkWidget *widget, App *a, const char *title, void (*populate)(GtkWidget *)) {
    if (widget) {
        GtkWidget *popover=gtk_widget_get_ancestor(widget,GTK_TYPE_POPOVER);
        if (popover) gtk_popover_popdown(GTK_POPOVER(popover));
    }
    GtkWidget *dialog=gtk_dialog_new_with_buttons(title,GTK_WINDOW(a->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,"Close",GTK_RESPONSE_CLOSE,NULL);
    /* Keep the longer command/credits reference usable on small screens. */
    GdkMonitor *monitor=gdk_display_get_monitor_at_window(gtk_widget_get_display(a->window),gtk_widget_get_window(a->window));
    GdkRectangle work={0,0,1024,768};
    if (monitor) gdk_monitor_get_workarea(monitor,&work);
    /* Headless Broadway displays can report an empty work area. */
    if (work.width<=0) work.width=1024;
    if (work.height<=0) work.height=768;
    /* Leave room for the title bar, borders and client-side shadows. */
    gtk_window_set_default_size(GTK_WINDOW(dialog),MIN(760,work.width*4/5),MIN(720,work.height*4/5));
    GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_AUTOMATIC,GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),scroll,TRUE,TRUE,0);
    GtkWidget *box=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);
    gtk_container_set_border_width(GTK_CONTAINER(box),12);
    gtk_container_add(GTK_CONTAINER(scroll),box);
    populate(box);
    /* Focusing a credit link would scroll past the introduction on opening. */
    gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog),GTK_RESPONSE_CLOSE));
    gtk_widget_show_all(dialog);
    gtk_dialog_run(GTK_DIALOG(dialog)); gtk_widget_destroy(dialog);
}

static void show_about(GtkWidget *widget, gpointer data) {
    show_reference(widget,data,"About · Linrad DVB",populate_about);
}

static void show_help(GtkWidget *widget, gpointer data) {
    show_reference(widget,data,"Help · Linrad DVB",populate_help);
}

static void hackrf_amp_changed(GtkComboBox *box, gpointer data) {
    App *a=data;
    const char *mode=gtk_combo_box_get_active_id(box);
    if (a->running || !mode) return;
    g_key_file_set_string(a->config,"hackrf","rf_amp",mode);
    refresh_preview(a);
}

typedef struct {
    App *app;
    GtkListStore *model;
    GtkWidget *label, *fields[3];
} ConverterPreview;

static void converter_preview_refresh(GtkWidget *edited, gpointer data) {
    ConverterPreview *p=data;
    double rf=moon_center(p->app);
    double lo=0;
    GtkTreeModel *model=GTK_TREE_MODEL(p->model);
    GtkTreeIter it;
    gboolean any=gtk_tree_model_get_iter_first(model,&it);
    for (gboolean valid=any;valid;valid=gtk_tree_model_iter_next(model,&it)) {
        gint64 low,high,offset;
        gtk_tree_model_get(model,&it,0,&low,1,&high,2,&offset,-1);
        if (rf>=low && rf<=high) { lo=offset; break; }
    }
    if (!any && !converter_ranges_active(p->app)) lo=converter_lo(p->app,rf);
    double low=gtk_spin_button_get_value(GTK_SPIN_BUTTON(p->fields[0]));
    double high=gtk_spin_button_get_value(GTK_SPIN_BUTTON(p->fields[1]));
    gboolean draft=edited && rf>=low && rf<=high;
    if (draft) lo=gtk_spin_button_get_value(GTK_SPIN_BUTTON(p->fields[2]));
    if (p->app->standard==4 && p->app->source==2 &&
        g_key_file_get_boolean(p->app->config,"dab","mixer_enabled",NULL)) lo=0;
    char *text=g_strdup_printf("SDR/IF = IQ center − converter LO\n"
        "%s%.6f − (%+.6f) = %.6f MHz",
        draft ? "Entered range: " : "",rf/1e6,lo/1e6,(rf-lo)/1e6);
    gtk_label_set_text(GTK_LABEL(p->label),text);
    g_free(text);
}

static void converter_ranges_clicked(GtkButton *button,gpointer data) {
    (void)button;
    App *a=data;
    if (!hardware_source(a) || a->running) return;
    const char *source=sources[a->source];
    char *title=g_strdup_printf("Converter ranges · %s",source_labels[a->source]);
    GtkWidget *dialog=gtk_dialog_new_with_buttons(title,GTK_WINDOW(a->config_dialog),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "Cancel",GTK_RESPONSE_CANCEL,"Apply",GTK_RESPONSE_APPLY,NULL);
    g_free(title);
    GtkWidget *grid=gtk_grid_new();
    gtk_container_set_border_width(GTK_CONTAINER(grid),12);
    gtk_grid_set_row_spacing(GTK_GRID(grid),6);
    gtk_grid_set_column_spacing(GTK_GRID(grid),10);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),grid);
    GtkListStore *model=gtk_list_store_new(3,G_TYPE_INT64,G_TYPE_INT64,G_TYPE_INT64);
    GtkWidget *view=gtk_tree_view_new_with_model(GTK_TREE_MODEL(model));
    const char *labels[]={"From RF (Hz)","Through RF (Hz)","LO offset (Hz)"};
    GtkWidget *field[3];
    for (int i=0;i<3;i++) {
        gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(view),-1,labels[i],
            gtk_cell_renderer_text_new(),"text",i,NULL);
        field[i]=spin(grid,labels[i],1+i,i==2 ? -1e12 : 0,1e12,1);
    }
    GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL);
    gtk_widget_set_size_request(scroll,450,160);
    gtk_container_add(GTK_CONTAINER(scroll),view);
    gtk_grid_attach(GTK_GRID(grid),scroll,0,0,2,1);
    gsize count=0;
    double *values=g_key_file_get_double_list(a->config,"converter_ranges",source,&count,NULL);
    GtkTreeIter iter;
    for (gsize i=0;i+2<count;i+=3)
        gtk_list_store_insert_with_values(model,&iter,-1,0,(gint64)values[i],1,(gint64)values[i+1],2,(gint64)values[i+2],-1);
    g_free(values);
    enum { ADD_RANGE=1, REMOVE_RANGE };
    gtk_dialog_add_button(GTK_DIALOG(dialog),"Add range",ADD_RANGE);
    gtk_dialog_add_button(GTK_DIALOG(dialog),"Remove selected",REMOVE_RANGE);
    GtkWidget *message=gtk_label_new("Outside the listed RF ranges the converter offset is zero.");
    gtk_grid_attach(GTK_GRID(grid),message,0,5,2,1);
    ConverterPreview preview={a,model,gtk_label_new(NULL),{field[0],field[1],field[2]}};
    gtk_label_set_xalign(GTK_LABEL(preview.label),0);
    gtk_grid_attach(GTK_GRID(grid),preview.label,0,4,2,1);
    for (int i=0;i<3;i++)
        g_signal_connect(field[i],"value-changed",G_CALLBACK(converter_preview_refresh),&preview);
    converter_preview_refresh(NULL,&preview);
    gtk_widget_show_all(dialog);
    for (;;) {
        int response=gtk_dialog_run(GTK_DIALOG(dialog));
        if (response==REMOVE_RANGE) {
            if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)),NULL,&iter))
                gtk_list_store_remove(model,&iter);
            converter_preview_refresh(NULL,&preview);
            continue;
        }
        if (response==ADD_RANGE) {
            gint64 row[3];
            for (int i=0;i<3;i++) {
                gtk_spin_button_update(GTK_SPIN_BUTTON(field[i]));
                row[i]=(gint64)gtk_spin_button_get_value(GTK_SPIN_BUTTON(field[i]));
            }
            gboolean overlaps=FALSE;
            for (gboolean ok=gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model),&iter);ok;
                 ok=gtk_tree_model_iter_next(GTK_TREE_MODEL(model),&iter)) {
                gint64 low,high;
                gtk_tree_model_get(GTK_TREE_MODEL(model),&iter,0,&low,1,&high,-1);
                overlaps |= row[0]<=high && row[1]>=low;
            }
            if (row[0]>row[1] || overlaps) {
                gtk_label_set_text(GTK_LABEL(message),overlaps ? "This range overlaps an existing range." :
                    "The end frequency must be at least the start frequency.");
                continue;
            }
            gtk_list_store_insert_with_values(model,&iter,-1,0,row[0],1,row[1],2,row[2],-1);
            gtk_label_set_text(GTK_LABEL(message),"");
            converter_preview_refresh(NULL,&preview);
            continue;
        }
        if (response==GTK_RESPONSE_APPLY) {
            double rf=moon_center(a);
            GArray *rows=g_array_new(FALSE,FALSE,sizeof(double));
            for (gboolean ok=gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model),&iter);ok;
                 ok=gtk_tree_model_iter_next(GTK_TREE_MODEL(model),&iter)) {
                gint64 low,high,offset;
                gtk_tree_model_get(GTK_TREE_MODEL(model),&iter,0,&low,1,&high,2,&offset,-1);
                double row[]={low,high,offset};
                g_array_append_vals(rows,row,3);
            }
            if (rows->len) {
                g_key_file_set_double_list(a->config,"converter_ranges",source,(double *)rows->data,rows->len);
                store_converter_tuning(a,rf);
            } else if (converter_ranges_active(a)) {
                g_key_file_remove_key(a->config,"converter_ranges",source,NULL);
                g_key_file_set_double(a->config,source,"lo_offset",0);
                store_converter_tuning(a,rf);
            }
            g_array_unref(rows);
            source_changed(a->source_box,a);
        }
        break;
    }
    gtk_widget_destroy(dialog);
    g_object_unref(model);
}

static void create_config(App *a) {
    a->config_dialog = gtk_dialog_new_with_buttons("SDR · input and hardware", GTK_WINDOW(a->window),
        GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_MODAL, "Close", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(a->config_dialog), 620, -1);
    a->hardware = gtk_grid_new();
    gtk_container_set_border_width(GTK_CONTAINER(a->hardware), 12);
    gtk_grid_set_row_spacing(GTK_GRID(a->hardware), 8);
    gtk_grid_set_column_spacing(GTK_GRID(a->hardware), 12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->config_dialog))), a->hardware, TRUE, TRUE, 0);
    a->source_box = combo(a->hardware, "Input / SDR", 0, source_labels, G_N_ELEMENTS(source_labels), a->source);
    gtk_widget_set_name(a->source_box,"sdr-input");
    a->rate_box = spin(a->hardware, "Sample rate (samples/s)", 1, 1, 100000000, 100000);
    a->sdriq_rate_box = gtk_combo_box_text_new();
    gtk_grid_attach(GTK_GRID(a->hardware), a->sdriq_rate_box, 1, 1, 1, 1);
    for (unsigned i = 0; i < G_N_ELEMENTS(sdriq_rates); ++i) {
        char *rate_id = g_strdup_printf("%d", sdriq_rates[i]);
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(a->sdriq_rate_box), rate_id, rate_id); g_free(rate_id);
    }
    gtk_widget_set_no_show_all(a->rate_box, TRUE);
    gtk_widget_set_no_show_all(a->sdriq_rate_box, TRUE);
    a->format_box = combo(a->hardware, "IQ format", 2, (const char *[]) {"s16", "u8"}, 2, 0);
    a->hardware_stack = gtk_stack_new();
    gtk_grid_attach(GTK_GRID(a->hardware), a->hardware_stack, 0, 3, 2, 1);
    for (int source=0; source<(int)G_N_ELEMENTS(sources); ++source) {
        GtkWidget *grid = gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(grid), 8); gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
        gtk_stack_add_named(GTK_STACK(a->hardware_stack), grid, sources[source]);
        if (!source) {
            a->ip_box = entry_field(grid, "UDP bind address", 0, a, "linrad", "ip");
            a->port_box = spin(grid, "UDP port", 1, 1, 65535, 1);
            a->header_box = spin(grid, "Header (bytes)", 2, 0, 65534, 1);
            a->center_box = spin(grid, "Receive frequency (MHz)", 3, 0, 100000, 1);
            gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->center_box), 6);
            gtk_widget_set_tooltip_text(a->center_box, "Set Linrad's center frequency here for the MHz scale. This does not tune Linrad.");
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->port_box), integer_setting(a, "linrad", "port", 1, 65535));
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->header_box), integer_setting(a, "linrad", "header_bytes", 0, 65534));
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->center_box), g_key_file_get_double(a->config, "linrad", "frequency", NULL)/1e6);
        } else if (source==SOURCE_MT_EXPRESS) {
            a->mt_scan=gtk_check_button_new_with_label("Scan spectrum and waterfall with second tuner");
            gtk_widget_set_margin_start(a->mt_scan,12);
            gtk_widget_set_no_show_all(a->mt_scan,TRUE);
            gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->config_dialog))),a->mt_scan,FALSE,FALSE,0);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mt_scan),mt_setting(a,"scan")!=0);
            g_signal_connect(a->mt_scan,"toggled",G_CALLBACK(mt_changed),a);
            a->mt_mode=combo(grid,"Standard",0,standards,2,0);
            a->mt_input=combo(grid,"Antenna input",1,(const char *[]){"A","B"},2,1);
            a->mt_rate=spin(grid,"Symbol rate (sym/s)",2,70000,10000000,1000);
            a->mt_code=combo(grid,"Modulation / FEC",3,NULL,0,-1);
            a->mt_search=spin(grid,"AFC search ±kHz (0 = automatic)",4,0,30000,1);
            gtk_grid_attach(GTK_GRID(grid),gtk_label_new("LNB power permanently off"),0,5,2,1);
            GtkWidget *advanced=gtk_expander_new("Carrier recovery (−1 = default)");
            GtkWidget *loops=gtk_grid_new();
            gtk_grid_attach(GTK_GRID(grid),advanced,0,6,2,1);
            gtk_container_add(GTK_CONTAINER(advanced),loops);
            const char *labels[]={"Carrier loop alpha code","Carrier loop beta code","Lock acquire threshold","Lock release threshold"};
            for (unsigned i=0;i<G_N_ELEMENTS(mt_loop_keys);++i) {
                a->mt_loop[i]=spin(loops,labels[i],i,-1,i<2 ? 63 : 255,1);
                g_signal_connect(a->mt_loop[i],"value-changed",G_CALLBACK(mt_changed),a);
            }
            a->mt_dx=gtk_check_button_new_with_label("DX relock at last carrier offset");
            gtk_widget_set_tooltip_text(a->mt_dx,"After loss of lock, try the last received carrier offset once, then resume normal acquisition.");
            gtk_grid_attach(GTK_GRID(loops),a->mt_dx,0,4,2,1);
            g_signal_connect(a->mt_dx,"toggled",G_CALLBACK(mt_changed),a);
            a->mt_detector[0]=combo(loops,"Loop 1 phase detector",5,(const char *[]){"Costas","Citroen 1","Citroen 2"},3,0);
            a->mt_detector[1]=combo(loops,"Loop 2 phase detector",6,(const char *[]){"C/N > 7 dB","C/N < 7 dB","Native"},3,2);
            GtkWidget *fields[]={a->mt_detector[0],a->mt_detector[1],a->mt_mode,a->mt_input,a->mt_rate,a->mt_code,a->mt_search};
            for (unsigned i=0;i<G_N_ELEMENTS(fields);++i)
                g_signal_connect(fields[i],GTK_IS_SPIN_BUTTON(fields[i]) ? "value-changed" : "changed",G_CALLBACK(mt_changed),a);
#ifdef HAVE_RTL_DVBT
        } else if (source==SOURCE_RTL_DVBT) {
            a->rtl_device=combo(grid,"DVB frontend",0,NULL,0,-1);
            GtkWidget *refresh=gtk_button_new_with_label("Refresh");
            gtk_grid_attach(GTK_GRID(grid),refresh,2,0,1,1);
            g_signal_connect(refresh,"clicked",G_CALLBACK(rtl_devices_refresh),a);
            g_signal_connect(a->rtl_device,"changed",G_CALLBACK(rtl_input_changed),a);
            rtl_devices_refresh(NULL,a);
            for (guint i=0;i<G_N_ELEMENTS(rtl_dvbt_options);i++) {
                GtkWidget *box=a->rtl_options[i]=combo(grid,rtl_dvbt_options[i].label,i+1,NULL,0,-1);
                for (int j=0;rtl_dvbt_options[i].values[j];j++) {
                    const char *value=rtl_dvbt_options[i].values[j];
                    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(box),value,value);
                }
                char *value=setting(a,"rtl_dvbt",rtl_dvbt_options[i].key);
                gtk_combo_box_set_active_id(GTK_COMBO_BOX(box),value); g_free(value);
                g_signal_connect(box,"changed",G_CALLBACK(rtl_input_changed),a);
            }
#endif
        } else if (source==SOURCE_KNUCKER) {
            a->knucker_program=entry_field(grid,"Path to CombiTunerExpress binary",0,a,"paths","knucker");
            gtk_entry_set_placeholder_text(GTK_ENTRY(a->knucker_program),"/home/pi/dvbt/CombiTunerExpress");
            gtk_widget_set_tooltip_text(a->knucker_program,
                "Ryde installation: /home/pi/dvbt/CombiTunerExpress\nRyde clone: configs/dvbt/CombiTunerExpress inside the checkout.");
            g_signal_connect(a->knucker_program,"changed",G_CALLBACK(knucker_program_changed),a);
            GtkWidget *clone_hint=gtk_label_new(
                "The official BATC binary requires 32-bit ARM Linux (armhf) support.\n"
                "A Ryde clone is sufficient. Set the path to\nconfigs/dvbt/CombiTunerExpress inside your clone.");
            gtk_label_set_xalign(GTK_LABEL(clone_hint),0);
            gtk_grid_attach(GTK_GRID(grid),clone_hint,0,1,2,1);
            GtkWidget *link=gtk_link_button_new_with_label(
                "https://github.com/BritishAmateurTelevisionClub/ryde-build/blob/master/configs/dvbt/CombiTunerExpress",
                "Download CombiTunerExpress for Raspberry Pi from BATC");
            gtk_grid_attach(GTK_GRID(grid),link,0,2,2,1);
        } else if (source==SOURCE_FILE) {
            a->file_path=entry_field(grid,"IQ file",0,a,"file","path");
            gtk_editable_set_editable(GTK_EDITABLE(a->file_path),FALSE);
            GtkWidget *browse=gtk_button_new_with_label("Browse…");
            gtk_grid_attach(GTK_GRID(grid),browse,2,0,1,1);
            g_signal_connect(browse,"clicked",G_CALLBACK(choose_iq_file),a);
            a->file_format=combo(grid,"File format",1,file_formats,G_N_ELEMENTS(file_formats),0);
            a->file_header=spin(grid,"Skip header (bytes)",2,0,100000000,1);
            a->file_center=spin(grid,"Recording center (MHz)",3,0,1000000,1);
            gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->file_center),6);
            a->file_details=gtk_label_new("");
            gtk_label_set_xalign(GTK_LABEL(a->file_details),0);
            gtk_label_set_line_wrap(GTK_LABEL(a->file_details),TRUE);
            gtk_label_set_line_wrap_mode(GTK_LABEL(a->file_details),PANGO_WRAP_WORD_CHAR);
            gtk_label_set_max_width_chars(GTK_LABEL(a->file_details),65);
            a->file_minute=gtk_check_button_new_with_label("Start playback on the next whole minute");
            gtk_grid_attach(GTK_GRID(grid),a->file_minute,0,4,3,1);
            gtk_grid_attach(GTK_GRID(grid),a->file_details,0,5,3,1);
            g_signal_connect(a->file_minute,"toggled",G_CALLBACK(file_options_changed),a);
            g_signal_connect(a->file_format,"changed",G_CALLBACK(file_options_changed),a);
            g_signal_connect(a->file_header,"value-changed",G_CALLBACK(file_options_changed),a);
            g_signal_connect(a->file_center,"value-changed",G_CALLBACK(file_options_changed),a);
        } else {
            const char *keys[] = {"args", "images", "antenna"};
            const char *labels[] = {"Device arguments", "UHD images (B210)", "Antenna"};
            const char *net_keys[] = {"ip", "port", "bind"};
            const char *net_labels[] = {"Afedri IP address", "TCP / UDP port", "UDP bind address"};
            for (int field=0; field<((source == SOURCE_PLUTO || source == SOURCE_FCDPP || source == SOURCE_AIRSPYHF || source == SOURCE_AIRSPYR2 || (rx_rsp(sources[source]) && source != SOURCE_RSP2)) ? 1 : 3); ++field) {
                if (source==2 && field==2) {
                    char *port=b210_receive_port(a);
                    a->b210_input_box=combo(grid,"Antenna port",field,b210_ports,G_N_ELEMENTS(b210_ports),
                        find_choice(port,b210_ports,G_N_ELEMENTS(b210_ports)));
                    g_free(port);
                    g_signal_connect(a->b210_input_box,"changed",G_CALLBACK(b210_port_changed),a);
                    continue;
                }
                if ((source == SOURCE_LIME || source == SOURCE_RSP2) && field == 1) continue;
                GtkWidget *entry = entry_field(grid, source == SOURCE_PLUTO ? "Pluto URI (empty = USB auto)" : source == SOURCE_AFEDRI ? net_labels[field] : labels[field],
                    field, a, sources[source], source == SOURCE_AFEDRI ? net_keys[field] : keys[field]);
                if (source == SOURCE_PLUTO) gtk_widget_set_tooltip_text(entry,"Pluto / PlutoSky, native libiio RX1, as in atv-receiver-analog. Empty: automatic USB selection; or usb:... / ip:192.168.2.1. Requires the Pluto Windows USB driver for USB access.");
                if (source == SOURCE_LIME) gtk_widget_set_tooltip_text(entry, field == 0 ? "Empty for a single device, or serial=SERIAL to select a Mini. Native LimeSuite RX channel 0." : "AUTO switches LNAW below 2 GHz / LNAH from 2 GHz; or select LNAW or LNAH explicitly.");
                if (source == SOURCE_FCDPP) gtk_widget_set_tooltip_text(entry, "Optional: hid=/dev/hidrawN,lna=0|1,mixer=0|1. Gain arrows set IF gain (0..59 dB). If the spectrum collapses at high IF gain, reduce IF gain or try lna=1,mixer=0 while stopped. The usable gain depends on the mixer setting and input signal.");
                if (source == SOURCE_AIRSPYR2) gtk_widget_set_tooltip_text(entry,"SoapyAirspy + libairspy. Optional serial=HEX selects a device. 24..1700 MHz; 10 MS/s or experimental 2.5 MS/s. Gain setting 0..45 distributes LNA/MIX/VGA steps; not calibrated dB. Bias tee off by default.");
                if (source == SOURCE_AIRSPYHF) gtk_widget_set_tooltip_text(entry,"SoapyAirspyHF: driver=airspyhf,serial=HEX (serial optional). Connect the VHF input: 64..260 MHz. VHF gain is automatic; sample rate is checked against the device at start.");
                if (rx_rsp(sources[source])) gtk_widget_set_tooltip_text(entry,"SoapySDRPlay3 and SDRplay API v3 required. Optional serial=SERIAL selects a device. The selected RSP model is checked at start. Gain arrows adjust IF reduction (20..59 dB); higher means less gain. RF reduction state is 0.");
                if (source == SOURCE_RSP2 && field == 2) {
                    gtk_entry_set_placeholder_text(GTK_ENTRY(entry),"Antenna A");
                    gtk_widget_set_tooltip_text(entry,"Antenna A (default), Antenna B or Hi-Z.");
                }
                a->hardware_entries[source][field] = entry;
                g_signal_connect(entry, "changed", G_CALLBACK(hardware_entry_changed), a);
            }
            if (source == SOURCE_PLUTO) add_pluto_buffer_combo(grid,a);
            if (source == 2) {
                GtkWidget *label=gtk_label_new("Clock reference");
                gtk_widget_set_halign(label,GTK_ALIGN_START);
                gtk_grid_attach(GTK_GRID(grid),label,0,3,1,1);
                GtkWidget *box=gtk_combo_box_text_new();
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(box),"internal","Internal");
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(box),"external","External (10 MHz)");
                char *clock=setting(a,"b210","clock_source");
                gtk_combo_box_set_active_id(GTK_COMBO_BOX(box),clock);
                g_free(clock);
                gtk_grid_attach(GTK_GRID(grid),box,1,3,1,1);
                g_signal_connect(box,"changed",G_CALLBACK(b210_clock_changed),a);
            }
            if (source == 1) {
                GtkWidget *label=gtk_label_new("RF amplifier (AMP)");
                gtk_widget_set_halign(label,GTK_ALIGN_START);
                gtk_grid_attach(GTK_GRID(grid),label,0,3,1,1);
                a->hackrf_amp_box=gtk_combo_box_text_new();
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(a->hackrf_amp_box),"auto","Auto (follow gain)");
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(a->hackrf_amp_box),"off","Off");
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(a->hackrf_amp_box),"on","On");
                char *mode=setting(a,"hackrf","rf_amp");
                gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->hackrf_amp_box),mode); g_free(mode);
                gtk_widget_set_tooltip_text(a->hackrf_amp_box,"Switch the internal RF preamplifier on or off. Auto enables it when LNA reaches 40 dB. AMP is separate from the displayed LNA/VGA gain. Stop reception to change; W saves settings.");
                gtk_grid_attach(GTK_GRID(grid),a->hackrf_amp_box,1,3,1,1);
                g_signal_connect(a->hackrf_amp_box,"changed",G_CALLBACK(hackrf_amp_changed),a);
                GtkWidget *note=gtk_label_new("Gain arrows: LNA 0–40 dB first, with VGA at 12 dB.\nThen VGA 12–24 dB. W saves settings.");
                gtk_label_set_xalign(GTK_LABEL(note),0);
                gtk_grid_attach(GTK_GRID(grid),note,0,4,2,1);
            }
            if (source == SOURCE_FCDPP) {
                GtkWidget *note = gtk_label_new("Fixed 192 kS/s · IF gain 0–59 dB\nUse narrowband DVB settings, e.g. DVB-T 40 kHz.\nTuning: 0.15–240 MHz and 420–1900 MHz.\nSpectrum disappears at high gain? Reduce IF gain\nor try lna=1,mixer=0 in Device arguments.");
                gtk_label_set_xalign(GTK_LABEL(note), 0);
                gtk_grid_attach(GTK_GRID(grid), note, 0, 1, 2, 1);
            }
        }
    }
    a->frequency_box = spin(a->hardware, "SDR / IF (kHz)", 4, 1000, 6000000.0, 1);
    a->offset_box = spin(a->hardware, "LO offset (kHz)", 5, -1e9, 1e9, 1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->offset_box), 3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->offset_box), 0);
    gtk_widget_set_tooltip_text(a->offset_box, "Display = SDR frequency + LO offset. For 436 MHz via 28 MHz: 408000 kHz.");
    a->converter_ranges_button=gtk_button_new_with_label("Converter ranges…");
    gtk_grid_attach(GTK_GRID(a->hardware),a->converter_ranges_button,2,5,1,1);
    g_signal_connect(a->converter_ranges_button,"clicked",G_CALLBACK(converter_ranges_clicked),a);

    a->step_box = spin(a->hardware, "Tuning step (Hz)", 7, 1, 10000000, 100);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->step_box), 1000);
    a->frequency_calculation = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(a->frequency_calculation), 0);
    gtk_label_set_selectable(GTK_LABEL(a->frequency_calculation), TRUE);
    gtk_label_set_line_wrap(GTK_LABEL(a->frequency_calculation), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(a->frequency_calculation), 70);
    gtk_grid_attach(GTK_GRID(a->hardware), a->frequency_calculation, 0, 8, 2, 1);
    GtkWidget *hint = gtk_label_new("Changes apply to this session. Press W in the main window to save them.");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_grid_attach(GTK_GRID(a->hardware), hint, 0, 9, 2, 1);
    g_signal_connect(a->config_dialog, "response", G_CALLBACK(config_response), a);
    g_signal_connect(a->config_dialog, "delete-event", G_CALLBACK(config_close), a);
}

static GtkWidget *settings_dialog(App *a, const char *title, GtkWidget **grid) {
    GtkWidget *dialog = gtk_dialog_new_with_buttons(title, GTK_WINDOW(a->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, "Close", GTK_RESPONSE_CLOSE, NULL);
    *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(*grid), 8); gtk_grid_set_column_spacing(GTK_GRID(*grid), 12);
    gtk_container_set_border_width(GTK_CONTAINER(*grid), 12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), *grid, TRUE, TRUE, 0);
    return dialog;
}

static void hide_dialog(GtkDialog *dialog, gint response, gpointer data) {
    (void)response; (void)data; gtk_widget_hide(GTK_WIDGET(dialog));
}

static gboolean hide_dialog_close(GtkWidget *widget, GdkEvent *event, gpointer data) {
    (void)event; (void)data; gtk_widget_hide(widget); return TRUE;
}

static void show_mode(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data; gtk_widget_show_all(a->mode_dialog);
    scatter_refresh(a);
    gtk_window_resize(GTK_WINDOW(a->mode_dialog),1,1);
    gtk_window_present(GTK_WINDOW(a->mode_dialog));
}

static void show_renderer(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data; gtk_widget_show_all(a->renderer_dialog);
    gtk_window_present(GTK_WINDOW(a->renderer_dialog));
}

static void show_tci(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data; gtk_widget_show_all(a->tci_dialog);
    gtk_window_present(GTK_WINDOW(a->tci_dialog));
}

static void show_diagnostics(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data; gtk_widget_show_all(a->diagnostics_dialog);
    gtk_window_present(GTK_WINDOW(a->diagnostics_dialog));
}

static void bearing_refresh(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    if (!a->bearing_dialog) return;
    char *configured=g_key_file_get_string(a->config,"logging","my_locator",NULL);
    char *from=g_ascii_strup(configured ? configured : "",-1);
    char *to=g_ascii_strup(gtk_entry_get_text(GTK_ENTRY(a->bearing_target)),-1);
    g_free(configured); g_strstrip(from); g_strstrip(to);
    gtk_label_set_text(GTK_LABEL(a->bearing_from),*from ? from : "Not set");
    gtk_label_set_text(GTK_LABEL(a->bearing_distance),"—");
    gtk_label_set_text(GTK_LABEL(a->bearing_direction),"—");
    const char *message="";
    double distance, direction;
    if (!maidenhead_center(from,NULL,NULL))
        message="Set a valid My Locator in Log → My Station first.";
    else if (!*to)
        message="Enter the destination Maidenhead locator.";
    else if (!maidenhead_bearing(from,to,&distance,&direction))
        message="Enter a valid 2, 4, 6 or 8 character locator (for example JO22AA).";
    else {
        char *km=g_strdup_printf("%.0f km",distance);
        gtk_label_set_text(GTK_LABEL(a->bearing_distance),km); g_free(km);
        if (isfinite(direction)) {
            /* Modulo after rounding keeps almost-north bearings at 0°, not 360°. */
            char *degrees=g_strdup_printf("%d°",((int)lround(direction))%360);
            gtk_label_set_text(GTK_LABEL(a->bearing_direction),degrees); g_free(degrees);
        } else message=distance<1e-6 ? "Same location: no bearing to calculate." :
            "Opposite points on Earth: no unique bearing.";
    }
    gtk_label_set_text(GTK_LABEL(a->bearing_message),message);
    g_free(from); g_free(to);
}

static void bearing_response(GtkDialog *dialog, gint response, gpointer data) {
    if (response==GTK_RESPONSE_APPLY) { bearing_refresh(NULL,data); return; }
    gtk_widget_hide(GTK_WIDGET(dialog));
}

static void show_bearing(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    if (!a->bearing_dialog) {
        a->bearing_dialog=gtk_dialog_new_with_buttons("Bearing",GTK_WINDOW(a->window),
            GTK_DIALOG_DESTROY_WITH_PARENT,"Calculate",GTK_RESPONSE_APPLY,"Close",GTK_RESPONSE_CLOSE,NULL);
        GtkWidget *grid=gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(grid),10); gtk_grid_set_column_spacing(GTK_GRID(grid),18);
        gtk_container_set_border_width(GTK_CONTAINER(grid),16);
        gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(a->bearing_dialog))),grid);
        a->bearing_from=gtk_label_new(""); a->bearing_target=gtk_entry_new(); uppercase_entry(a->bearing_target);
        a->bearing_distance=gtk_label_new("—"); a->bearing_direction=gtk_label_new("—");
        GtkWidget *fields[]={a->bearing_from,a->bearing_target,a->bearing_distance,a->bearing_direction};
        const char *labels[]={"My Locator","Destination locator","Distance","Bearing"};
        for (unsigned i=0;i<G_N_ELEMENTS(fields);++i) {
            GtkWidget *label=gtk_label_new(labels[i]); gtk_widget_set_halign(label,GTK_ALIGN_START);
            gtk_grid_attach(GTK_GRID(grid),label,0,i,1,1);
            gtk_grid_attach(GTK_GRID(grid),fields[i],1,i,1,1);
            if (i!=1) {
                gtk_label_set_xalign(GTK_LABEL(fields[i]),0);
                gtk_label_set_selectable(GTK_LABEL(fields[i]),TRUE);
            }
        }
        gtk_entry_set_placeholder_text(GTK_ENTRY(a->bearing_target),"JO22AA");
        gtk_entry_set_activates_default(GTK_ENTRY(a->bearing_target),TRUE);
        GtkWidget *hint=gtk_label_new("Short path · true north (0° N, 90° E)\nApproximate distance between locator centres.");
        gtk_label_set_xalign(GTK_LABEL(hint),0);
        gtk_grid_attach(GTK_GRID(grid),hint,0,4,2,1);
        a->bearing_message=gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(a->bearing_message),0);
        gtk_label_set_line_wrap(GTK_LABEL(a->bearing_message),TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(a->bearing_message),50);
        gtk_grid_attach(GTK_GRID(grid),a->bearing_message,0,5,2,1);
        gtk_dialog_set_default_response(GTK_DIALOG(a->bearing_dialog),GTK_RESPONSE_APPLY);
        g_signal_connect(a->bearing_target,"changed",G_CALLBACK(bearing_refresh),a);
        g_signal_connect(a->bearing_dialog,"response",G_CALLBACK(bearing_response),a);
        g_signal_connect(a->bearing_dialog,"delete-event",G_CALLBACK(gtk_widget_hide_on_delete),NULL);
    }
    bearing_refresh(NULL,a);
    gtk_widget_show_all(a->bearing_dialog);
    gtk_window_present(GTK_WINDOW(a->bearing_dialog));
    gtk_widget_grab_focus(a->bearing_target);
}

static void my_station_response(GtkDialog *dialog, gint response, gpointer data) {
    App *a=data;
    if (response==GTK_RESPONSE_ACCEPT) {
        char *callsign=g_ascii_strup(gtk_entry_get_text(GTK_ENTRY(a->my_callsign)),-1);
        char *locator=g_ascii_strup(gtk_entry_get_text(GTK_ENTRY(a->my_locator)),-1);
        g_strstrip(callsign); g_strstrip(locator);
        g_autofree char *email=g_strdup(gtk_entry_get_text(GTK_ENTRY(a->my_email)));
        g_strstrip(email);
        GError *error=NULL;
        gboolean saved=FALSE;
        if (*email && (!strchr(email,'@') || strpbrk(email," \t\n\r") || !g_str_is_ascii(email))) {
            g_set_error_literal(&error,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,"Enter a valid contact email address.");
        } else if (reception_station_valid(callsign,locator,&error)) {
            /* Only update the active settings after the file was saved. */
            GKeyFile *copy=g_key_file_new();
            char *contents=g_key_file_to_data(a->config,NULL,NULL);
            g_key_file_load_from_data(copy,contents,-1,G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS,NULL);
            g_free(contents);
            g_key_file_set_string(copy,"logging","my_callsign",callsign);
            g_key_file_set_string(copy,"logging","my_locator",locator);
            g_key_file_set_string(copy,"logging","my_email",email);
            gsize length;
            contents=g_key_file_to_data(copy,&length,&error);
            GFile *file=g_file_new_for_path(a->config_path);
            saved=contents && g_file_replace_contents(file,contents,length,NULL,FALSE,
                G_FILE_CREATE_PRIVATE,NULL,NULL,&error);
            g_object_unref(file); g_free(contents); g_key_file_unref(copy);
            if (saved) {
                g_key_file_set_string(a->config,"logging","my_callsign",callsign);
                g_key_file_set_string(a->config,"logging","my_locator",locator);
                g_key_file_set_string(a->config,"logging","my_email",email);
                status(a,"My Station saved");
                bearing_refresh(NULL,a);
            }
        }
        g_free(callsign); g_free(locator);
        if (!saved) {
            gtk_label_set_text(GTK_LABEL(a->my_station_error),error ? error->message : "Cannot save My Station.");
            g_clear_error(&error); return;
        }
    }
    gtk_widget_hide(GTK_WIDGET(dialog));
}

static void show_my_station(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    if (a->my_station_dialog && gtk_widget_get_visible(a->my_station_dialog)) {
        gtk_window_present(GTK_WINDOW(a->my_station_dialog)); return;
    }
    if (!a->my_station_dialog) {
        a->my_station_dialog=gtk_dialog_new_with_buttons("My Station",GTK_WINDOW(a->window),
            GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,"Cancel",GTK_RESPONSE_CANCEL,
            "Save",GTK_RESPONSE_ACCEPT,NULL);
        GtkWidget *grid=gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(grid),8); gtk_grid_set_column_spacing(GTK_GRID(grid),12);
        gtk_container_set_border_width(GTK_CONTAINER(grid),12);
        gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(a->my_station_dialog))),grid);
        a->my_callsign=gtk_entry_new(); a->my_locator=gtk_entry_new();
        uppercase_entry(a->my_callsign); uppercase_entry(a->my_locator);
        a->my_email=gtk_entry_new();
        GtkWidget *fields[]={a->my_callsign,a->my_locator,a->my_email};
        const char *labels[]={"My Callsign","My Locator","Contact email"};
        for (unsigned i=0;i<G_N_ELEMENTS(fields);++i) {
            GtkWidget *label=gtk_label_new(labels[i]); gtk_widget_set_halign(label,GTK_ALIGN_START);
            gtk_grid_attach(GTK_GRID(grid),label,0,i,1,1);
            gtk_grid_attach(GTK_GRID(grid),fields[i],1,i,1,1);
            gtk_entry_set_activates_default(GTK_ENTRY(fields[i]),TRUE);
        }
        gtk_entry_set_placeholder_text(GTK_ENTRY(a->my_callsign),"PE1ITR");
        gtk_entry_set_placeholder_text(GTK_ENTRY(a->my_locator),"JO21QK");
        a->my_station_error=gtk_label_new("");
        gtk_label_set_line_wrap(GTK_LABEL(a->my_station_error),TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(a->my_station_error),55);
        gtk_grid_attach(GTK_GRID(grid),a->my_station_error,0,3,2,1);
        gtk_dialog_set_default_response(GTK_DIALOG(a->my_station_dialog),GTK_RESPONSE_ACCEPT);
        g_signal_connect(a->my_station_dialog,"response",G_CALLBACK(my_station_response),a);
        g_signal_connect(a->my_station_dialog,"delete-event",G_CALLBACK(gtk_widget_hide_on_delete),NULL);
    }
    char *callsign=g_key_file_get_string(a->config,"logging","my_callsign",NULL);
    char *locator=g_key_file_get_string(a->config,"logging","my_locator",NULL);
    g_autofree char *email=contest_value(a->config,"logging","my_email");
    gtk_entry_set_text(GTK_ENTRY(a->my_email),email);
    gtk_entry_set_text(GTK_ENTRY(a->my_callsign),callsign ? callsign : "");
    gtk_entry_set_text(GTK_ENTRY(a->my_locator),locator ? locator : "");
    gtk_label_set_text(GTK_LABEL(a->my_station_error),"");
    g_free(callsign); g_free(locator);
    gtk_widget_show_all(a->my_station_dialog);
    gtk_window_present(GTK_WINDOW(a->my_station_dialog));
}

static guint16 configured_tci_port(gpointer data) {
    return integer_setting(data, "usb", "tci_port", 1, 65535);
}

static char *network_status(gpointer data);
static char *network_constellation(gpointer data);

static const char *network_control(gpointer data,const char *command,const char **error);

static void control_toggled(GtkToggleButton *button,gpointer data) {
    App *a=data;
    g_key_file_set_boolean(a->config,"status","control",gtk_toggle_button_get_active(button));
}

static void status_endpoint_toggled(GtkToggleButton *button,gpointer data) {
    App *a=data;
    gboolean enabled=gtk_toggle_button_get_active(button);
    char *message=NULL;
    if (enabled) {
        gtk_spin_button_update(GTK_SPIN_BUTTON(a->status_endpoint_port));
        const char *bind=gtk_entry_get_text(GTK_ENTRY(a->status_endpoint_bind));
        int port=gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->status_endpoint_port));
        GError *error=NULL;
        a->status_http=status_http_start(bind,port,network_status,network_constellation,network_pzn_logo,network_control,configured_tci_port,&a->messages,a,&error);
        if (!a->status_http) {
            message=g_strdup_printf("Cannot start status endpoint: %s",error->message);
            g_clear_error(&error);enabled=FALSE;
            g_signal_handlers_block_by_func(button,status_endpoint_toggled,a);
            gtk_toggle_button_set_active(button,FALSE);
            g_signal_handlers_unblock_by_func(button,status_endpoint_toggled,a);
        } else {
            g_key_file_set_string(a->config,"status","bind",bind);
            g_key_file_set_integer(a->config,"status","port",port);
            if (!strcmp(bind,"0.0.0.0") || !strcmp(bind,"::"))
                message=g_strdup_printf("Status endpoint active on port %d.\nOpen http://RECEIVER-IP:%d/docs for API documentation.",port,port);
            else
                message=g_strdup_printf("API documentation: http://%s%s%s:%d/docs",
                    strchr(bind,':') ? "[" : "",bind,strchr(bind,':') ? "]" : "",port);
        }
    } else {
        status_http_stop(a->status_http);a->status_http=NULL;
        message=g_strdup("Status endpoint disabled");
    }
    refresh_network_info(a);
    g_key_file_set_boolean(a->config,"status","enabled",enabled);
    gtk_widget_set_sensitive(a->status_endpoint_bind,!enabled);
    gtk_widget_set_sensitive(a->status_endpoint_port,!enabled);
    gtk_label_set_text(GTK_LABEL(a->status_endpoint_message),message);
    status(a,message);g_free(message);
}

static void show_radio_outputs(GtkWidget *widget, gpointer data) {
    (void)widget;
    App *a=data;
    GtkWidget *grid, *dialog=settings_dialog(a,"RTP en UECP",&grid);
    const char *labels[]={"Send RTP/Opus audio (WBFM, NICAM, digiNICAM, DAB+)",
                          "Send UECP 5.1 metadata (WBFM, NICAM, digiNICAM)"};
    const char *enabled_keys[]={"rtp_enabled","uecp_enabled"};
    const char *host_keys[]={"rtp_host","uecp_host"};
    const char *port_keys[]={"rtp_port","uecp_port"};
    GtkWidget *enabled[2], *host[2], *port[2];
    for (int i=0;i<2;++i) {
        enabled[i]=gtk_check_button_new_with_label(labels[i]);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(enabled[i]),
            g_key_file_get_boolean(a->config,"renderer",enabled_keys[i],NULL));
        gtk_grid_attach(GTK_GRID(grid),enabled[i],0,3*i,2,1);
        host[i]=entry_field(grid,"Destination IPv4",3*i+1,a,"renderer",host_keys[i]);
        port[i]=spin(grid,"Destination UDP port",3*i+2,1,65535,1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(port[i]),integer_setting(a,"renderer",port_keys[i],1,65535));
    }
    GtkWidget *hint=gtk_label_new("Changes apply at the next receiver start. Press W in the main window to save.");
    gtk_grid_attach(GTK_GRID(grid),hint,0,6,2,1);
    gtk_widget_show_all(dialog);
    while (gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_CLOSE) {
        int i;
        for (i=0;i<2;++i) {
            struct in_addr ip;
            const char *address=gtk_entry_get_text(GTK_ENTRY(host[i]));
            if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(enabled[i])) &&
                (inet_pton(AF_INET,address,&ip)!=1 || ip.s_addr==INADDR_ANY || ip.s_addr==INADDR_BROADCAST)) {
                gtk_label_set_text(GTK_LABEL(hint),i==0 ? "Enter a valid RTP destination IPv4 address." :
                                                          "Enter a valid UECP destination IPv4 address.");
                gtk_widget_grab_focus(host[i]);
                break;
            }
        }
        if (i<2) continue;
        for (i=0;i<2;++i) {
            gtk_spin_button_update(GTK_SPIN_BUTTON(port[i]));
            g_key_file_set_boolean(a->config,"renderer",enabled_keys[i],gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(enabled[i])));
            g_key_file_set_string(a->config,"renderer",host_keys[i],gtk_entry_get_text(GTK_ENTRY(host[i])));
            g_key_file_set_integer(a->config,"renderer",port_keys[i],gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(port[i])));
        }
        break;
    }
    gtk_widget_destroy(dialog);
}

static void show_status_endpoint(GtkWidget *widget,gpointer data) {
    (void)widget;App *a=data;
    if (!a->status_endpoint_dialog) {
        GtkWidget *grid;
        a->status_endpoint_dialog=settings_dialog(a,"Status endpoint",&grid);
        a->status_endpoint_enabled=gtk_check_button_new_with_label("Enable status endpoint");
        gtk_grid_attach(GTK_GRID(grid),a->status_endpoint_enabled,0,0,2,1);
        GtkWidget *label=gtk_label_new("Listen address");
        gtk_widget_set_halign(label,GTK_ALIGN_START);gtk_grid_attach(GTK_GRID(grid),label,0,1,1,1);
        a->status_endpoint_bind=gtk_entry_new();gtk_grid_attach(GTK_GRID(grid),a->status_endpoint_bind,1,1,1,1);
        a->status_endpoint_port=spin(grid,"TCP port",2,1,65535,1);
        char *bind=g_key_file_get_string(a->config,"status","bind",NULL);
        int port=g_key_file_get_integer(a->config,"status","port",NULL);
        gtk_entry_set_text(GTK_ENTRY(a->status_endpoint_bind),bind ? bind : "127.0.0.1");g_free(bind);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->status_endpoint_port),
            a->status_http ? status_http_port(a->status_http) : port>0 && port<=65535 ? port : 8877);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled),a->status_http!=NULL);
        gtk_widget_set_sensitive(a->status_endpoint_bind,a->status_http==NULL);
        gtk_widget_set_sensitive(a->status_endpoint_port,a->status_http==NULL);
        GtkWidget *control=gtk_check_button_new_with_label("Allow remote receiver control");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(control),g_key_file_get_boolean(a->config,"status","control",NULL));
        gtk_grid_attach(GTK_GRID(grid),control,0,5,2,1);
        g_signal_connect(control,"toggled",G_CALLBACK(control_toggled),a);
        GtkWidget *hint=gtk_label_new("All receiver modes · status, measurements and recent logs\n"
            "0.0.0.0: other computers on your network; 127.0.0.1: this computer only.\n"
            "Remote control allows anyone on this network to operate the receiver.\n"
            "Switch off to change address or port. Changes take effect immediately.\n"
            "Press W in the main window to save for the next start.");
        gtk_label_set_line_wrap(GTK_LABEL(hint),TRUE);gtk_label_set_max_width_chars(GTK_LABEL(hint),64);
        gtk_label_set_xalign(GTK_LABEL(hint),0);gtk_grid_attach(GTK_GRID(grid),hint,0,3,2,1);
        char *message=a->status_http ? g_strdup_printf("Status endpoint active on port %u · /docs for API documentation",status_http_port(a->status_http))
            : g_strdup("Status endpoint disabled");
        a->status_endpoint_message=gtk_label_new(message);g_free(message);
        gtk_label_set_selectable(GTK_LABEL(a->status_endpoint_message),TRUE);
        gtk_label_set_line_wrap(GTK_LABEL(a->status_endpoint_message),TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(a->status_endpoint_message),64);
        gtk_label_set_xalign(GTK_LABEL(a->status_endpoint_message),0);
        gtk_grid_attach(GTK_GRID(grid),a->status_endpoint_message,0,4,2,1);
        g_signal_connect(a->status_endpoint_enabled,"toggled",G_CALLBACK(status_endpoint_toggled),a);
        g_signal_connect(a->status_endpoint_dialog,"response",G_CALLBACK(hide_dialog),a);
        g_signal_connect(a->status_endpoint_dialog,"delete-event",G_CALLBACK(hide_dialog_close),a);
    }
    gtk_widget_show_all(a->status_endpoint_dialog);
    gtk_window_present(GTK_WINDOW(a->status_endpoint_dialog));
}

static double file_epoch(App *a) {
    char *path=setting(a,"file","path"), *full=g_canonicalize_filename(path,a->directory);
    IQFileInfo info; double utc=0;
    if (*path && iq_file_read_info(full,&info,NULL)) {
        utc=info.capture_utc_us/1e6; iq_file_info_clear(&info);
    }
    g_free(path); g_free(full); return utc;
}

static GtkWidget *moon_cell(GtkWidget *grid, const char *text, int col, int row, int span, float align) {
    GtkWidget *label=gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label),align);
    gtk_grid_attach(GTK_GRID(grid),label,col,row,span,1);
    return label;
}

static void moon_number(GtkWidget *label, const char *format, double value) {
    char text[64]="—";
    if (isfinite(value)) g_snprintf(text,sizeof(text),format,value);
    gtk_label_set_text(GTK_LABEL(label),text);
}

static void moon_station_refresh(MoonStationRow *row, const char *locator, const MoonLeg *leg, double rf) {
    gtk_label_set_text(GTK_LABEL(row->locator),locator && *locator ? locator : "—");
    moon_number(row->azimuth,"%.2f°",leg->azimuth);
    moon_number(row->elevation,"%+.2f°",leg->elevation);
    moon_number(row->distance,"%.0f km",leg->distance_km);
    moon_number(row->doppler,"%+.1f Hz",rf>0 ? leg->doppler : NAN);
}

static void moon_view_refresh(App *a) {
    a->moon_view_tick=g_get_monotonic_time();
    gboolean supported=a->standard<4 && !hardware_ts_source(a);
    gtk_widget_set_sensitive(a->moon_enable,!a->running && supported);
    gtk_widget_set_sensitive(a->moon_dx,!a->running);
    char *rx=g_key_file_get_string(a->config,"logging","my_locator",NULL);
    if (a->running && moon_enabled(a)) { g_free(rx); rx=g_strdup(a->moon_rx); }
    const char *dx=gtk_entry_get_text(GTK_ENTRY(a->moon_dx));
    MoonSite r,d; MoonPrediction p;
    double tx=configured_channel_hz(a);
    double utc=g_get_real_time()/1e6;
    const char *clock_label="";
    if (a->source==SOURCE_FILE) {
        double sample_utc=a->running ? a->moon_sample_utc : file_epoch(a);
        if (sample_utc) {
            utc=sample_utc;
            clock_label=" · IQ sample time";
        } else clock_label=" · current UTC (display only)";
    } else if (a->running && moon_enabled(a) && a->moon_sample_utc) {
        utc=a->moon_sample_utc;
    }
    gboolean have_rx=maidenhead_center(rx,&r.latitude,&r.longitude);
    gboolean have_dx=maidenhead_center(dx,&d.latitude,&d.longitude);
    gboolean ok=moon_predict(utc,tx>0 ? tx : 0,have_rx ? &r : NULL,have_dx ? &d : NULL,&p);
    if (!ok) {
        p.rx=p.dx=(MoonLeg){NAN,NAN,NAN,NAN};
        p.doppler=NAN;
    }
    moon_station_refresh(&a->moon_rows[0],rx,&p.rx,tx);
    moon_station_refresh(&a->moon_rows[1],dx,&p.dx,tx);
    moon_number(a->moon_shift,"%+.1f Hz",tx>0 ? p.doppler : NAN);
    moon_number(a->moon_echo,"%.9f MHz",tx>0 ? (tx+p.doppler)/1e6 : NAN);
    gboolean mixing=a->running && moon_enabled(a) && a->moon_report_time &&
        a->moon_view_tick-a->moon_report_time<3*G_USEC_PER_SEC;
    moon_number(a->moon_mixer,"%+.1f Hz",mixing ? -a->moon_applied_offset : NAN);
    DecoderStatus *s=&a->decoder_view.status;
    gboolean locked=a->running && !a->stopping && supported && (s->locks & DECODER_OFDM) &&
        a->decoder_view.status_time && a->moon_view_tick-a->decoder_view.status_time<3*G_USEC_PER_SEC;
    moon_number(a->moon_cfo,"%+.1f Hz",locked ? s->cfo_hz+
        (a->standard==2 ? s->dvbt_bin_shift*round(a->sr*8.0/7.0)/2048.0 : 0) : NAN);
    GDateTime *time=g_date_time_new_from_unix_utc((gint64)utc);
    char *stamp=g_date_time_format(time,"%Y-%m-%d %H:%M:%S UTC");
    char *when=g_strconcat(stamp,clock_label,NULL);
    gtk_label_set_text(GTK_LABEL(a->moon_time),when);
    gtk_label_set_text(GTK_LABEL(a->moon_hint),!have_rx ? "Set My Locator under Log → My Station." :
        !have_dx ? "Enter a valid DX locator." : !(tx>0) ? "Set the receive RF frequency in Input to calculate Doppler." :
        !ok ? "Moon prediction unavailable." : "");
    g_free(when); g_free(stamp); g_date_time_unref(time); g_free(rx);
}

static void moon_settings_changed(GtkWidget *widget,gpointer data) {
    (void)widget; App *a=data;
    if (a->running) return;
    char *dx=g_ascii_strup(gtk_entry_get_text(GTK_ENTRY(a->moon_dx)),-1);
    g_key_file_set_string(a->config,"moon","dx_locator",g_strstrip(dx));
    g_free(dx);
    g_key_file_set_boolean(a->config,"moon","enabled",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->moon_enable)));
    moon_view_refresh(a); tuning_refresh(a); refresh_preview(a);
}

static void show_moon(GtkWidget *widget,gpointer data) {
    (void)widget; App *a=data;
    gtk_popover_popdown(GTK_POPOVER(a->log_popover));
    if (!a->moon_dialog) {
        a->moon_dialog=gtk_dialog_new_with_buttons("Astronomical data",GTK_WINDOW(a->window),
            GTK_DIALOG_DESTROY_WITH_PARENT,"Close",GTK_RESPONSE_CLOSE,NULL);
        GtkWidget *grid=gtk_grid_new();
        gtk_container_set_border_width(GTK_CONTAINER(grid),14);
        gtk_grid_set_row_spacing(GTK_GRID(grid),8); gtk_grid_set_column_spacing(GTK_GRID(grid),12);
        gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(a->moon_dialog))),grid);
        gtk_grid_attach(GTK_GRID(grid),gtk_label_new("DX locator (TX)"),0,0,1,1);
        a->moon_dx=gtk_entry_new(); uppercase_entry(a->moon_dx); gtk_entry_set_max_length(GTK_ENTRY(a->moon_dx),8);
        char *dx=g_key_file_get_string(a->config,"moon","dx_locator",NULL);
        gtk_entry_set_text(GTK_ENTRY(a->moon_dx),dx ? dx : ""); g_free(dx);
        gtk_grid_attach(GTK_GRID(grid),a->moon_dx,1,0,1,1);
        a->moon_enable=gtk_check_button_new_with_label("Apply full Doppler to DX grid at reception start");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->moon_enable),g_key_file_get_boolean(a->config,"moon","enabled",NULL));
        gtk_grid_attach(GTK_GRID(grid),a->moon_enable,0,1,2,1);
        GtkWidget *table=gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(table),16);
        gtk_grid_set_row_spacing(GTK_GRID(table),8);
        const char *headers[]={"Station","Locator","Azimuth","Elevation","Moon distance","Doppler shift"};
        for (int col=0;col<6;col++)
            moon_cell(table,headers[col],col,0,1,col<2 ? 0 : 1);
        for (int i=0;i<2;i++) {
            MoonStationRow *row=&a->moon_rows[i];
            moon_cell(table,i==0 ? "RX" : "DX",0,i+1,1,0);
            row->locator=moon_cell(table,"—",1,i+1,1,0);
            row->azimuth=moon_cell(table,"—",2,i+1,1,1);
            row->elevation=moon_cell(table,"—",3,i+1,1,1);
            row->distance=moon_cell(table,"—",4,i+1,1,1);
            gtk_widget_set_tooltip_text(row->distance,"Distance from this station to the centre of the Moon");
            row->doppler=moon_cell(table,"—",5,i+1,1,1);
        }
        gtk_grid_attach(GTK_GRID(table),gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),0,3,6,1);
        moon_cell(table,"Total Doppler shift (DX + RX)",0,4,5,0);
        a->moon_shift=moon_cell(table,"—",5,4,1,1);
        gtk_label_set_selectable(GTK_LABEL(a->moon_shift),TRUE);
        a->moon_time=moon_cell(table,"",0,5,6,0);
        moon_cell(table,"Echo RF",0,6,3,0);
        a->moon_echo=moon_cell(table,"—",3,6,3,1);
        moon_cell(table,"Applied mixer",0,7,3,0);
        a->moon_mixer=moon_cell(table,"—",3,7,3,1);
        moon_cell(table,"Measured decoder CFO",0,8,3,0);
        a->moon_cfo=moon_cell(table,"—",3,8,3,1);
        a->moon_hint=moon_cell(table,"",0,9,6,0);
        GtkWidget *results=gtk_scrolled_window_new(NULL,NULL);
        gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(results),560);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(results),270);
        gtk_widget_set_hexpand(results,TRUE);
        gtk_widget_set_vexpand(results,TRUE);
        gtk_container_add(GTK_CONTAINER(results),table);
        gtk_grid_attach(GTK_GRID(grid),results,0,2,2,1);
        g_signal_connect(a->moon_dx,"changed",G_CALLBACK(moon_settings_changed),a);
        g_signal_connect(a->moon_enable,"toggled",G_CALLBACK(moon_settings_changed),a);
        g_signal_connect(a->moon_dialog,"response",G_CALLBACK(hide_dialog),a);
        g_signal_connect(a->moon_dialog,"delete-event",G_CALLBACK(gtk_widget_hide_on_delete),NULL);
    }
    moon_view_refresh(a);
    gtk_widget_show_all(a->moon_dialog); gtk_window_present(GTK_WINDOW(a->moon_dialog));
}

static void log_menu_selected(GtkWidget *widget, gpointer data) {
    App *a=data;
    gtk_popover_popdown(GTK_POPOVER(a->log_popover));
    if (widget==a->application_log_item) show_diagnostics(widget,a);
    else if (widget==a->my_station_item) show_my_station(widget,a);
    else if (widget==a->bearing_item) show_bearing(widget,a);
    else show_logbook(widget,a);
}

static void diagnostics_response(GtkDialog *dialog, gint response, gpointer data) {
    App *a=data;
    if (response == GTK_RESPONSE_APPLY) {
        gtk_text_buffer_copy_clipboard(gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->log)),
            gtk_widget_get_clipboard(a->log, GDK_SELECTION_CLIPBOARD));
        return;
    }
    gtk_widget_hide(GTK_WIDGET(dialog));
}

static void create_diagnostics(App *a) {
    a->diagnostics_dialog = gtk_dialog_new_with_buttons("Application log", GTK_WINDOW(a->window),
        GTK_DIALOG_DESTROY_WITH_PARENT, "Copy selection", GTK_RESPONSE_APPLY, "Close", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(a->diagnostics_dialog), 800, 500);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->diagnostics_dialog))), box, TRUE, TRUE, 0);
    a->preview = text_panel(box, "Startup command", 100);
    a->log = text_panel(box, "Log", 240);
    gtk_widget_set_tooltip_text(a->log, "Select log text, then click Copy selection or press Ctrl+C.");
    GtkWidget *copy = gtk_dialog_get_widget_for_response(GTK_DIALOG(a->diagnostics_dialog), GTK_RESPONSE_APPLY);
    g_object_bind_property(gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->log)), "has-selection",
        copy, "sensitive", G_BINDING_SYNC_CREATE);
    g_signal_connect(a->diagnostics_dialog, "response", G_CALLBACK(diagnostics_response), a);
    g_signal_connect(a->diagnostics_dialog, "delete-event", G_CALLBACK(hide_dialog_close), a);
}

static void pcm_udp_destination_changed(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    g_key_file_set_string(a->config,"usb","pcm_udp_host",gtk_entry_get_text(GTK_ENTRY(a->pcm_udp_host)));
    g_key_file_set_integer(a->config,"usb","pcm_udp_port",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->pcm_udp_port)));
}
static void pcm_udp_toggled(GtkToggleButton *button, gpointer data) {
    App *a=data;
    gboolean enabled=gtk_toggle_button_get_active(button);
    gtk_spin_button_update(GTK_SPIN_BUTTON(a->pcm_udp_port));
    const char *host=gtk_entry_get_text(GTK_ENTRY(a->pcm_udp_host));
    unsigned port=gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->pcm_udp_port));
    GError *error=NULL;
    if (!usb_receiver_set_pcm_udp(a->usb_receiver,enabled,host,port,&error)) {
        enabled=usb_receiver_pcm_udp_enabled(a->usb_receiver);
        g_signal_handlers_block_by_func(button,pcm_udp_toggled,a);
        gtk_toggle_button_set_active(button,enabled);
        g_signal_handlers_unblock_by_func(button,pcm_udp_toggled,a);
        gtk_label_set_text(GTK_LABEL(a->usb_status),error->message);
        status(a,error->message); g_clear_error(&error);
    }
    g_key_file_set_boolean(a->config,"usb","pcm_udp_enabled",enabled);
    pcm_udp_destination_changed(NULL,a);
    gtk_widget_set_sensitive(a->pcm_udp_host,!enabled);
    gtk_widget_set_sensitive(a->pcm_udp_port,!enabled);
}
static void create_tci(App *a, const char *error) {
    GtkWidget *grid;
    a->tci_dialog=settings_dialog(a,"TCI · USB / FM / FM-DATA receiver",&grid);
    a->usb_port=spin(grid,"TCI port",0,1,65535,1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->usb_port),integer_setting(a,"usb","tci_port",1,65535));
    GtkWidget *level=spin(grid,"TCI audio output (dB)",1,-60,0,1);
    int db=g_key_file_get_integer(a->config,"usb","tci_level_db",NULL);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(level),CLAMP(db,-60,0));
    usb_receiver_set_tci_level(a->usb_receiver,db);
    gtk_widget_set_tooltip_text(level,"0 dB sends the original level. Lower values reduce audio to all TCI clients.");
    g_signal_connect(level,"value-changed",G_CALLBACK(tci_level_changed),a);
    GtkWidget *hint=gtk_label_new("Switch USB / FM / FM-DATA off to change the port. Press W in the main window to save.\n"
        "USB (U), FM (F) or FM-DATA (D) enables the speaker and TCI. Click the spectrum to tune.\n"
        "Page Up / Down: lower / higher frequency; USB 100 Hz, FM / FM-DATA 2.5 kHz.");
    gtk_label_set_line_wrap(GTK_LABEL(hint),TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(hint),60);
    gtk_label_set_xalign(GTK_LABEL(hint),0);
    gtk_grid_attach(GTK_GRID(grid),hint,0,2,2,1);
    a->usb_status=gtk_label_new(error ? error : "USB / FM / FM-DATA off");
    gtk_label_set_line_wrap(GTK_LABEL(a->usb_status),TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(a->usb_status),60);
    gtk_label_set_xalign(GTK_LABEL(a->usb_status),0);
    gtk_grid_attach(GTK_GRID(grid),a->usb_status,0,3,2,1);
    a->pcm_udp_enabled=gtk_check_button_new_with_label("Send PCM audio via UDP");
    gtk_grid_attach(GTK_GRID(grid),a->pcm_udp_enabled,0,4,2,1);
    a->pcm_udp_host=entry_field(grid,"PCM destination IPv4",5,a,"usb","pcm_udp_host");
    a->pcm_udp_port=spin(grid,"PCM UDP port",6,1,65535,1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->pcm_udp_port),integer_setting(a,"usb","pcm_udp_port",1,65535));
    GtkWidget *pcm_hint=gtk_label_new("48 kHz · mono · signed 16-bit little-endian · raw UDP audio\n"
        "Dire Wolf: FM for 1200 AFSK; FM-DATA for 9600 G3RUH.\n"
        "M mutes speakers only; TCI and PCM audio continue.\n"
        "PCM follows the active USB / FM / FM-DATA receiver.\n"
        "Switch PCM off to edit its destination. Press W in the main window to save.");
    gtk_label_set_line_wrap(GTK_LABEL(pcm_hint),TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(pcm_hint),60);
    gtk_label_set_xalign(GTK_LABEL(pcm_hint),0);
    gtk_grid_attach(GTK_GRID(grid),pcm_hint,0,7,2,1);
    g_signal_connect(a->pcm_udp_host,"changed",G_CALLBACK(pcm_udp_destination_changed),a);
    g_signal_connect(a->pcm_udp_port,"value-changed",G_CALLBACK(pcm_udp_destination_changed),a);
    g_signal_connect(a->pcm_udp_enabled,"toggled",G_CALLBACK(pcm_udp_toggled),a);
    gtk_widget_set_sensitive(a->pcm_udp_enabled,a->usb_receiver!=NULL);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->pcm_udp_enabled),
        g_key_file_get_boolean(a->config,"usb","pcm_udp_enabled",NULL));
    g_signal_connect(a->usb_port,"value-changed",G_CALLBACK(usb_port_changed),a);
    g_signal_connect(a->tci_dialog,"response",G_CALLBACK(hide_dialog),a);
    g_signal_connect(a->tci_dialog,"delete-event",G_CALLBACK(hide_dialog_close),a);
}

static void renderer_selection_changed(GtkWidget *widget, gpointer data) {
    App *a=data;
    if (gtk_combo_box_get_active(GTK_COMBO_BOX(a->renderer_box)) == RENDER_SRT) {
        char *url = setting(a, "srt", "url"); GError *error = NULL;
        gboolean valid = srt_output_validate_url(url, &error); g_free(url);
        if (!valid) {
            g_signal_handlers_block_by_func(widget, renderer_selection_changed, a);
            gtk_combo_box_set_active(GTK_COMBO_BOX(widget), a->renderer);
            g_signal_handlers_unblock_by_func(widget, renderer_selection_changed, a);
            gtk_label_set_text(GTK_LABEL(a->renderer_error), "Configure [srt] url in the INI file first.");
            g_clear_error(&error); return;
        }
    }
    selection_changed(widget, data);
    gtk_widget_set_sensitive(a->renderer_program, a->renderer == RENDER_CUSTOM);
    gtk_widget_set_sensitive(a->renderer_args, a->renderer == RENDER_CUSTOM);
    gtk_widget_set_sensitive(a->output_file, a->renderer == RENDER_FILE);
    gtk_widget_set_sensitive(a->udp_enabled, a->renderer == RENDER_EMBEDDED);
    gtk_widget_set_sensitive(a->udp_host, internal_player(a));
    gtk_widget_set_sensitive(a->udp_port, internal_player(a));
    scatter_refresh(a);
}

static gboolean apply_renderer(App *a) {
    if (a->running) return TRUE;
    const char *program = gtk_entry_get_text(GTK_ENTRY(a->renderer_program));
    const char *args = gtk_entry_get_text(GTK_ENTRY(a->renderer_args));
    const char *file = gtk_entry_get_text(GTK_ENTRY(a->output_file));
    GError *error=NULL; char **argv=NULL; int argc;
    if (a->renderer == RENDER_CUSTOM) {
        if (!*program) { gtk_label_set_text(GTK_LABEL(a->renderer_error), "Enter a program name or path."); return FALSE; }
        if (*args && !g_shell_parse_argv(args, &argc, &argv, &error)) {
            gtk_label_set_text(GTK_LABEL(a->renderer_error), error->message); g_clear_error(&error); return FALSE;
        }
        g_strfreev(argv);
    }
    if (a->renderer == RENDER_FILE && !*file) {
        gtk_label_set_text(GTK_LABEL(a->renderer_error), "Enter a filename for the MPEG-TS output."); return FALSE;
    }
    if (internal_player(a)) {
        gboolean enabled = a->renderer == RENDER_UDP || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->udp_enabled));
        const char *host = gtk_entry_get_text(GTK_ENTRY(a->udp_host));
        gtk_spin_button_update(GTK_SPIN_BUTTON(a->udp_port));
        int port = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->udp_port));
        struct in_addr destination;
        if (inet_pton(AF_INET, host, &destination) != 1 ||
            destination.s_addr == INADDR_ANY || destination.s_addr == INADDR_BROADCAST) {
            gtk_label_set_text(GTK_LABEL(a->renderer_error), "Enter a destination IPv4 address, e.g. 127.0.0.1."); return FALSE;
        }
        if (a->renderer == RENDER_EMBEDDED) g_key_file_set_boolean(a->config, "renderer", "udp_enabled", enabled);
        g_key_file_set_string(a->config, "renderer", "udp_host", host);
        g_key_file_set_integer(a->config, "renderer", "udp_port", port);
    }
    gboolean data_enabled = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->dsmcc_enabled));
    const char *data_host = gtk_entry_get_text(GTK_ENTRY(a->dsmcc_host));
    struct in_addr data_address;
    if (data_enabled && (inet_pton(AF_INET, data_host, &data_address) != 1 ||
        data_address.s_addr == INADDR_ANY || data_address.s_addr == INADDR_BROADCAST)) {
        gtk_label_set_text(GTK_LABEL(a->renderer_error), "Enter a DSM-CC destination IPv4 address.");
        return FALSE;
    }
    gtk_spin_button_update(GTK_SPIN_BUTTON(a->dsmcc_port));
    g_key_file_set_boolean(a->config, "renderer", "dsmcc_enabled", data_enabled);
    g_key_file_set_string(a->config, "renderer", "dsmcc_host", data_host);
    g_key_file_set_integer(a->config, "renderer", "dsmcc_port",
        gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->dsmcc_port)));
    /* Only store active fields, so an unfinished inactive command cannot break a later preview. */
    if (a->renderer == RENDER_CUSTOM) {
        g_key_file_set_string(a->config, "paths", "custom_renderer", program);
        g_key_file_set_string(a->config, "renderer", "args", args);
    }
    if (ts_playback(a) && a->renderer == RENDER_FILE) g_key_file_set_string(a->config, "renderer", "output_file", file);
    gtk_label_set_text(GTK_LABEL(a->renderer_error), "");
    refresh_preview(a); return TRUE;
}

static void renderer_response(GtkDialog *dialog, gint response, gpointer data) {
    (void)response; if (apply_renderer(data)) gtk_widget_hide(GTK_WIDGET(dialog));
}

static gboolean renderer_close(GtkWidget *widget, GdkEvent *event, gpointer data) {
    (void)event; renderer_response(GTK_DIALOG(widget), GTK_RESPONSE_CLOSE, data); return TRUE;
}

static void dvbs_acquisition_changed(GtkComboBox *box, gpointer data) {
    App *a=data;
    int index=gtk_combo_box_get_active(box);
    if (index<0) return;
    g_key_file_set_string(a->config,"leandvb","dvbs_acquisition",dvbs_acquisition_modes[index]);
    if (!a->running) refresh_preview(a);
}

static void ldpc_settings_changed(GtkWidget *widget, gpointer data) {
    (void)widget; App *a=data;
    int mode=gtk_combo_box_get_active(GTK_COMBO_BOX(a->ldpc_mode_box));
    g_key_file_set_string(a->config,"leandvb","ldpc_mode",mode ? "bitflip" : "soft");
    g_key_file_set_integer(a->config,"leandvb","helpers",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->ldpc_workers_box)));
    g_key_file_set_string(a->config,"leandvb","latency",s2_latency_modes[gtk_combo_box_get_active(GTK_COMBO_BOX(a->ldpc_latency_box))]);
    g_key_file_set_string(a->config,"leandvb","acquisition",s2_acquisition_modes[gtk_combo_box_get_active(GTK_COMBO_BOX(a->s2_acquisition_box))]);
    g_key_file_set_boolean(a->config,"leandvb","gpu_ldpc",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->s2_gpu_box)));
    gboolean software_s2=a->standard==1 && !hardware_ts_source(a);
    gtk_widget_set_sensitive(a->ldpc_workers_box,software_s2 && !mode);
    gtk_widget_set_sensitive(a->ldpc_latency_box,software_s2 && !mode);
#ifndef _WIN32
    gtk_widget_set_sensitive(a->s2_gpu_box,software_s2 && !mode);
#endif
    if (!a->running) refresh_preview(a);
}

static void dab_settings_changed(GtkWidget *widget,gpointer data) {
    (void)widget;App *a=data;if (a->running) return;
    int index=gtk_combo_box_get_active(GTK_COMBO_BOX(a->dab_channel_box));
    int profile=gtk_combo_box_get_active(GTK_COMBO_BOX(a->dab_profile_box));
    if (index<0 || profile<0) return;
    g_key_file_set_string(a->config,"dab","channel",dab_channels[index].name);
    g_key_file_set_boolean(a->config,"dab","free_tuning",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->dab_free_box)));
    g_key_file_set_double(a->config,"dab","frequency_hz",round(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->dab_frequency_box))*1e6));
    g_key_file_set_string(a->config,"dab","profile",dab_profiles[profile]);
    g_key_file_set_boolean(a->config,"dab","channel_filter",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->dab_filter_box)));
    g_key_file_set_boolean(a->config,"dab","mixer_enabled",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->dab_mixer_box)));
    g_key_file_set_boolean(a->config,"dab","lo_output_enabled",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->dab_lo_box)));
    g_key_file_set_integer(a->config,"dab","if_hz",(int)(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->dab_if_box))*1e6));
    char *input=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(a->dab_input_box));
    char *port=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(a->dab_lo_port_box));
    g_key_file_set_string(a->config,"dab","rx_input",input);g_key_file_set_string(a->config,"dab","lo_port",port);
    g_free(input);g_free(port);
    if (a->standard==4 && hardware_source(a)) store_dab_tuning(a);
    tuning_refresh(a);refresh_preview(a);
}
static void dab_step_clicked(GtkButton *button,gpointer data) {
    App *a=data;tune_step(a,GTK_WIDGET(button)==a->dab_previous ? -1 : 1);
}

static void local_pilot_changed(GtkToggleButton *button,gpointer data) {
    App *a=data;
    g_key_file_set_boolean(a->config,"dvbt","local_pilot_correction",gtk_toggle_button_get_active(button));
    refresh_preview(a);
}

static void bonding_changed(GtkToggleButton *button,gpointer data) {
    App *a=data;if (a->running) return;
    g_key_file_set_boolean(a->config,"dvbt","disable_bonding",gtk_toggle_button_get_active(button));
    refresh_preview(a);power_refresh(a);
}
static void bonding_clicked(GtkButton *button,gpointer data) {
    (void)button;App *a=data;
    if (!a->running || a->stopping || !a->bond_detected || a->bond_active || !a->bond_control) return;
    GError *error=NULL;
    if (!g_file_set_contents(a->bond_control,"enable\n",-1,&error)) {
        status(a,error->message);g_clear_error(&error);
    }
}
static GtkWidget *bonding_create_button(App *a) {
    a->bonding_button=gtk_button_new_with_label("Bonding\n○ Off");
    gtk_widget_set_no_show_all(a->bonding_button,TRUE);
    gtk_widget_set_name(a->bonding_button,"spectrum-bonding");
    atk_object_set_name(gtk_widget_get_accessible(a->bonding_button),"DVB-T bonding detected / enable merger");
    g_signal_connect(a->bonding_button,"clicked",G_CALLBACK(bonding_clicked),a);
    bonding_refresh(a);
    return a->bonding_button;
}
static void mode_cell_data(GtkCellLayout *layout,GtkCellRenderer *cell,
                           GtkTreeModel *model,GtkTreeIter *iter,gpointer data) {
    (void)layout;
    char *id=NULL;
    gtk_tree_model_get(model,iter,gtk_combo_box_get_id_column(GTK_COMBO_BOX(data)),&id,-1);
    g_object_set(cell,"sensitive",id!=NULL,"weight",id ? PANGO_WEIGHT_NORMAL : PANGO_WEIGHT_BOLD,
                 "xpad",id ? 12u : 2u,NULL);
    g_free(id);
}

static void splatter_toggled(GtkToggleButton *button,gpointer data) {
    App *a=data;
    gboolean enabled=gtk_toggle_button_get_active(button);
    gboolean previous=g_key_file_get_boolean(a->config,"wbfm","splatter_killer",NULL);
    if (enabled==previous) return;
    if (a->wbfm_splatter_control &&
        !g_file_set_contents(a->wbfm_splatter_control,enabled ? "1" : "0",1,NULL)) {
        gtk_toggle_button_set_active(button,previous);
        status(a,"Could not update WBFM splatter killer");
        return;
    }
    g_key_file_set_boolean(a->config,"wbfm","splatter_killer",enabled);
}

static gboolean wbfm_set_detector(App *a,gboolean fft) {
    if (fft==wbfm_fft_detector(a)) return TRUE;
    const char *value=fft ? "fm1" : "fm0";
    if (a->running && (!a->wbfm_detector_control ||
        !g_file_set_contents(a->wbfm_detector_control,value,-1,NULL))) return FALSE;
    g_key_file_set_string(a->config,"wbfm","detector",value);
    if (a->wbfm_detector_box) gtk_combo_box_set_active(GTK_COMBO_BOX(a->wbfm_detector_box),fft);
    if (!a->running && a->preview) refresh_preview(a);
    return TRUE;
}

static void wbfm_detector_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int mode=gtk_combo_box_get_active(box);
    if (mode<0 || mode==wbfm_fft_detector(a)) return;
    if (a->stopping || !wbfm_set_detector(a,mode==1)) {
        gtk_combo_box_set_active(box,wbfm_fft_detector(a));
        status(a,"Cannot update WBFM detector");
    }
}

static void avm_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int index=gtk_combo_box_get_active(box);
    if ((unsigned)index>=G_N_ELEMENTS(avm_profiles) || index==a->avm_profile) return;
    a->avm_profile=index;
    a->sr=avm_bandwidth[index];
    g_key_file_set_string(a->config,"avm","submode",avm_profiles[index]);
    avm_service_reset(&a->avm_service);
    refresh_preview(a);
}

static void pzn_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int mode=gtk_combo_box_get_active(box);
    if ((unsigned)mode>=PZN_MODES || mode==a->pzn_selection) return;
    a->pzn_selection=mode;
    g_key_file_set_string(a->config,"diginicam","submode",pzn_labels[mode]);
    a->sr=pzn_bandwidth(a);
    refresh_preview(a);
}

static void deemphasis_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int index=gtk_combo_box_get_active(box);
    if (index<0) return;
    g_key_file_set_integer(a->config,"wbfm","deemphasis_us",deemphasis_values[index]);
    refresh_preview(a);
}

static void amatv_sound_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    int index=gtk_combo_box_get_active(box);
    if (index<0 || index>2) return;
    int hz=5500000+500000*index, previous=amatv_sound_hz(a);
    if (hz==previous) return;
    if (a->running && (!a->fmatv_control || !fmatv_write_settings(a,hz,NULL))) {
        gtk_combo_box_set_active(box,(previous-5500000)/500000);
        status(a,"Cannot update AM-ATV sound carrier");
        return;
    }
    g_key_file_set_integer(a->config,"amatv",amatv_sound_key(a),hz);
    if (!a->running) refresh_preview(a);
}

static void amatv_option_changed(GtkComboBox *box,gpointer data) {
    App *a=data;
    gboolean norm=GTK_WIDGET(box)==a->amatv_norm_box;
    int index=gtk_combo_box_get_active(box);
    int previous=norm ? amatv_secam(a) : amatv_detector(a);
    if (index<0 || index>(norm ? 1 : AM_HYBRID) || index==previous) return;
    if (norm) g_key_file_set_boolean(a->config,"amatv","secam_dk",index);
    else g_key_file_set_string(a->config,"amatv","detector",amatv_detector_ids[index]);
    if (a->running && (!a->fmatv_control || !fmatv_write_settings(a,amatv_sound_hz(a),NULL))) {
        if (norm) g_key_file_set_boolean(a->config,"amatv","secam_dk",previous);
        else g_key_file_set_string(a->config,"amatv","detector",amatv_detector_ids[previous]);
        gtk_combo_box_set_active(box,previous);
        status(a,"Cannot update AM-ATV settings");
        return;
    }
    g_mutex_lock(&a->video_view.mutex);
    a->video_view.framestack_reset=TRUE;
    g_mutex_unlock(&a->video_view.mutex);
    scatter_refresh(a);
    if (!a->running) refresh_preview(a);
}

static void create_mode_renderer(App *a) {
    a->mode_dialog = settings_dialog(a, "Mode · Receiver settings", &a->controls);
    gtk_widget_set_size_request(a->mode_dialog, 440, 260);
    /* The other mode controls are locked during reception. The detector can switch live. */
    a->fmatv_controls=gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(a->fmatv_controls),12);
    gtk_container_set_border_width(GTK_CONTAINER(a->fmatv_controls),12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->mode_dialog))),
        a->fmatv_controls,FALSE,FALSE,0);
    a->fmatv_detector_box=combo(a->fmatv_controls,"FM detector",0,
        fmatv_detector_names,G_N_ELEMENTS(fmatv_detector_names),a->fmatv_detector);
    g_signal_connect(a->fmatv_detector_box,"changed",G_CALLBACK(fmatv_detector_changed),a);
    a->fmatv_audio_box=combo(a->fmatv_controls,"Audio",1,fmatv_audio_names,
        G_N_ELEMENTS(fmatv_audio_names),a->fmatv_audio);
    gtk_widget_set_tooltip_text(a->fmatv_audio_box,"Speaker output only. 6 MHz and NICAM require 14 MHz IF. "
        "7 MHz carriers require 16 MHz IF. Press M to mute.");
    g_signal_connect(a->fmatv_audio_box,"changed",G_CALLBACK(fmatv_audio_changed),a);
    gtk_widget_show_all(a->fmatv_controls);
    gtk_widget_set_no_show_all(a->fmatv_controls,TRUE);
    a->amatv_controls=gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(a->amatv_controls),12);
    gtk_container_set_border_width(GTK_CONTAINER(a->amatv_controls),12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->mode_dialog))),
        a->amatv_controls,FALSE,FALSE,0);
    const char *carriers[]={"+5.5 MHz","+6.0 MHz","+6.5 MHz"};
    const char *norms[]={"PAL B/G","SECAM D/K"};
    a->amatv_norm_box=combo(a->amatv_controls,"TV standard",0,norms,G_N_ELEMENTS(norms),amatv_secam(a));
    g_signal_connect(a->amatv_norm_box,"changed",G_CALLBACK(amatv_option_changed),a);
    a->amatv_sound_box=combo(a->amatv_controls,"FM sound carrier",1,carriers,G_N_ELEMENTS(carriers),
                           (amatv_sound_hz(a)-5500000)/500000);
    g_signal_connect(a->amatv_sound_box,"changed",G_CALLBACK(amatv_sound_changed),a);
    const char *detectors[]={"Envelope","Synchronous","Hybrid"};
    a->amatv_detector_box=combo(a->amatv_controls,"Video detection",2,detectors,G_N_ELEMENTS(detectors),amatv_detector(a));
    g_signal_connect(a->amatv_detector_box,"changed",G_CALLBACK(amatv_option_changed),a);
    gtk_widget_show_all(a->amatv_controls);
    gtk_widget_set_no_show_all(a->amatv_controls,TRUE);
    GtkWidget *stack_controls=gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(stack_controls),12);
    gtk_container_set_border_width(GTK_CONTAINER(stack_controls),12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->mode_dialog))),
        stack_controls,FALSE,FALSE,0);
    a->framestack_depth=spin(stack_controls,"Frame Stack fields (− / +)",0,1,FMATV_STACK_MAX,1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->framestack_depth),a->video_view.stack_depth);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(a->framestack_depth),TRUE);
    gtk_widget_set_tooltip_text(a->framestack_depth,"Average 1–30 fields. From 15 fields, filter uncertain pixels and follow local motion.");
    g_signal_connect(a->framestack_depth,"value-changed",G_CALLBACK(framestack_changed),a);
    gtk_widget_show_all(stack_controls);
    gtk_widget_set_no_show_all(stack_controls,TRUE);
    a->standard_box = combo(a->controls,"Mode",0,NULL,0,-1);
    GtkComboBoxText *modes=GTK_COMBO_BOX_TEXT(a->standard_box);
    gtk_combo_box_text_append(modes,NULL,"Video Modes");
    const int video_modes[]={0,1,2,3,STANDARD_FMATV,STANDARD_AMATV,STANDARD_AVM};
    for (unsigned i=0;i<G_N_ELEMENTS(video_modes);++i) {
        const char *name=standards[video_modes[i]];
        gtk_combo_box_text_append(modes,name,name);
    }
    gtk_combo_box_text_append(modes,NULL,"Audio Modes");
    gtk_combo_box_text_append(modes,standards[4],standards[4]);
    gtk_combo_box_text_append(modes,standards[STANDARD_WBFM],standards[STANDARD_WBFM]);
    gtk_combo_box_text_append(modes,standards[STANDARD_WBFM_OIRT],standards[STANDARD_WBFM_OIRT]);
    gtk_combo_box_text_append(modes,standards[STANDARD_NICAM],standards[STANDARD_NICAM]);
    gtk_combo_box_text_append(modes,standards[STANDARD_DIGINICAM],standards[STANDARD_DIGINICAM]);
    GtkWidget *avm_box=combo(a->controls,"AVM submode",19,NULL,0,-1);
    a->avm_submode_box=avm_box;
    a->avm_submode_label=gtk_grid_get_child_at(GTK_GRID(a->controls),0,19);
    gtk_widget_set_no_show_all(avm_box,TRUE);
    gtk_widget_set_no_show_all(a->avm_submode_label,TRUE);
    const int snr_db[]={1,1,1,2,2,2,4,4,4};
    G_STATIC_ASSERT(G_N_ELEMENTS(snr_db)==G_N_ELEMENTS(avm_profiles));
    for (unsigned i=0;i<G_N_ELEMENTS(avm_profiles);++i) {
        char label[48];
        const char *profile=avm_profiles[i];
        g_snprintf(label,sizeof(label),"%s%s  ·  ~%d dB SNR",profile,
                   g_str_has_suffix(profile,"-8PSK") ? "" : "-QPSK",snr_db[i]);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(avm_box),label);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(avm_box),a->avm_profile);
    gtk_widget_set_tooltip_text(avm_box,"Lowest tested SNR with at least 90% of frames decoded in white noise.");
    g_signal_connect(avm_box,"changed",G_CALLBACK(avm_changed),a);
    a->pzn_controls=gtk_grid_new();
    gtk_container_set_border_width(GTK_CONTAINER(a->pzn_controls),12);
    gtk_grid_set_column_spacing(GTK_GRID(a->pzn_controls),12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->mode_dialog))),
                       a->pzn_controls,FALSE,FALSE,0);
    GtkWidget *pzn_box=combo(a->pzn_controls,"digiNICAM submode",0,pzn_labels,PZN_MODES,a->pzn_selection);
    g_object_bind_property(a->controls,"sensitive",pzn_box,"sensitive",G_BINDING_SYNC_CREATE);
    g_signal_connect(pzn_box,"changed",G_CALLBACK(pzn_changed),a);
    gtk_widget_show_all(a->pzn_controls);
    gtk_widget_set_no_show_all(a->pzn_controls,TRUE);
    GList *mode_cells=gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(modes));
    gtk_cell_layout_set_cell_data_func(GTK_CELL_LAYOUT(modes),mode_cells->data,mode_cell_data,modes,NULL);
    g_list_free(mode_cells);
    select_standard(a->standard_box,a->standard);
    a->wbfm_controls=gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(a->wbfm_controls),12);
    gtk_container_set_border_width(GTK_CONTAINER(a->wbfm_controls),12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(a->mode_dialog))),
        a->wbfm_controls,FALSE,FALSE,0);
    int us=g_key_file_get_integer(a->config,"wbfm","deemphasis_us",NULL);
    GtkWidget *emphasis=combo(a->wbfm_controls,"De-emphasis",0,
        (const char *[]){"Off","50 µs","75 µs"},3,us==75 ? 2 : us==50 ? 1 : 0);
    g_object_bind_property(a->controls,"sensitive",emphasis,"sensitive",G_BINDING_SYNC_CREATE);
    a->wbfm_detector_box=combo(a->wbfm_controls,"FM detector",1,
        (const char *[]){"FM0","FM1"},2,wbfm_fft_detector(a));
    gtk_widget_set_tooltip_text(a->wbfm_detector_box,"FM0: phase difference. FM1: eight-point FFT phase detector.");
    g_signal_connect(a->wbfm_detector_box,"changed",G_CALLBACK(wbfm_detector_changed),a);
    gtk_widget_show_all(a->wbfm_controls);
    gtk_widget_set_no_show_all(a->wbfm_controls,TRUE);
    g_signal_connect(emphasis,"changed",G_CALLBACK(deemphasis_changed),a);
    a->sr_box = combo(a->controls, "Symbol rate (sym/s)", 1, NULL, 0, -1);
#ifdef HAVE_KNUCKER
    a->knucker_bw_row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    a->knucker_band=gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->knucker_band),"150–500");
    for (guint i=0;i<G_N_ELEMENTS(knucker_wide_khz);++i) {
        char label[12];
        g_snprintf(label,sizeof(label),"%d",knucker_wide_khz[i]);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(a->knucker_band),label);
    }
    a->knucker_bw=gtk_spin_button_new_with_range(150,500,1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->knucker_bw),333);
    gtk_box_pack_start(GTK_BOX(a->knucker_bw_row),a->knucker_band,TRUE,TRUE,0);
    gtk_box_pack_start(GTK_BOX(a->knucker_bw_row),a->knucker_bw,FALSE,FALSE,0);
    gtk_widget_show(a->knucker_band);
    gtk_grid_attach(GTK_GRID(a->controls),a->knucker_bw_row,1,1,1,1);
    gtk_widget_set_no_show_all(a->knucker_bw_row,TRUE);
    g_signal_connect(a->knucker_band,"changed",G_CALLBACK(knucker_bandwidth_changed),a);
    gtk_widget_set_no_show_all(a->knucker_bw,TRUE);
    gtk_widget_set_no_show_all(a->sr_box,TRUE);
    g_signal_connect(a->knucker_bw,"value-changed",G_CALLBACK(knucker_bandwidth_changed),a);
#endif
    GList *rate_cells=gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(a->sr_box));
    for (GList *cell=rate_cells;cell;cell=cell->next)
        gtk_cell_layout_set_cell_data_func(GTK_CELL_LAYOUT(a->sr_box),cell->data,rate_cell_data,a,NULL);
    g_list_free(rate_cells);
    a->sr_label = gtk_grid_get_child_at(GTK_GRID(a->controls), 0, 1);
    a->fec_box = combo(a->controls, "FEC", 2, NULL, 0, -1);
    a->gi_box = combo(a->controls, "Guard interval", 3, guards, 4, a->gi);
    a->gi_label = gtk_grid_get_child_at(GTK_GRID(a->controls),0,3);
    gtk_widget_set_no_show_all(a->gi_box,TRUE);
    gtk_widget_set_no_show_all(a->gi_label,TRUE);
    a->constellation_box = combo(a->controls, "Constellation", 4, constellations, 2, a->constellation);
    a->dvbs_controls=gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(a->dvbs_controls),12);
    gtk_grid_attach(GTK_GRID(a->controls),a->dvbs_controls,0,5,2,1);
    GtkWidget *dvbs_search=combo(a->dvbs_controls,"DVB-S acquisition",0,
        (const char *[]){"Use configured decoder arguments","Normal search (Viterbi)","Continuous search (Viterbi)"},3,
        dvbs_acquisition(a));
    gtk_widget_show_all(a->dvbs_controls);
    gtk_widget_set_no_show_all(a->dvbs_controls,TRUE);
    gtk_widget_set_visible(a->dvbs_controls,a->standard==0 && !hardware_ts_source(a));
    g_signal_connect(dvbs_search,"changed",G_CALLBACK(dvbs_acquisition_changed),a);
    a->s2_controls=gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(a->s2_controls),8);
    gtk_grid_set_column_spacing(GTK_GRID(a->s2_controls),12);
    gtk_grid_attach(GTK_GRID(a->controls),a->s2_controls,0,5,2,1);
    char *ldpc_mode=setting(a,"leandvb","ldpc_mode");
    a->ldpc_mode_box=combo(a->s2_controls,"DVB-S2 error correction",0,(const char *[]){"Soft-decision LDPC","Bit-flipping"},2,!strcmp(ldpc_mode,"bitflip"));
    a->ldpc_workers_box=spin(a->s2_controls,"LDPC workers",1,1,8,1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->ldpc_workers_box),integer_setting(a,"leandvb","helpers",1,8));
    a->ldpc_latency_box=combo(a->s2_controls,"LDPC processing",2,(const char *[]){"Automatic (symbol rate)","Low latency","Throughput"},3,
        s2_choice(a,"latency",s2_latency_modes,G_N_ELEMENTS(s2_latency_modes)));
    a->s2_acquisition_box=combo(a->s2_controls,"DVB-S2 acquisition",3,(const char *[]){"Automatic (symbol rate)","Continuous search","Normal search"},3,
        s2_choice(a,"acquisition",s2_acquisition_modes,G_N_ELEMENTS(s2_acquisition_modes)));
    GtkWidget *auto_hint=gtk_label_new("Automatic: up to 333 ksym/s, continuous search + low latency.\n"
        "Above 333 ksym/s, normal search + throughput.");
    gtk_label_set_xalign(GTK_LABEL(auto_hint),0);
    gtk_grid_attach(GTK_GRID(a->s2_controls),auto_hint,0,4,2,1);
    a->s2_gpu_box=gtk_check_button_new_with_label("Use GPU for DVB-S2 LDPC (experimental)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->s2_gpu_box),g_key_file_get_boolean(a->config,"leandvb","gpu_ldpc",NULL));
    gtk_widget_set_tooltip_text(a->s2_gpu_box,"Linux: try GPU for 8PSK 3/4 normal frames (PI6EHV). Other frames, unavailable GPU and decode failures use CPU. One GPU executor; CPU worker setting is retained. Applies at next reception start; video rendering is separate.");
#ifdef _WIN32
    gtk_widget_set_sensitive(a->s2_gpu_box,FALSE);
    gtk_widget_set_tooltip_text(a->s2_gpu_box,"DVB-S2 GPU LDPC is currently validated on Linux only. Windows uses CPU LDPC.");
#endif
    gtk_grid_attach(GTK_GRID(a->s2_controls),a->s2_gpu_box,0,5,2,1);
    gtk_widget_show_all(a->s2_controls);
    gtk_widget_set_no_show_all(a->s2_controls,TRUE);
    gtk_widget_set_visible(a->s2_controls,a->standard==1 && !hardware_ts_source(a));
    g_free(ldpc_mode);
    a->t2_controls=gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(a->t2_controls),8);
    gtk_grid_set_column_spacing(GTK_GRID(a->t2_controls),12);
    gtk_grid_attach(GTK_GRID(a->controls),a->t2_controls,0,11,2,1);
    a->t2_plp_box=spin(a->t2_controls,"DVB-T2 PLP (-1 = auto)",0,-1,255,1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->t2_plp_box),integer_setting(a,"dvbt2","plp",-1,255));
    g_signal_connect(a->t2_plp_box,"value-changed",G_CALLBACK(t2_plp_changed),a);
    a->t2_gpu_box=gtk_check_button_new_with_label("Use GPU for DVB-T2 LDPC (experimental)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->t2_gpu_box),g_key_file_get_boolean(a->config,"dvbt2","gpu_ldpc",NULL));
    gtk_widget_set_tooltip_text(a->t2_gpu_box,"Off: CPU LDPC. On: try GPU LDPC with CPU fallback. Applies at the next reception start; video rendering is a separate setting.");
    gtk_grid_attach(GTK_GRID(a->t2_controls),a->t2_gpu_box,0,1,2,1);
    g_signal_connect(a->t2_gpu_box,"toggled",G_CALLBACK(t2_gpu_changed),a);
    GtkWidget *t2_hint=gtk_label_new("DVB-T2 broadcast: 8 MHz. Modulation, FEC and GI are automatic.\nEindhoven NPO: 570 MHz (channel 33); start with 10 Msps.");
    gtk_label_set_xalign(GTK_LABEL(t2_hint),0);
    gtk_grid_attach(GTK_GRID(a->t2_controls),t2_hint,0,2,2,1);
    gtk_widget_show_all(a->t2_controls);
    /* Opening a dialog with show_all must not reveal another mode's fields. */
    gtk_widget_set_no_show_all(a->t2_controls,TRUE);
    gtk_widget_set_visible(a->t2_controls,a->standard==3);
    a->local_pilot_box=gtk_check_button_new_with_label("Local pilot correction");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->local_pilot_box),g_key_file_get_boolean(a->config,"dvbt","local_pilot_correction",NULL));
    gtk_widget_set_tooltip_text(a->local_pilot_box,"Estimate phase from nearby pilots and give faded carriers less weight during decoding. Applies at the next start.");
    gtk_grid_attach(GTK_GRID(a->controls),a->local_pilot_box,0,15,2,1);
    gtk_widget_set_no_show_all(a->local_pilot_box,TRUE);
    gtk_widget_set_visible(a->local_pilot_box,a->standard==2 && !terrestrial_ts_source(a));
    g_signal_connect(a->local_pilot_box,"toggled",G_CALLBACK(local_pilot_changed),a);
    a->bonding_box=gtk_check_button_new_with_label("Disable automatic DVB-T bonding");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->bonding_box),g_key_file_get_boolean(a->config,"dvbt","disable_bonding",NULL));
    gtk_widget_set_tooltip_text(a->bonding_box,"Off (default): a valid bonding announcement automatically starts the partner and merger. On: detect only; click the Bonding indicator to join manually. First channel stays centered for both live IQ and files; partner is normally +50 or −50 kHz. Applies at next start. 8 s recovery buffer.");
    gtk_grid_attach(GTK_GRID(a->controls),a->bonding_box,0,14,2,1);
    gtk_widget_set_no_show_all(a->bonding_box,TRUE);
    gtk_widget_set_visible(a->bonding_box,a->standard==2 && !terrestrial_ts_source(a));
    g_signal_connect(a->bonding_box,"toggled",G_CALLBACK(bonding_changed),a);
    a->receiver_offset_box=spin(a->controls,"Tune shift (kHz)",20,-50000,50000,1);
    a->shift_label=gtk_grid_get_child_at(GTK_GRID(a->controls),0,20);
    gtk_widget_set_no_show_all(a->shift_label,TRUE);
    gtk_widget_set_no_show_all(a->receiver_offset_box,TRUE);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->receiver_offset_box),3);
    gtk_widget_set_tooltip_text(a->receiver_offset_box,"Demodulator offset from IQ center. Positive selects a higher frequency.");
    a->shift_warning=gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(a->shift_warning),TRUE);
    gtk_label_set_xalign(GTK_LABEL(a->shift_warning),0);
    gtk_grid_attach(GTK_GRID(a->controls),a->shift_warning,0,21,2,1);
    gtk_widget_set_no_show_all(a->shift_warning,TRUE);
    a->dab_controls=gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(a->dab_controls),8);
    gtk_grid_set_column_spacing(GTK_GRID(a->dab_controls),12);
    gtk_grid_attach(GTK_GRID(a->controls),a->dab_controls,0,13,2,1);
    a->dab_free_box=gtk_check_button_new_with_label("Free frequency");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_free_box),dab_free_tuning(a));
    gtk_grid_attach(GTK_GRID(a->dab_controls),a->dab_free_box,0,0,2,1);
    a->dab_frequency_box=spin(a->dab_controls,"DAB frequency (MHz)",1,.000001,6000,.001);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->dab_frequency_box),6);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->dab_frequency_box),g_key_file_get_double(a->config,"dab","frequency_hz",NULL)/1e6);
    gtk_widget_set_tooltip_text(a->dab_free_box,"Tune DAB outside the Band III channel grid, within your receiver's range.");
    const char *channels[DAB_CHANNEL_COUNT];
    for (unsigned i=0;i<DAB_CHANNEL_COUNT;++i) channels[i]=dab_channels[i].name;
    a->dab_channel_box=combo(a->dab_controls,"DAB channel",2,channels,DAB_CHANNEL_COUNT,dab_channel(a));
    char *profile=setting(a,"dab","profile");
    int selected=!strcmp(profile,"aircraft") ? 2 : !strcmp(profile,"weak") ? 1 : 0;g_free(profile);
    a->dab_profile_box=combo(a->dab_controls,"DAB reception",3,(const char *[]){"Normal","Weak signal / DX","Aircraft scatter"},3,selected);
    a->dab_filter_box=gtk_check_button_new_with_label("DAB channel filter (before decimation)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_filter_box),g_key_file_get_boolean(a->config,"dab","channel_filter",NULL));
    gtk_grid_attach(GTK_GRID(a->dab_controls),a->dab_filter_box,0,4,2,1);
    a->dab_mixer_box=gtk_check_button_new_with_label("B210 external mixer / fixed IF");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_mixer_box),g_key_file_get_boolean(a->config,"dab","mixer_enabled",NULL));
    gtk_grid_attach(GTK_GRID(a->dab_controls),a->dab_mixer_box,0,5,2,1);
    a->dab_if_box=spin(a->dab_controls,"B210 IF (MHz)",6,46,126.428,0.001);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(a->dab_if_box),3);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->dab_if_box),g_key_file_get_double(a->config,"dab","if_hz",NULL)/1e6);
    char *input=setting(a,"dab","rx_input");
    int rx=find_choice(input,b210_ports,G_N_ELEMENTS(b210_ports));g_free(input);
    a->dab_input_box=combo(a->dab_controls,"B210 receive port",7,b210_ports,G_N_ELEMENTS(b210_ports),rx<0 ? 2 : rx);
    a->dab_lo_box=gtk_check_button_new_with_label("Enable conducted mixer LO output");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_lo_box),g_key_file_get_boolean(a->config,"dab","lo_output_enabled",NULL));
    gtk_widget_set_tooltip_text(a->dab_lo_box,"Connect this port to the external mixer LO input. 0 dB gain, IQ level 0.05; 2.5 MHz tone at 8.192 MS/s, as in dab-monitor.");
    gtk_grid_attach(GTK_GRID(a->dab_controls),a->dab_lo_box,0,8,2,1);
    char *port=setting(a,"dab","lo_port");
    a->dab_lo_port_box=combo(a->dab_controls,"B210 mixer LO port",9,(const char *[]){"TRX1","TRX2"},2,!strcmp(port,"TRX2"));g_free(port);
    GtkWidget *dab_hint=gtk_label_new("Weak/DX: adaptive FIC, PRS candidates and partial identity accumulation.\nAircraft scatter: adds temporal ranking and six 2.5 s windows per 8 s capture.\nTII candidates remain separate from confirmed transmitter observations.");
    gtk_label_set_xalign(GTK_LABEL(dab_hint),0);gtk_grid_attach(GTK_GRID(a->dab_controls),dab_hint,0,10,2,1);
    GtkWidget *dab_combos[]={a->dab_channel_box,a->dab_profile_box,a->dab_input_box,a->dab_lo_port_box};
    for (unsigned i=0;i<G_N_ELEMENTS(dab_combos);++i) g_signal_connect(dab_combos[i],"changed",G_CALLBACK(dab_settings_changed),a);
    GtkWidget *dab_checks[]={a->dab_filter_box,a->dab_mixer_box,a->dab_lo_box};
    for (unsigned i=0;i<G_N_ELEMENTS(dab_checks);++i) g_signal_connect(dab_checks[i],"toggled",G_CALLBACK(dab_settings_changed),a);
    g_signal_connect(a->dab_if_box,"value-changed",G_CALLBACK(dab_settings_changed),a);
    g_signal_connect(a->dab_free_box,"toggled",G_CALLBACK(dab_settings_changed),a);
    g_signal_connect(a->dab_frequency_box,"value-changed",G_CALLBACK(dab_settings_changed),a);
    gtk_widget_show_all(a->dab_controls);
    gtk_widget_set_no_show_all(a->dab_controls,TRUE);
    g_signal_connect(a->ldpc_mode_box,"changed",G_CALLBACK(ldpc_settings_changed),a);
    g_signal_connect(a->ldpc_workers_box,"value-changed",G_CALLBACK(ldpc_settings_changed),a);
    g_signal_connect(a->ldpc_latency_box,"changed",G_CALLBACK(ldpc_settings_changed),a);
    g_signal_connect(a->s2_acquisition_box,"changed",G_CALLBACK(ldpc_settings_changed),a);
    g_signal_connect(a->s2_gpu_box,"toggled",G_CALLBACK(ldpc_settings_changed),a);
    a->renderer_dialog = settings_dialog(a, "Renderer · Output", &a->renderer_panel);
    a->renderer_box = combo(a->renderer_panel, "Output", 0,
        (const char *[]) {"VLC (cvlc)", "VLC with controls", "FFplay", "Custom program", "MPEG-TS file", "Embedded player (right panel)", "UDP stream (external player)", "SRT Full HD (configure [srt] in INI)"},
        G_N_ELEMENTS(renderers), a->renderer);
    a->renderer_program = entry_field(a->renderer_panel, "Program / path", 1, a, "paths", "custom_renderer");
    a->renderer_args = entry_field(a->renderer_panel, "Arguments", 2, a, "renderer", "args");
    a->output_file = entry_field(a->renderer_panel, "MPEG-TS file", 3, a, "renderer", "output_file");
    a->udp_enabled = gtk_check_button_new_with_label("Also send video/audio via UDP");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->udp_enabled),
        g_key_file_get_boolean(a->config, "renderer", "udp_enabled", NULL));
    gtk_grid_attach(GTK_GRID(a->renderer_panel), a->udp_enabled, 0, 4, 2, 1);
    a->udp_host = entry_field(a->renderer_panel, "UDP destination IPv4", 5, a, "renderer", "udp_host");
    a->udp_port = spin(a->renderer_panel, "UDP destination port", 6, 1, 65535, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->udp_port), integer_setting(a, "renderer", "udp_port", 1, 65535));
    gtk_widget_set_sensitive(a->udp_enabled, a->renderer == RENDER_EMBEDDED);
    gtk_widget_set_sensitive(a->udp_host, internal_player(a));
    gtk_widget_set_sensitive(a->udp_port, internal_player(a));
    a->dsmcc_enabled = gtk_check_button_new_with_label("Send DSM-CC from all programs via UDP");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dsmcc_enabled),
        g_key_file_get_boolean(a->config, "renderer", "dsmcc_enabled", NULL));
    gtk_grid_attach(GTK_GRID(a->renderer_panel), a->dsmcc_enabled, 0, 7, 2, 1);
    a->dsmcc_host = entry_field(a->renderer_panel, "DSM-CC destination IPv4", 8, a, "renderer", "dsmcc_host");
    a->dsmcc_port = spin(a->renderer_panel, "DSM-CC destination port", 9, 1, 65535, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->dsmcc_port), integer_setting(a, "renderer", "dsmcc_port", 1, 65535));
    GtkWidget *hint = gtk_label_new("Embedded player: fixed panel; video scales to fit without changing its shape.\n"
        "During DVB reception, click Extern op GPU below Received video for NVIDIA CUDA/Vulkan playback.\n"
        "Terug in venster or closing FFplay returns to embedded playback; reception continues.\n"
        "GPU playback requires FFplay with CUDA and Vulkan/libplacebo support. DAB uses its own audio player.\n"
        "UDP works alongside the embedded player. In VLC, open udp://@:1234 (default port).\n"
        "Custom program: MPEG-TS on stdin; {input} becomes -.\n"
        "TSscatterFix receives a parallel copy; all outputs keep the original stream.\n"
        "Relative paths start in the INI directory. Existing files will not be overwritten.");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE); gtk_label_set_max_width_chars(GTK_LABEL(hint), 64);
    gtk_grid_attach(GTK_GRID(a->renderer_panel), hint, 0, 13, 2, 1);
    a->renderer_error = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(a->renderer_error), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(a->renderer_error), 64);
    gtk_grid_attach(GTK_GRID(a->renderer_panel), a->renderer_error, 0, 14, 2, 1);
    gtk_widget_set_sensitive(a->renderer_program, a->renderer == RENDER_CUSTOM);
    gtk_widget_set_sensitive(a->renderer_args, a->renderer == RENDER_CUSTOM);
    gtk_widget_set_sensitive(a->output_file, a->renderer == RENDER_FILE);
    scatter_refresh(a);
    g_signal_connect(a->mode_dialog, "response", G_CALLBACK(hide_dialog), a);
    g_signal_connect(a->mode_dialog, "delete-event", G_CALLBACK(hide_dialog_close), a);
    g_signal_connect(a->renderer_dialog, "response", G_CALLBACK(renderer_response), a);
    g_signal_connect(a->renderer_dialog, "delete-event", G_CALLBACK(renderer_close), a);
}

static void connect_settings_controls(App *a) {
    g_signal_connect(a->receiver_offset_box,"value-changed",G_CALLBACK(tuning_changed),a);
    g_signal_connect(a->offset_box, "value-changed", G_CALLBACK(tuning_changed), a);
    g_signal_connect(a->step_box, "value-changed", G_CALLBACK(tuning_changed), a);
    g_signal_connect(a->format_box, "changed", G_CALLBACK(source_changed), a);
    g_signal_connect(a->source_box, "changed", G_CALLBACK(source_changed), a);
    g_signal_connect(a->sdriq_rate_box, "changed", G_CALLBACK(source_changed), a);
    g_signal_connect(a->rate_box, "value-changed", G_CALLBACK(source_changed), a);
    g_signal_connect(a->frequency_box, "value-changed", G_CALLBACK(source_changed), a);
    g_signal_connect(a->constellation_box, "changed", G_CALLBACK(constellation_changed), a);
    g_signal_connect(a->standard_box, "changed", G_CALLBACK(standard_changed), a);
    g_signal_connect(a->sr_box, "changed", G_CALLBACK(selection_changed), a);
    g_signal_connect(a->fec_box, "changed", G_CALLBACK(selection_changed), a);
    g_signal_connect(a->gi_box, "changed", G_CALLBACK(selection_changed), a);
    g_signal_connect(a->renderer_box, "changed", G_CALLBACK(renderer_selection_changed), a);
}

static void show_presets(GtkWidget *widget, gpointer data);
static GtkWidget *presets_create(App *a);

static void gui(App *a, gboolean start_usb) {
    source_defaults(a);
    if (!g_key_file_has_key(a->config, "session", "renderer", NULL)) a->renderer = RENDER_EMBEDDED;
    /* Keep GTK's built-in dialogs and errors in the same language as the UI. */
    setlocale(LC_ALL, "");
#ifndef _WIN32
    setlocale(LC_MESSAGES, "C");
#endif
    gtk_disable_setlocale();
    if (!gtk_init_check(NULL, NULL)) fatal("Cannot open a graphical display. Use --print-pipeline to check without a GUI.");
#ifdef _WIN32
    g_object_set(gtk_settings_get_default(),"gtk-font-name","DejaVu Sans 9",NULL);
#endif
    apply_receiver_theme();
    a->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(a->window), "Linrad DVB - PE1ITR - For the weak-signal digital amateur television DXer");
    GdkDisplay *display = gdk_display_get_default();
    GdkMonitor *monitor = gdk_display_get_primary_monitor(display);
    if (!monitor) monitor = gdk_display_get_monitor(display, 0);
    GdkRectangle work = {0, 0, 1600, 1000};
    if (monitor) gdk_monitor_get_workarea(monitor, &work);
    if (work.width<=0) work.width=1600;
    if (work.height<=0) work.height=1000;
    gtk_window_set_default_size(GTK_WINDOW(a->window), work.width*0.83, work.height*.84);
    gtk_window_set_position(GTK_WINDOW(a->window), GTK_WIN_POS_CENTER);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(a->window), root);
    GError *usb_error=NULL;
    a->usb_receiver=usb_receiver_new(&usb_error);
    /* These are direct dialog actions: buttons open on the first click without
     * the selection/grab lifecycle of a GtkMenuShell. */
    GtkWidget *menu = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(menu, "receiver-menu");
    GtkWidget *config_item = gtk_button_new_with_label("Input");
    gtk_box_pack_start(GTK_BOX(menu), config_item, FALSE, FALSE, 0);
    GtkWidget *mode_item = gtk_button_new_with_label("Mode");
    gtk_box_pack_start(GTK_BOX(menu), mode_item, FALSE, FALSE, 0);
    GtkWidget *output_menu = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(output_menu), "Output");
    gtk_box_pack_start(GTK_BOX(menu), output_menu, FALSE, FALSE, 0);
    GtkWidget *output_popover = gtk_popover_new(output_menu);
    GtkWidget *output_options = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_set_border_width(GTK_CONTAINER(output_options), 6);
    gtk_container_add(GTK_CONTAINER(output_popover), output_options);
    GtkWidget *renderer_item = gtk_model_button_new();
    g_object_set(renderer_item, "text", "Renderer", NULL);
    gtk_box_pack_start(GTK_BOX(output_options), renderer_item, FALSE, FALSE, 0);
    GtkWidget *radio_item=gtk_model_button_new();
    g_object_set(radio_item,"text","RTP en UECP…",NULL);
    gtk_box_pack_start(GTK_BOX(output_options),radio_item,FALSE,FALSE,0);
    g_signal_connect(radio_item,"clicked",G_CALLBACK(show_radio_outputs),a);
    GtkWidget *pmt_item = gtk_model_button_new();
    g_object_set(pmt_item, "text", "Program Map Table (PMT)…", NULL);
    gtk_box_pack_start(GTK_BOX(output_options), pmt_item, FALSE, FALSE, 0);
    a->status_endpoint_item=gtk_model_button_new();
    g_object_set(a->status_endpoint_item,"text","Status endpoint…",NULL);
    gtk_box_pack_start(GTK_BOX(output_options),a->status_endpoint_item,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(a->status_endpoint_item,"Enable or disable HTTP status and logs for all receiver modes");
    g_signal_connect(a->status_endpoint_item,"clicked",G_CALLBACK(show_status_endpoint),a);
    GtkWidget *network_item = gtk_model_button_new();
    g_object_set(network_item, "text", "Network information…", NULL);
    gtk_box_pack_start(GTK_BOX(output_options), network_item, FALSE, FALSE, 0);
    g_signal_connect(network_item, "clicked", G_CALLBACK(network_info_clicked), a);
    gtk_widget_show_all(output_options);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(output_menu), output_popover);
    GtkWidget *presets_item=gtk_button_new_with_label("Presets");
    gtk_box_pack_start(GTK_BOX(menu),presets_item,FALSE,FALSE,0);
    g_signal_connect(presets_item,"clicked",G_CALLBACK(show_presets),a);
    GtkWidget *tci_item=gtk_button_new_with_label("TCI");
    gtk_box_pack_start(GTK_BOX(menu),tci_item,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(tci_item,"Open TCI · Alt+T");
    g_signal_connect(tci_item,"clicked",G_CALLBACK(show_tci),a);
    a->log_menu=gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(a->log_menu),"Log");
    gtk_box_pack_start(GTK_BOX(menu),a->log_menu,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(a->log_menu,"Application log, RX log, My Station and Bearing");
    a->log_popover=gtk_popover_new(a->log_menu);
    GtkWidget *log_options=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_container_set_border_width(GTK_CONTAINER(log_options),6);
    gtk_container_add(GTK_CONTAINER(a->log_popover),log_options);
    a->application_log_item=gtk_model_button_new();
    g_object_set(a->application_log_item,"text","Application log",NULL);
    gtk_box_pack_start(GTK_BOX(log_options),a->application_log_item,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(a->application_log_item,"Startup command and application messages · Alt+L");
    g_signal_connect(a->application_log_item,"clicked",G_CALLBACK(log_menu_selected),a);
    a->logbook_item=gtk_model_button_new();
    g_object_set(a->logbook_item,"text","RX log",NULL);
    gtk_box_pack_start(GTK_BOX(log_options),a->logbook_item,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(a->logbook_item,"View receptions and export selected rows or the entire log in ADIF");
    g_signal_connect(a->logbook_item,"clicked",G_CALLBACK(log_menu_selected),a);
    GtkWidget *contests_item=gtk_model_button_new();
    g_object_set(contests_item,"text","Contests",NULL);
    gtk_box_pack_start(GTK_BOX(log_options),contests_item,FALSE,FALSE,0);
    g_signal_connect(contests_item,"clicked",G_CALLBACK(show_contests),a);
    a->my_station_item=gtk_model_button_new();
    g_object_set(a->my_station_item,"text","My Station",NULL);
    gtk_box_pack_start(GTK_BOX(log_options),a->my_station_item,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(a->my_station_item,"Set station callsign, locator and contest contact email");
    g_signal_connect(a->my_station_item,"clicked",G_CALLBACK(log_menu_selected),a);
    a->bearing_item=gtk_model_button_new();
    g_object_set(a->bearing_item,"text","Bearing",NULL);
    gtk_box_pack_start(GTK_BOX(log_options),a->bearing_item,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(a->bearing_item,"Distance and antenna bearing from My Locator");
    g_signal_connect(a->bearing_item,"clicked",G_CALLBACK(log_menu_selected),a);
    a->moon_item=gtk_model_button_new();
    g_object_set(a->moon_item,"text","Astronomical data",NULL);
    gtk_box_pack_start(GTK_BOX(log_options),a->moon_item,FALSE,FALSE,0);
    g_signal_connect(a->moon_item,"clicked",G_CALLBACK(show_moon),a);
    gtk_widget_show_all(log_options);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(a->log_menu),a->log_popover);
    GtkWidget *help_menu=gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(help_menu),"Help");
    gtk_box_pack_start(GTK_BOX(menu),help_menu,FALSE,FALSE,0);
    GtkWidget *help_popover=gtk_popover_new(help_menu);
    GtkWidget *help_options=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_container_set_border_width(GTK_CONTAINER(help_options),6);
    gtk_container_add(GTK_CONTAINER(help_popover),help_options);
    GtkWidget *guide_item=gtk_model_button_new();
    g_object_set(guide_item,"text","Operating guide",NULL);
    gtk_box_pack_start(GTK_BOX(help_options),guide_item,FALSE,FALSE,0);
    g_signal_connect(guide_item,"clicked",G_CALLBACK(show_help),a);
    GtkWidget *about_item=gtk_model_button_new();
    g_object_set(about_item,"text","About",NULL);
    gtk_box_pack_start(GTK_BOX(help_options),about_item,FALSE,FALSE,0);
    gtk_widget_show_all(help_options);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(help_menu),help_popover);
    gtk_widget_set_tooltip_text(config_item, "Open Input · Alt+I");
    gtk_widget_set_tooltip_text(mode_item, "Open Mode · Alt+M");
    gtk_widget_set_tooltip_text(renderer_item, "Open Renderer · Alt+R");
    gtk_widget_set_tooltip_text(about_item, "Open About · Alt+A");
    g_signal_connect(mode_item, "clicked", G_CALLBACK(show_mode), a);
    g_signal_connect(renderer_item, "clicked", G_CALLBACK(show_renderer), a);
    GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(root), top_bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top_bar), menu, FALSE, FALSE, 0);
    a->mode_summary = gtk_label_new("");
    gtk_widget_set_name(a->mode_summary, "mode-display");
    gtk_widget_set_margin_start(a->mode_summary, 24);
    gtk_label_set_xalign(GTK_LABEL(a->mode_summary),0);
    gtk_label_set_ellipsize(GTK_LABEL(a->mode_summary),PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(top_bar),a->mode_summary,TRUE,TRUE,6);
    a->frequency_display = gtk_label_new("");
    gtk_widget_set_name(a->frequency_display, "frequency-display");
    a->frequency_button=gtk_button_new();
    gtk_widget_set_name(a->frequency_button,"frequency-tune");
    gtk_button_set_relief(GTK_BUTTON(a->frequency_button),GTK_RELIEF_NONE);
    gtk_container_add(GTK_CONTAINER(a->frequency_button),a->frequency_display);
    gtk_widget_set_tooltip_text(a->frequency_button,"Click to enter receive frequency in MHz, also during reception · ← / → to tune by step");
    gtk_box_pack_start(GTK_BOX(top_bar),a->frequency_button,FALSE,FALSE,8);
    g_signal_connect(a->frequency_button,"clicked",G_CALLBACK(frequency_clicked),a);
    a->dab_previous=gtk_button_new_with_label("◀");a->dab_next=gtk_button_new_with_label("▶");
    gtk_widget_set_tooltip_text(a->dab_previous,"Tune DAB down: previous channel or free-frequency step (←)");
    gtk_widget_set_tooltip_text(a->dab_next,"Tune DAB up: next channel or free-frequency step (→)");
    gtk_box_pack_start(GTK_BOX(top_bar),a->dab_previous,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(top_bar),a->dab_next,FALSE,FALSE,0);
    g_signal_connect(a->dab_previous,"clicked",G_CALLBACK(dab_step_clicked),a);
    g_signal_connect(a->dab_next,"clicked",G_CALLBACK(dab_step_clicked),a);
    a->gain_display = gtk_label_new("");
    gtk_widget_set_name(a->gain_display, "gain-display");
    gtk_widget_set_tooltip_text(a->gain_display, "↑ / ↓ increase / decrease gain · direct SDR input only.");
    gtk_box_pack_start(GTK_BOX(top_bar), a->gain_display, FALSE, FALSE, 8);
    a->power_button = gtk_button_new();
    gtk_widget_set_name(a->power_button, "receiver-power");
    gtk_widget_set_margin_end(a->power_button, 6);
    gtk_widget_set_margin_top(a->power_button, 3);
    gtk_widget_set_margin_bottom(a->power_button, 3);
    GtkWidget *power_content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lamp = gtk_label_new("●");
    gtk_style_context_add_class(gtk_widget_get_style_context(lamp), "power-lamp");
    a->power_label = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(power_content), lamp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(power_content), a->power_label, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(a->power_button), power_content);
    gtk_box_pack_end(GTK_BOX(top_bar), a->power_button, FALSE, FALSE, 0);
    a->record_button = gtk_toggle_button_new_with_label("● Record IQ");
    gtk_widget_set_name(a->record_button, "iq-record");
    gtk_widget_set_margin_top(a->record_button, 3);
    gtk_widget_set_margin_bottom(a->record_button, 3);
    gtk_box_pack_end(GTK_BOX(top_bar), a->record_button, FALSE, FALSE, 0);
    g_signal_connect(a->record_button, "toggled", G_CALLBACK(record_toggled), a);
    power_refresh(a);
    g_signal_connect(config_item, "clicked", G_CALLBACK(show_config), a);
    g_signal_connect(about_item, "clicked", G_CALLBACK(show_about), a);

    /* Full-width waterfall + spectrum above decoder information and video. */
    a->dashboard = gtk_grid_new();
    gtk_box_pack_start(GTK_BOX(root), a->dashboard, TRUE, TRUE, 0);
    GtkWidget *view = iq_view_create(&a->iq_view, a->config);
    gtk_widget_add_events(a->iq_view.area,GDK_BUTTON_PRESS_MASK);
    g_signal_connect(a->iq_view.area,"button-press-event",G_CALLBACK(usb_spectrum_clicked),a);
    a->filter_box = a->iq_view.filter_toggle;
    a->wbfm_splatter_button=gtk_toggle_button_new_with_label("Splatterkiller");
    gtk_widget_set_name(a->wbfm_splatter_button,"spectrum-splatter");
    gtk_widget_set_no_show_all(a->wbfm_splatter_button,TRUE);
    gtk_widget_set_tooltip_text(a->wbfm_splatter_button,
        "Automatically cancel strong FM neighbours on either side. Requires at least 400 kS/s for ±100 kHz or 600 kS/s for ±200 kHz. Each neighbour must fit inside the usable SDR passband.");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->wbfm_splatter_button),
        g_key_file_get_boolean(a->config,"wbfm","splatter_killer",NULL));
    g_signal_connect(a->wbfm_splatter_button,"toggled",G_CALLBACK(splatter_toggled),a);
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->wbfm_splatter_button,FALSE,FALSE,0);
    a->scatter_box = gtk_toggle_button_new_with_label("TSscatterFix");
    gtk_widget_set_name(a->scatter_box,"spectrum-scatter");
    atk_object_set_name(gtk_widget_get_accessible(a->scatter_box),"TSscatterFix on/off");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box),a->scatter);
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->scatter_box,FALSE,FALSE,0);
    a->framestack_box=gtk_toggle_button_new_with_label("Frame Stack");
    gtk_widget_set_name(a->framestack_box,"spectrum-scatter");
    gtk_widget_set_tooltip_text(a->framestack_box,"Average video fields above 10 MS/s. Change the count in Mode or with − and +.");
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->framestack_box,FALSE,FALSE,0);
    g_signal_connect(a->framestack_box,"toggled",G_CALLBACK(framestack_changed),a);
    ts_info_view_create(&a->information, GTK_WINDOW(a->window), a->iq_view.filter_controls, pmt_item);
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),bonding_create_button(a),FALSE,FALSE,0);
    a->usb_toggle=gtk_toggle_button_new_with_label("USB");
    gtk_widget_set_name(a->usb_toggle,"spectrum-usb");
    atk_object_set_name(gtk_widget_get_accessible(a->usb_toggle),"USB receiver on/off");
    gtk_widget_set_tooltip_text(a->usb_toggle,usb_error ? usb_error->message :
        "USB (U) · 3 kHz · Page Up / Page Down: -100 / +100 Hz");
    gtk_widget_set_sensitive(a->usb_toggle,a->usb_receiver!=NULL);
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->usb_toggle,FALSE,FALSE,0);
    g_signal_connect(a->usb_toggle,"toggled",G_CALLBACK(usb_toggled),a);
    a->fm_toggle=gtk_toggle_button_new_with_label("FM");
    gtk_widget_set_name(a->fm_toggle,"spectrum-fm");
    atk_object_set_name(gtk_widget_get_accessible(a->fm_toggle),"FM receiver on/off");
    gtk_widget_set_tooltip_text(a->fm_toggle,usb_error ? usb_error->message :
        "FM (F) · 12.5 kHz · Page Up / Page Down: -2.5 / +2.5 kHz");
    gtk_widget_set_sensitive(a->fm_toggle,a->usb_receiver!=NULL);
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->fm_toggle,FALSE,FALSE,0);
    g_signal_connect(a->fm_toggle,"toggled",G_CALLBACK(usb_toggled),a);
    a->fm_data_toggle=gtk_toggle_button_new_with_label("FM-DATA");
    gtk_widget_set_name(a->fm_data_toggle,"spectrum-fm-data");
    atk_object_set_name(gtk_widget_get_accessible(a->fm_data_toggle),"FM-DATA receiver on/off");
    gtk_widget_set_tooltip_text(a->fm_data_toggle,usb_error ? usb_error->message :
        "FM-DATA (D) · 20 kHz · flat audio · Page Up / Page Down: -2.5 / +2.5 kHz");
    gtk_widget_set_sensitive(a->fm_data_toggle,a->usb_receiver!=NULL);
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->fm_data_toggle,FALSE,FALSE,0);
    g_signal_connect(a->fm_data_toggle,"toggled",G_CALLBACK(usb_toggled),a);
    a->reception_button=gtk_button_new_with_label("Log");
    gtk_widget_set_name(a->reception_button,"spectrum-log");
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->reception_button,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(a->reception_button,"Log the current reception, including PI and PS for WBFM");
    g_signal_connect(a->reception_button,"clicked",G_CALLBACK(show_reception_log),a);
    gtk_widget_set_hexpand(view, TRUE); gtk_widget_set_vexpand(view, TRUE);
    gtk_grid_attach(GTK_GRID(a->dashboard), view, 0, 0, 1, 1);
    a->lower = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_container_set_border_width(GTK_CONTAINER(a->lower), 6);
    gtk_widget_set_hexpand(a->lower, TRUE);
    GtkWidget *lower_scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lower_scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    /* Reserve the panels' natural height; the spectrum takes the remaining
     * space. Small screens can still scroll the lower panels. */
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(lower_scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(lower_scroll), work.height*.55);
    gtk_widget_set_vexpand(lower_scroll,FALSE);
    gtk_container_add(GTK_CONTAINER(lower_scroll), a->lower);
    GtkWidget *lower_row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0);
    gtk_box_pack_start(GTK_BOX(lower_row),lower_scroll,TRUE,TRUE,0);
    gtk_grid_attach(GTK_GRID(a->dashboard),lower_row,0,1,1,1);
    /* Stack Status below Service info and the meter below Received video. */
    GtkWidget *receiver_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *decoder=decoder_view_create(&a->decoder_view);
    GtkWidget *constellation=gtk_widget_get_parent(a->decoder_view.area);
    g_object_ref(constellation);
    gtk_container_remove(GTK_CONTAINER(decoder),constellation);
    GtkWidget *constellation_column=gtk_box_new(GTK_ORIENTATION_VERTICAL,5);
    gtk_box_pack_start(GTK_BOX(constellation_column),constellation,FALSE,FALSE,0);
    g_object_unref(constellation);
    gtk_box_pack_start(GTK_BOX(constellation_column),presets_create(a),FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(decoder),constellation_column,FALSE,FALSE,0);
    gtk_box_reorder_child(GTK_BOX(decoder),constellation_column,0);
    dab_view_create(&a->dab,&a->decoder_view,GTK_WINDOW(a->window),dab_log_reception,dab_logged_tii,a);
    gtk_box_pack_start(GTK_BOX(a->iq_view.filter_controls),a->dab.tii_button,FALSE,FALSE,0);
    gtk_box_reorder_child(GTK_BOX(a->iq_view.filter_controls),a->dab.tii_button,1);
    GtkWidget *service_column=gtk_box_new(GTK_ORIENTATION_VERTICAL,5);
    g_object_ref(a->decoder_view.service_frame);
    gtk_container_remove(GTK_CONTAINER(decoder),a->decoder_view.service_frame);
    gtk_box_pack_start(GTK_BOX(decoder),service_column,FALSE,FALSE,0);
    GtkWidget *status_frame=gtk_frame_new("Status");
    a->status=gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(a->status),0);
    gtk_label_set_yalign(GTK_LABEL(a->status),0);
    gtk_label_set_line_wrap(GTK_LABEL(a->status),TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(a->status),PANGO_WRAP_WORD_CHAR);
    gtk_label_set_ellipsize(GTK_LABEL(a->status),PANGO_ELLIPSIZE_END);
    gtk_label_set_lines(GTK_LABEL(a->status),2);
    gtk_label_set_width_chars(GTK_LABEL(a->status),1);
    gtk_label_set_max_width_chars(GTK_LABEL(a->status),48);
    gtk_widget_set_margin_start(a->status,8);
    gtk_widget_set_margin_end(a->status,8);
    gtk_widget_set_margin_top(a->status,4);
    gtk_widget_set_margin_bottom(a->status,4);
    gtk_widget_set_size_request(a->status,-1,36);
    gtk_container_add(GTK_CONTAINER(status_frame),a->status);
    fmatv_service_create(&a->analog_service,a->decoder_view.service_frame);
    GtkWidget *stereo_lamp=a->decoder_view.stereo_lamp=gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(stereo_lamp),0);
    gtk_label_set_yalign(GTK_LABEL(stereo_lamp),0);
    gtk_widget_set_tooltip_text(stereo_lamp,"Green when the WBFM decoder detects the CCIR 19 kHz pilot or OIRT 31.25 kHz carrier");
    GtkWidget *radio=gtk_grid_new();
    gtk_container_set_border_width(GTK_CONTAINER(radio),8);
    gtk_grid_set_column_spacing(GTK_GRID(radio),12);
    gtk_grid_set_row_spacing(GTK_GRID(radio),6);
    gtk_grid_attach(GTK_GRID(radio),stereo_lamp,0,0,1,1);
    a->decoder_view.rds_lamp=gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(a->decoder_view.rds_lamp),0);
    gtk_grid_attach(GTK_GRID(radio),a->decoder_view.rds_lamp,1,0,1,1);
    const char *captions[]={"PI","PS","RadioText"};
    for (unsigned i=0;i<G_N_ELEMENTS(captions);i++) {
        GtkWidget *caption=gtk_label_new(captions[i]);
        gtk_label_set_xalign(GTK_LABEL(caption),0);
        gtk_grid_attach(GTK_GRID(radio),caption,0,i+1,1,1);
        GtkWidget *value=a->decoder_view.rds_fields[i]=gtk_label_new("—");
        gtk_label_set_xalign(GTK_LABEL(value),0);
        gtk_label_set_line_wrap(GTK_LABEL(value),TRUE);
        gtk_label_set_line_wrap_mode(GTK_LABEL(value),PANGO_WRAP_WORD_CHAR);
        gtk_label_set_max_width_chars(GTK_LABEL(value),22);
        gtk_grid_attach(GTK_GRID(radio),value,1,i+1,1,1);
    }
    GtkWidget *strength=gtk_label_new("Signal strength");
    gtk_label_set_xalign(GTK_LABEL(strength),0);
    gtk_grid_attach(GTK_GRID(radio),strength,0,4,1,1);
    a->decoder_view.wbfm_signal=gtk_label_new("—");
    gtk_label_set_xalign(GTK_LABEL(a->decoder_view.wbfm_signal),0);
    gtk_widget_set_tooltip_text(a->decoder_view.wbfm_signal,"Mean received channel power relative to SDR full scale, averaged over 100 ms");
    gtk_grid_attach(GTK_GRID(radio),a->decoder_view.wbfm_signal,1,4,1,1);
    GtkWidget *snr_caption=gtk_label_new("SNR (est.)");
    gtk_label_set_xalign(GTK_LABEL(snr_caption),0);
    gtk_grid_attach(GTK_GRID(radio),snr_caption,0,5,1,1);
    a->decoder_view.wbfm_snr=gtk_label_new("—");
    gtk_label_set_xalign(GTK_LABEL(a->decoder_view.wbfm_snr),0);
    gtk_widget_set_tooltip_text(a->decoder_view.wbfm_snr,"Estimated RF signal-to-noise ratio in the received FM channel. Multipath, interference and narrow filters affect this estimate.");
    gtk_grid_attach(GTK_GRID(radio),a->decoder_view.wbfm_snr,1,5,1,1);
    const char *mpx_captions[]={"MPX peak","MPX power (60 s)"};
    const char *mpx_tips[]={"Maximum absolute composite deviation in the latest reporting interval (about 100 ms). 75 kHz equals 100%.",
        "Average received multiplex power over the last 60 complete seconds. A sine with 19 kHz peak deviation gives 0 dBr."};
    GtkWidget **mpx_values[]={&a->decoder_view.wbfm_peak,&a->decoder_view.wbfm_power};
    for (unsigned i=0;i<G_N_ELEMENTS(mpx_values);i++) {
        GtkWidget *caption=a->wbfm_mpx_captions[i]=gtk_label_new(mpx_captions[i]);
        GtkWidget *value=*mpx_values[i]=gtk_label_new("—");
        gtk_label_set_xalign(GTK_LABEL(caption),0);
        gtk_label_set_xalign(GTK_LABEL(value),0);
        gtk_widget_set_no_show_all(caption,TRUE);
        gtk_widget_set_no_show_all(value,TRUE);
        g_object_bind_property(caption,"visible",value,"visible",G_BINDING_SYNC_CREATE);
        gtk_widget_set_tooltip_text(value,mpx_tips[i]);
        gtk_grid_attach(GTK_GRID(radio),caption,0,6+i,1,1);
        gtk_grid_attach(GTK_GRID(radio),value,1,6+i,1,1);
    }
    gtk_stack_add_named(GTK_STACK(a->analog_service.stack),radio,"wbfm");
    gtk_stack_add_named(GTK_STACK(a->analog_service.stack),avm_service_create(&a->avm_service),"avm");
    a->pzn_service=gtk_grid_new();
    GtkGrid *pzn_grid=GTK_GRID(a->pzn_service);
    gtk_widget_set_valign(a->pzn_service,GTK_ALIGN_START);
    gtk_container_set_border_width(GTK_CONTAINER(pzn_grid),8);
    gtk_grid_set_column_spacing(pzn_grid,12);
    gtk_grid_set_row_spacing(pzn_grid,6);
    for (unsigned i=0;i<G_N_ELEMENTS(a->pzn_lamps);i++) {
        a->pzn_lamps[i]=gtk_label_new(NULL);
        gtk_label_set_xalign(GTK_LABEL(a->pzn_lamps[i]),0);
        gtk_grid_attach(pzn_grid,a->pzn_lamps[i],i,0,1,1);
    }
    const char *pzn_captions[]={"Selected","Detected","Station ID","Frame","Header data","Good frames","CRC errors","MER"};
    for (unsigned i=0;i<G_N_ELEMENTS(pzn_captions);i++) {
        GtkWidget *caption=gtk_label_new(pzn_captions[i]);
        GtkWidget *value=a->pzn_values[i]=gtk_label_new("—");
        gtk_label_set_xalign(GTK_LABEL(caption),0);
        gtk_label_set_xalign(GTK_LABEL(value),0);
        gtk_grid_attach(pzn_grid,caption,0,i+1,1,1);
        gtk_grid_attach(pzn_grid,value,1,i+1,1,1);
    }
    a->pzn_description=gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(a->pzn_description),0);
    gtk_label_set_line_wrap(GTK_LABEL(a->pzn_description),TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(a->pzn_description),PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(a->pzn_description),38);
    gtk_widget_set_no_show_all(a->pzn_description,TRUE);
    gtk_grid_attach(pzn_grid,a->pzn_description,0,1+G_N_ELEMENTS(pzn_captions),2,1);
    gtk_stack_add_named(GTK_STACK(a->analog_service.stack),a->pzn_service,"diginicam");
    gtk_stack_add_named(GTK_STACK(a->analog_service.stack),gtk_label_new("NICAM-728 · DQPSK · 32 kHz stereo"),"nicam");
    decoder_view_tick(&a->decoder_view,FALSE,standards[STANDARD_WBFM]);
    gtk_box_pack_start(GTK_BOX(service_column),a->decoder_view.service_frame,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(service_column),status_frame,FALSE,FALSE,0);
    g_object_unref(a->decoder_view.service_frame);
    gtk_box_pack_start(GTK_BOX(receiver_row),decoder,FALSE,FALSE,0);
    GtkWidget *video_column=gtk_box_new(GTK_ORIENTATION_VERTICAL,5);
    GtkWidget *video_frame = video_view_create(&a->video_view);a->video_frame=video_frame;
    a->analog_service.caption=gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(a->analog_service.caption),PANGO_ELLIPSIZE_END);
    GtkWidget *video_box=gtk_widget_get_parent(a->video_view.notice);
    gtk_box_pack_start(GTK_BOX(video_box),a->analog_service.caption,FALSE,FALSE,0);
    char *gpu_program = setting(a, "ffplay", "gpu_program"), *gpu_device = setting(a, "ffplay", "gpu_device");
    video_view_set_gpu_player(&a->video_view, gpu_program, gpu_device);
    g_free(gpu_program); g_free(gpu_device);
    gtk_widget_set_hexpand(video_frame, FALSE);
    /* Preserve the original video size: match Service info in both axes,
     * reserving additional space below the video for the signal meter. */
    GtkSizeGroup *panel_size = gtk_size_group_new(GTK_SIZE_GROUP_BOTH);
    gtk_size_group_add_widget(panel_size, a->decoder_view.service_frame);
    gtk_size_group_add_widget(panel_size, video_frame);
    gtk_size_group_add_widget(panel_size, a->dab.image_frame);
    g_object_unref(panel_size);
    gtk_box_pack_start(GTK_BOX(video_column),video_frame,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(video_column),a->dab.image_frame,FALSE,FALSE,0);
    GtkWidget *meter=signal_meter_create(&a->iq_view.meter,a->config);
    a->wbfm_meter_height=gtk_size_group_new(GTK_SIZE_GROUP_NONE);
    gtk_size_group_add_widget(a->wbfm_meter_height,a->decoder_view.service_frame);
    gtk_size_group_add_widget(a->wbfm_meter_height,meter);
    gtk_box_pack_start(GTK_BOX(video_column),meter,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(receiver_row),video_column,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(receiver_row),avm_spectrum_create(&a->iq_view.avm,
        iq_view_saved_level(a->config,"avm_brightness_db",-12,-24,24)),FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(receiver_row), scatter_view_create(&a->scatter_view), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(receiver_row), program_view_create(&a->programs, select_program, a), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(receiver_row),a->dab.stations_frame,FALSE,FALSE,0);
    a->pzn_logo=gtk_image_new();
    gtk_widget_set_tooltip_text(a->pzn_logo,"digiNICAM");
    gtk_widget_set_no_show_all(a->pzn_logo,TRUE);
    gtk_widget_set_size_request(a->pzn_logo,PZN_LOGO_WIDTH,PZN_LOGO_HEIGHT);
    gtk_widget_set_halign(a->pzn_logo,GTK_ALIGN_CENTER);
    gtk_widget_set_valign(a->pzn_logo,GTK_ALIGN_START);
    g_object_set(a->pzn_logo,"yalign",0.0,NULL);
    gtk_box_pack_end(GTK_BOX(receiver_row),a->pzn_logo,TRUE,TRUE,0);
    GtkWidget *vu=decoder_audio_meter_create(&a->decoder_view);
    gtk_widget_set_margin_end(vu,IQ_PLOT_RIGHT_MARGIN);
    gtk_widget_set_margin_top(vu,6);
    gtk_widget_set_margin_bottom(vu,6);
    gtk_box_pack_end(GTK_BOX(lower_row),vu,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(a->lower), receiver_row, FALSE, FALSE, 0);
    create_mode_renderer(a);
    create_tci(a,usb_error ? usb_error->message : NULL);
    g_clear_error(&usb_error);
    populate_rates(a); populate_fecs(a);
    create_diagnostics(a);
    create_config(a);
    source_changed(a->source_box, a);
    connect_settings_controls(a);
    g_signal_connect(a->window, "key-press-event", G_CALLBACK(tuning_key), a);
    g_signal_connect(a->filter_box, "toggled", G_CALLBACK(filter_changed), a);
    g_signal_connect(a->scatter_box, "toggled", G_CALLBACK(scatter_changed), a);
    g_signal_connect(a->power_button, "clicked", G_CALLBACK(power_clicked), a);
    g_signal_connect(a->window, "delete-event", G_CALLBACK(window_close), a);
    a->iq_view.timer = g_timeout_add(100, monitor_tick, a);
    guint decoder_timer = g_timeout_add(50, decoder_tick, a);
    monitor_tick(a); decoder_tick(a); refresh_preview(a); gtk_widget_show_all(a->window); scatter_refresh(a);
    int saved_monitor = g_key_file_get_integer(a->presets,"hdmi","monitor",NULL);
    if (saved_monitor > 0 && !hdmi_monitor(a,saved_monitor))
        status(a, "Saved HDMI monitor is unavailable");
    if (start_usb && a->usb_receiver)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->usb_toggle), TRUE);
    gtk_main();
    g_clear_object(&a->wbfm_meter_height);
    g_clear_pointer(&a->presets,g_key_file_unref);
    g_clear_pointer(&a->preset_signature,g_free);
    g_source_remove(decoder_timer);
    g_source_remove(a->iq_view.timer);
    usb_receiver_free(a->usb_receiver); a->usb_receiver=NULL;
    decoder_view_stop(&a->decoder_view);
    video_view_destroy(&a->video_view);
    scatter_view_reset(&a->scatter_view);
    if (a->iq_view.fd >= 0) close(a->iq_view.fd);
    ts_info_view_destroy(&a->information);
    gtk_widget_destroy(a->mode_dialog);
    gtk_widget_destroy(a->renderer_dialog);
    gtk_widget_destroy(a->tci_dialog);
    if (a->status_endpoint_dialog) gtk_widget_destroy(a->status_endpoint_dialog);
    gtk_widget_destroy(a->diagnostics_dialog);
    gtk_widget_destroy(a->config_dialog);
    dab_view_destroy(&a->dab);
    gtk_widget_destroy(a->window);
}

static void load_session(App *a) {
    int audio=g_key_file_get_integer(a->config,"fmatv","audio_source",NULL);
    a->fmatv_audio=audio>=FM_SOUND_6 && audio<=FM_SOUND_OFF ? audio : FM_SOUND_6;
    char *avm=g_key_file_get_string(a->config,"avm","submode",NULL);
    a->avm_profile=choice(avm ? avm : "VU80",avm_profiles,G_N_ELEMENTS(avm_profiles),"AVM submode");
    g_free(avm);
    char *submode=g_key_file_get_string(a->config,"diginicam","submode",NULL);
    a->pzn_selection=0;
    for (int i=1;i<PZN_MODES;i++) if (!g_strcmp0(submode,pzn_labels[i])) a->pzn_selection=i;
    g_free(submode);
    if (g_key_file_has_key(a->config, "session", "renderer", NULL)) {
        char *renderer = setting(a, "session", "renderer");
        a->renderer = choice(renderer, renderers, G_N_ELEMENTS(renderers), "renderer");
        g_free(renderer);
    }
    const char *keys[] = {"source", "standard", "constellation", "fec", "gi"};
    const char **lists[] = {sources, standards, constellations, fecs, guards};
    int counts[] = {G_N_ELEMENTS(sources), G_N_ELEMENTS(standards), G_N_ELEMENTS(constellations),
                    G_N_ELEMENTS(fecs), G_N_ELEMENTS(guards)};
    int *values[] = {&a->source, &a->standard, &a->constellation, &a->fec, &a->gi};
    for (unsigned i = 0; i < G_N_ELEMENTS(keys); ++i) {
        if (!g_key_file_has_key(a->config, "session", keys[i], NULL)) continue;
        char *value = setting(a, "session", keys[i]);
        *values[i] = choice(value, lists[i], counts[i], keys[i]); g_free(value);
    }
    /* An old session or preset describes one selected source/mode pair. */
    const char *section=shift_section(a);
    if (section && !g_key_file_has_key(a->config,section,"tune_shift_hz",NULL)) {
        char *legacy=g_key_file_get_value(a->config,sources[a->source],"receiver_offset",NULL);
        if (legacy) g_key_file_set_value(a->config,section,"tune_shift_hz",legacy);
        g_free(legacy);
    }
    for (unsigned i=0;i<G_N_ELEMENTS(sources);++i)
        g_key_file_remove_key(a->config,sources[i],"receiver_offset",NULL);
    a->sr = a->source==SOURCE_MT_EXPRESS ? mt_setting(a,"symbol_rate") : g_key_file_has_key(a->config, "session", "sr", NULL) ?
        integer_setting(a, "session", "sr", 1, 100000000) : (a->standard == 4 ? 1536000 : a->standard == 3 ? 8000000 : a->standard == 2 ? 150000 : 125000);
    if (a->standard==STANDARD_AVM) a->sr=avm_bandwidth[a->avm_profile];
    if (a->standard >= 3) { a->fec=0; a->gi=3; a->constellation=0; }
    if (g_key_file_has_key(a->config, "session", "scatterfix", NULL)) {
        GError *error = NULL;
        a->scatter = g_key_file_get_boolean(a->config, "session", "scatterfix", &error);
        if (error) fatal("Config [session] scatterfix: %s", error->message);
    }
}

/* Presets store the same receiver snapshot as W, independently of the active
 * INI. Station/logging and the diagnostic endpoint remain application-wide. */
static char *preset_snapshot(App *a) {
    collect_settings(a,FALSE);
    GKeyFile *copy=g_key_file_new();
    char *data=g_key_file_to_data(a->config,NULL,NULL);
    g_key_file_load_from_data(copy,data,-1,G_KEY_FILE_NONE,NULL);g_free(data);
    g_key_file_remove_group(copy,"logging",NULL);
    g_key_file_remove_group(copy,"status",NULL);
    /* Save RF center for managed inputs so recalling after editing or deleting
     * a global range resolves the preset against the current table. */
    for (int i=1;i<SOURCE_FILE;i++) {
        if (!g_key_file_has_key(copy,"converter_ranges",sources[i],NULL)) continue;
        double center=g_key_file_get_double(copy,sources[i],"frequency",NULL)
            +g_key_file_get_double(copy,sources[i],"lo_offset",NULL);
        g_key_file_set_double(copy,sources[i],"frequency",center);
        g_key_file_set_double(copy,sources[i],"lo_offset",0);
    }
    g_key_file_remove_group(copy,"converter_ranges",NULL);
    data=g_key_file_to_data(copy,NULL,NULL);g_key_file_unref(copy);
    return data;
}

static gboolean preset_equal(const char *left,const char *right) {
    GKeyFile *a=g_key_file_new(), *b=g_key_file_new();
    gboolean equal=g_key_file_load_from_data(a,left,-1,G_KEY_FILE_NONE,NULL) &&
        g_key_file_load_from_data(b,right,-1,G_KEY_FILE_NONE,NULL);
    gsize na=0,nb=0;char **groups=g_key_file_get_groups(a,&na);
    char **other=g_key_file_get_groups(b,&nb);equal=equal && na==nb;g_strfreev(other);
    for (gsize i=0;equal && i<na;++i) {
        gsize ka=0,kb=0;char **keys=g_key_file_get_keys(a,groups[i],&ka,NULL);
        other=g_key_file_get_keys(b,groups[i],&kb,NULL);equal=ka==kb;g_strfreev(other);
        for (gsize j=0;equal && j<ka;++j) {
            char *va=g_key_file_get_value(a,groups[i],keys[j],NULL);
            char *vb=g_key_file_get_value(b,groups[i],keys[j],NULL);
            equal=!g_strcmp0(va,vb);g_free(va);g_free(vb);
        }
        g_strfreev(keys);
    }
    g_strfreev(groups);g_key_file_unref(a);g_key_file_unref(b);return equal;
}

static char *preset_label(App *a,int index) {
    char group[24];g_snprintf(group,sizeof(group),"preset%d",index);
    char *label=g_key_file_get_string(a->presets,group,"label",NULL);
    if (!label || !*label) {g_free(label);return g_strdup_printf("Preset %d",index);}
    return label;
}

static gboolean presets_write(App *a) {
    char *path=g_strconcat(a->config_path,".presets.ini",NULL);
    char *data=g_key_file_to_data(a->presets,NULL,NULL);GError *error=NULL;
    GFile *file=g_file_new_for_path(path);
    gboolean ok=g_file_replace_contents(file,data,strlen(data),NULL,FALSE,
        G_FILE_CREATE_PRIVATE,NULL,NULL,&error);
    if (!ok) {
        char *message=g_strdup_printf("Cannot save presets: %s",error->message);
        status(a,message);gtk_label_set_text(GTK_LABEL(a->preset_message),message);g_free(message);
    }
    g_clear_error(&error);g_object_unref(file);g_free(data);g_free(path);return ok;
}

static void presets_refresh(App *a) {
    if (!a->presets) return;
    if (a->active_preset && a->preset_signature) {
        char *current=preset_snapshot(a);
        if (!preset_equal(current,a->preset_signature)) a->active_preset=0;
        g_free(current);
    }
    for (int i=0;i<PRESET_COUNT;++i) {
        char group[24];g_snprintf(group,sizeof(group),"preset%d",i+1);
        char *label=preset_label(a,i+1);gtk_button_set_label(GTK_BUTTON(a->preset_buttons[i]),label);
        if (a->hdmi_menu) {
            GtkWidget *row=a->hdmi_preset_rows[i];
            if (g_strcmp0(gtk_label_get_text(GTK_LABEL(row)),label))
                gtk_label_set_text(GTK_LABEL(row),label);
            if (a->active_preset==i+1) gtk_widget_set_state_flags(row,GTK_STATE_FLAG_SELECTED,FALSE);
            else gtk_widget_unset_state_flags(row,GTK_STATE_FLAG_SELECTED);
        }
        g_free(label);
        gboolean saved=g_key_file_has_key(a->presets,group,"settings",NULL);
        gtk_widget_set_sensitive(a->preset_buttons[i],saved && !a->stopping);
        gtk_widget_set_tooltip_text(a->preset_buttons[i],saved ?
            "Load preset and stop reception. Click Start SDR to receive." :
            "Empty preset. Open Presets in the menu to save current settings.");
        GtkStyleContext *style=gtk_widget_get_style_context(a->preset_buttons[i]);
        if (a->active_preset==i+1) gtk_style_context_add_class(style,"preset-active");
        else gtk_style_context_remove_class(style,"preset-active");
    }
}

static void preset_apply(App *a,int index) {
    char group[24];g_snprintf(group,sizeof(group),"preset%d",index);
    char *data=g_key_file_get_string(a->presets,group,"settings",NULL);
    GKeyFile *saved=g_key_file_new();GError *error=NULL;
    if (!data || !g_key_file_load_from_data(saved,data,-1,G_KEY_FILE_NONE,&error)) {
        status(a,error ? error->message : "This preset is empty");
        g_clear_error(&error);g_free(data);g_key_file_unref(saved);return;
    }
    /* Presets written before moon tracking selected the uncorrected channel. */
    if (!g_key_file_has_group(saved,"moon"))
        g_key_file_remove_group(a->config,"moon",NULL);
    const char *shift_groups[]={"dvbs","dvbs2","dvbt","diginicam","avm"};
    for (unsigned i=0;i<G_N_ELEMENTS(shift_groups);++i)
        g_key_file_remove_key(a->config,shift_groups[i],"tune_shift_hz",NULL);
    /* Keep global settings current; replace the receiver's saved groups. */
    gsize count;char **groups=g_key_file_get_groups(saved,&count);
    for (gsize i=0;i<count;++i) {
        if (!strcmp(groups[i],"logging") || !strcmp(groups[i],"status") || !strcmp(groups[i],"converter_ranges")) continue;
        g_key_file_remove_group(a->config,groups[i],NULL);
        char **keys=g_key_file_get_keys(saved,groups[i],NULL,NULL);
        for (int j=0;keys[j];++j) {
            char *value=g_key_file_get_value(saved,groups[i],keys[j],NULL);
            g_key_file_set_value(a->config,groups[i],keys[j],value);g_free(value);
        }
        g_strfreev(keys);
    }
    g_strfreev(groups);g_key_file_unref(saved);g_free(data);
    load_session(a);source_defaults(a);
    /* Rebuild the settings dialogs so every mode-specific field reflects the
     * snapshot, including fields belonging to currently inactive SDRs. */
    gtk_widget_destroy(a->mode_dialog);gtk_widget_destroy(a->renderer_dialog);
    gtk_widget_destroy(a->config_dialog);gtk_widget_destroy(a->tci_dialog);
    memset(a->hardware_entries,0,sizeof(a->hardware_entries));
    create_mode_renderer(a);create_config(a);create_tci(a,NULL);
    populate_rates(a);populate_fecs(a);
    source_changed(a->source_box,a);
    connect_settings_controls(a);
    g_signal_handlers_block_by_func(a->scatter_box,scatter_changed,a);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box),a->scatter);
    g_signal_handlers_unblock_by_func(a->scatter_box,scatter_changed,a);
    avm_waterfall_set_level(&a->iq_view.avm,iq_view_saved_level(a->config,"avm_brightness_db",-12,-24,24));
    a->iq_view.floor=iq_view_saved_level(a->config,"floor_dbfs_hz",-160,-200,-10);
    a->iq_view.span=iq_view_saved_level(a->config,"range_db",100,10,160);
    a->iq_view.meter.reference=signal_meter_setting(a->config,"meter_reference_dbfs",-50,-200,20);
    a->iq_view.meter.span=signal_meter_setting(a->config,"meter_range_db",80,1,160);
    a->iq_view.meter.interval=signal_meter_setting(a->config,"meter_seconds_per_point",.1,.1,12.8);
    signal_meter_reset(&a->iq_view.meter);
    char *program=setting(a,"ffplay","gpu_program"),*device=setting(a,"ffplay","gpu_device");
    video_view_set_gpu_player(&a->video_view,program,device);g_free(program);g_free(device);
    if (a->moon_dialog) {
        gtk_widget_destroy(a->moon_dialog); a->moon_dialog=NULL;
    }
    a->exit_code=0;refresh_preview(a);monitor_refresh(a);
    g_free(a->preset_signature);a->preset_signature=preset_snapshot(a);a->active_preset=index;
    presets_refresh(a);
    char *label=preset_label(a,index),*message=g_strdup_printf("Preset %s loaded · click Start SDR",label);
    status(a,message);g_free(label);g_free(message);
}

static void preset_clicked(GtkButton *button,gpointer data) {
    App *a=data;if (a->stopping) return;
    int index=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),"preset-index"));
    if (a->running) {a->pending_preset=index;stop_pipeline(a);}
    else preset_apply(a,index);
}

static void preset_store(GtkButton *button,gpointer data) {
    App *a=data;int index=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),"preset-index"));
    if (a->stopping) {gtk_label_set_text(GTK_LABEL(a->preset_message),"Wait until reception has stopped.");return;}
    collect_settings(a,TRUE);
    char *snapshot=preset_snapshot(a),*backup=g_key_file_to_data(a->presets,NULL,NULL);
    char group[24];g_snprintf(group,sizeof(group),"preset%d",index);
    g_key_file_set_string(a->presets,group,"settings",snapshot);
    g_key_file_set_string(a->presets,group,"label",gtk_entry_get_text(GTK_ENTRY(a->preset_labels[index-1])));
    if (presets_write(a)) gtk_label_set_text(GTK_LABEL(a->preset_message),"Current settings saved to this preset. The regular INI is unchanged.");
    else g_key_file_load_from_data(a->presets,backup,-1,G_KEY_FILE_NONE,NULL);
    g_free(backup);g_free(snapshot);presets_refresh(a);
}

static void presets_response(GtkDialog *dialog,gint response,gpointer data) {
    (void)response;App *a=data;char *backup=g_key_file_to_data(a->presets,NULL,NULL);
    for (int i=0;i<PRESET_COUNT;++i) {
        char group[24];g_snprintf(group,sizeof(group),"preset%d",i+1);
        g_key_file_set_string(a->presets,group,"label",gtk_entry_get_text(GTK_ENTRY(a->preset_labels[i])));
    }
    if (presets_write(a)) gtk_widget_hide(GTK_WIDGET(dialog));
    else g_key_file_load_from_data(a->presets,backup,-1,G_KEY_FILE_NONE,NULL);
    g_free(backup);presets_refresh(a);
}
static gboolean presets_close(GtkWidget *widget,GdkEvent *event,gpointer data) {
    (void)event;presets_response(GTK_DIALOG(widget),GTK_RESPONSE_CLOSE,data);return TRUE;
}
static void show_presets(GtkWidget *widget,gpointer data) {
    (void)widget;App *a=data;
    if (!a->presets_dialog) {
        GtkWidget *grid;a->presets_dialog=settings_dialog(a,"Presets · Receiver settings",&grid);
        GtkWidget *hint=gtk_label_new("Set each button label. Save current settings stores only that preset.\n"
            "Selecting a preset stops reception; click Start SDR to receive.\n"
            "Changing settings clears the green selection. Logging and status endpoint settings are shared.");
        gtk_label_set_xalign(GTK_LABEL(hint),0);gtk_grid_attach(GTK_GRID(grid),hint,0,0,3,1);
        for (int i=0;i<PRESET_COUNT;++i) {
            char *number=g_strdup_printf("%d",i+1),*label=preset_label(a,i+1);
            gtk_grid_attach(GTK_GRID(grid),gtk_label_new(number),0,i+1,1,1);g_free(number);
            a->preset_labels[i]=gtk_entry_new();gtk_entry_set_max_length(GTK_ENTRY(a->preset_labels[i]),40);
            gtk_entry_set_text(GTK_ENTRY(a->preset_labels[i]),label);g_free(label);
            gtk_grid_attach(GTK_GRID(grid),a->preset_labels[i],1,i+1,1,1);
            GtkWidget *save=gtk_button_new_with_label("Save current settings");
            g_object_set_data(G_OBJECT(save),"preset-index",GINT_TO_POINTER(i+1));
            g_signal_connect(save,"clicked",G_CALLBACK(preset_store),a);
            gtk_grid_attach(GTK_GRID(grid),save,2,i+1,1,1);
        }
        a->preset_message=gtk_label_new("");gtk_label_set_line_wrap(GTK_LABEL(a->preset_message),TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(a->preset_message),70);
        gtk_grid_attach(GTK_GRID(grid),a->preset_message,0,PRESET_COUNT+1,3,1);
        g_signal_connect(a->presets_dialog,"response",G_CALLBACK(presets_response),a);
        g_signal_connect(a->presets_dialog,"delete-event",G_CALLBACK(presets_close),a);
    }
    gtk_widget_show_all(a->presets_dialog);gtk_window_present(GTK_WINDOW(a->presets_dialog));
}

static GtkWidget *presets_create(App *a) {
    a->presets=g_key_file_new();char *path=g_strconcat(a->config_path,".presets.ini",NULL);GError *error=NULL;
    if (!g_key_file_load_from_file(a->presets,path,G_KEY_FILE_NONE,&error) &&
        !g_error_matches(error,G_FILE_ERROR,G_FILE_ERROR_NOENT)) {
        status(a,error->message);
    }
    g_clear_error(&error);g_free(path);
    GtkWidget *grid=gtk_grid_new();gtk_grid_set_column_homogeneous(GTK_GRID(grid),TRUE);
    gtk_grid_set_row_homogeneous(GTK_GRID(grid),TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid),4);gtk_grid_set_row_spacing(GTK_GRID(grid),4);
    gtk_widget_set_size_request(grid,220,-1);
    for (int i=0;i<PRESET_COUNT;++i) {
        a->preset_buttons[i]=gtk_button_new_with_label("");
        GtkWidget *label=gtk_bin_get_child(GTK_BIN(a->preset_buttons[i]));
        gtk_label_set_ellipsize(GTK_LABEL(label),PANGO_ELLIPSIZE_END);
        gtk_label_set_width_chars(GTK_LABEL(label),6);gtk_label_set_max_width_chars(GTK_LABEL(label),8);
        gtk_style_context_add_class(gtk_widget_get_style_context(a->preset_buttons[i]),"receiver-preset");
        g_object_set_data(G_OBJECT(a->preset_buttons[i]),"preset-index",GINT_TO_POINTER(i+1));
        g_signal_connect(a->preset_buttons[i],"clicked",G_CALLBACK(preset_clicked),a);
        gtk_grid_attach(GTK_GRID(grid),a->preset_buttons[i],i%2,i/2,1,1);
    }
    presets_refresh(a);return grid;
}

static const char *control_failure(const char **error,const char *code,const char *message) {
    *error=message;
    return code;
}

static gboolean control_number(const char *value,guint64 max,guint64 *number) {
    return g_ascii_string_to_unsigned(value,10,1,max,number,NULL);
}

static const char *network_control(gpointer data,const char *command,const char **error) {
    App *a=data;
    const char *bad="400 Bad Request", *conflict="409 Conflict";
    if (!a->presets || !g_key_file_get_boolean(a->config,"status","control",NULL))
        return control_failure(error,"403 Forbidden","Enable remote control in Output > Status endpoint");
    if (a->closing) return control_failure(error,conflict,"Receiver is closing");
    if (g_str_has_prefix(command,"record/")) {
        const char *action=command+strlen("record/");
        gboolean start=!strcmp(action,"start");
        if (!start && strcmp(action,"stop"))
            return control_failure(error,bad,"Expected start or stop");
        if (a->record_pending) {
            if (start != a->recording) return "202 Accepted";
            return control_failure(error,conflict,"Wait for the pending IQ recording command");
        }
        if (start == a->recording) return "200 OK";
        if (!record_available(a))
            return control_failure(error,conflict,"IQ recording requires an active live IQ source");
        if (!request_recording(a,start))
            return control_failure(error,"500 Internal Server Error","Cannot send IQ recording command");
        return "202 Accepted";
    }
    if (g_str_has_prefix(command,"monitor/squelch/")) {
        const char *action=command+strlen("monitor/squelch/");
        if (strcmp(action,"on") && strcmp(action,"off"))
            return control_failure(error,bad,"Expected on or off");
        if (!a->usb_receiver) return control_failure(error,conflict,"Audio monitor unavailable");
        usb_receiver_set_fm_squelch(a->usb_receiver,!strcmp(action,"on"));
        return "200 OK";
    }
    if (g_str_has_prefix(command,"monitor/")) {
        const char *value=command+strlen("monitor/");
        GtkWidget *buttons[]={a->usb_toggle,a->fm_toggle,a->fm_data_toggle};
        gboolean off=!strcmp(value,"off");
        guint index=0;
        while (index<G_N_ELEMENTS(monitor_api_modes) && strcmp(value,monitor_api_modes[index])) ++index;
        if (!off && index==G_N_ELEMENTS(monitor_api_modes))
            return control_failure(error,bad,"Expected usb, fm, fm-data or off");
        if (off && !usb_receiver_running(a->usb_receiver)) return "200 OK";
        if (off) index=usb_receiver_mode(a->usb_receiver);
        if (!a->usb_receiver || !buttons[index])
            return control_failure(error,conflict,"Audio monitor unavailable");
        gboolean previous=usb_receiver_tci_only(a->usb_receiver);
        if (!off) usb_receiver_set_tci_only(a->usb_receiver,TRUE);
        GtkToggleButton *button=GTK_TOGGLE_BUTTON(buttons[index]);
        gtk_toggle_button_set_active(button,!off);
        if (!off && !gtk_toggle_button_get_active(button)) {
            usb_receiver_set_tci_only(a->usb_receiver,previous);
            return control_failure(error,conflict,gtk_label_get_text(GTK_LABEL(a->usb_status)));
        }
        return "200 OK";
    }
    if (g_str_has_prefix(command,"network-info/")) {
        const char *action = command + strlen("network-info/");
        if (strcmp(action,"on") && strcmp(action,"off"))
            return control_failure(error,bad,"Expected on or off");
        set_network_info_visible(a, !strcmp(action,"on"));
        return "200 OK";
    }
    if (g_str_has_prefix(command,"osd/")) {
        const char *side=command+strlen("osd/");
        if (strcmp(side,"off") && strcmp(side,"left") && strcmp(side,"right"))
            return control_failure(error,bad,"Expected left, right or off");
        if (!strcmp(side,"off")) {
            if (a->hdmi_menu) gtk_revealer_set_reveal_child(GTK_REVEALER(a->hdmi_menu),FALSE);
        } else {
            if (!a->hdmi_menu) return control_failure(error,conflict,"Enable HDMI first");
            GtkRevealer *panel=GTK_REVEALER(a->hdmi_menu);
            gboolean left=!strcmp(side,"left");
            GtkAlign edge=left ? GTK_ALIGN_START : GTK_ALIGN_END;
            if (gtk_widget_get_halign(a->hdmi_menu)!=edge) {
                gtk_revealer_set_transition_type(panel,GTK_REVEALER_TRANSITION_TYPE_NONE);
                gtk_revealer_set_reveal_child(panel,FALSE);
                gtk_widget_set_halign(a->hdmi_menu,edge);
            }
            gtk_revealer_set_transition_type(panel,left ? GTK_REVEALER_TRANSITION_TYPE_SLIDE_RIGHT :
                GTK_REVEALER_TRANSITION_TYPE_SLIDE_LEFT);
            gtk_revealer_set_reveal_child(panel,TRUE);
            a->hdmi_menu_refresh=0;
            update_hdmi_menu(a);
        }
        return "200 OK";
    }
    if (g_str_has_prefix(command,"hdmi/")) {
        const char *value = command + strlen("hdmi/");
        guint64 monitor = 0;
        if (strcmp(value,"off") && !control_number(value,G_MAXINT,&monitor))
            return control_failure(error,bad,"Expected a one-based monitor number or off");
        if (monitor && !analog_tv(a) && (a->renderer != RENDER_EMBEDDED || a->video_view.external))
            return control_failure(error,conflict,"Select the embedded player for HDMI");
        int previous = a->video_view.hdmi_monitor;
        if (!hdmi_monitor(a,(int)monitor))
            return control_failure(error,bad,"Monitor is unavailable");
        int saved = g_key_file_get_integer(a->presets,"hdmi","monitor",NULL);
        g_key_file_set_integer(a->presets,"hdmi","monitor",(int)monitor);
        if (!presets_write(a)) {
            g_key_file_set_integer(a->presets,"hdmi","monitor",saved);
            hdmi_monitor(a,previous);
            return control_failure(error,"500 Internal Server Error","Cannot save HDMI monitor");
        }
        return "200 OK";
    }
    if (!strcmp(command,"stop")) {
        stop_pipeline(a);
        return a->stopping ? "202 Accepted" : "200 OK";
    }
    if (g_str_has_prefix(command,"eit/")) {
        const char *mode=command+strlen("eit/");
        if (strcmp(mode,"on") && strcmp(mode,"off") && strcmp(mode,"toggle"))
            return control_failure(error,bad,"Expected on, off or toggle");
        gboolean enable=!strcmp(mode,"on") || (!strcmp(mode,"toggle") && !ts_info_view_eit_visible(&a->information));
        if (enable && (a->standard>=4 || !a->information.dialogs[0]))
            return control_failure(error,conflict,"EIT requires the DVB desktop interface");
        ts_info_view_set_eit_visible(&a->information,enable);
        return "200 OK";
    }
    if (!strcmp(command,"teletext/off")) {
        if (a->information.hdmi_page) gtk_widget_hide(a->information.hdmi_page);
        gtk_dialog_response(GTK_DIALOG(a->information.dialogs[1]),GTK_RESPONSE_CLOSE);
        return "200 OK";
    }
    if (a->stopping) return control_failure(error,conflict,"Wait until the receiver has stopped");
    if (g_str_has_prefix(command,"wbfm/fmdetector/")) {
        const char *value=command+strlen("wbfm/fmdetector/");
        if (strcmp(value,"fm0") && strcmp(value,"fm1"))
            return control_failure(error,bad,"Expected fm0 or fm1");
        if (!broadcast_radio(a)) return control_failure(error,conflict,"Select WBFM-CCIR or WBFM-OIRT first");
        if (!wbfm_set_detector(a,!strcmp(value,"fm1")))
            return control_failure(error,"500 Internal Server Error","Cannot update WBFM detector");
        return "200 OK";
    }
    if (g_str_has_prefix(command,"fmatv/fmdetector/")) {
        const char *value=command+strlen("fmatv/fmdetector/");
        if (strcmp(value,"fm0") && strcmp(value,"fm1") && strcmp(value,"fm2"))
            return control_failure(error,bad,"Expected fm0, fm1 or fm2");
        if (a->standard!=STANDARD_FMATV)
            return control_failure(error,conflict,"Select FM-ATV first");
        int mode=value[2]-'0';
        if (!fmatv_set_detector(a,mode))
            return control_failure(error,"500 Internal Server Error","Cannot update FM detector");
        return "200 OK";
    }
    if (g_str_has_prefix(command,"fmatv/framestack/")) {
        const char *action=command+strlen("fmatv/framestack/");
        guint64 depth=0;
        if (strcmp(action,"on") && strcmp(action,"off") &&
            !g_ascii_string_to_unsigned(action,10,1,FMATV_STACK_MAX,&depth,NULL))
            return control_failure(error,bad,"Expected on, off or a field count from 1 to 30");
        if (!a->framestack_box || !framestack_available(a))
            return control_failure(error,conflict,"Frame stacking requires analog TV above 10 MS/s");
        if (depth) gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->framestack_depth),depth);
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->framestack_box),!strcmp(action,"on"));
        return "200 OK";
    }
    if (g_str_has_prefix(command,"tsscatterfix/")) {
        const char *mode=command+strlen("tsscatterfix/");
        if (strcmp(mode,"on") && strcmp(mode,"off"))
            return control_failure(error,bad,"Expected on or off");
        if (!a->scatter_box || a->standard>=4)
            return control_failure(error,conflict,"TSscatterFix requires DVB mode in the desktop interface");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box),!strcmp(mode,"on"));
        return "200 OK";
    }
    if (!strcmp(command,"write")) {
        if (!save_settings(a)) return control_failure(error,"500 Internal Server Error",a->status_message);
        return "200 OK";
    }
    if (!strcmp(command,"start")) {
        start_pipeline(a);
        power_refresh(a);
        if (!a->running || a->exit_code)
            return control_failure(error,conflict,a->status_message ? a->status_message : "Start failed");
        return "200 OK";
    }
    const char *slash=strchr(command,'/');
    if (!slash) return control_failure(error,"404 Not Found","Unknown command");
    const char *value=slash+1;
    guint64 number;
    if (g_str_has_prefix(command,"program/")) {
        if (!control_number(value,G_MAXUINT16,&number))
            return control_failure(error,bad,"Expected a decimal service ID from 1 to 65535");
        const char *problem=switch_program(a,(guint16)number);
        return problem ? control_failure(error,conflict,problem) : "200 OK";
    }
    if (g_str_has_prefix(command,"teletext/")) {
        gboolean open_current=!strcmp(value,"on");
        int color=-1;
        if (g_str_has_prefix(value,"color/")) {
            color=find_choice(value+strlen("color/"),teletext_colors,G_N_ELEMENTS(teletext_colors));
            if (color<0) return control_failure(error,bad,"Expected red, green, yellow or blue");
        } else if (!open_current && (strlen(value)!=3 || !control_number(value,899,&number) || number<100))
            return control_failure(error,bad,"Expected on, off, color/{color} or a Teletext page number from 100 to 899");
        if (!a->running || a->standard==4 || !a->scatter_backend || !a->scatter_backend->information)
            return control_failure(error,conflict,"Teletext requires active DVB reception with transport stream information");
        TsInfoBackend *backend=a->scatter_backend->information;
        if (color>=0) {
            a->information.next_tick=0;
            ts_info_view_tick(&a->information,backend);
            if (!a->information.snapshot.color_pages[color])
                return control_failure(error,conflict,"This Teletext page has no link for that color");
            gtk_button_clicked(GTK_BUTTON(a->information.color_buttons[color]));
        } else if (!open_current) ts_info_backend_set_page(backend,(unsigned)number);
        a->information.next_tick=0;
        ts_info_view_tick(&a->information,backend);
        if (a->information.hdmi_page) {
            gtk_widget_hide(a->information.dialogs[1]);
            gtk_widget_show(a->information.hdmi_page);
        } else gtk_button_clicked(GTK_BUTTON(a->information.buttons[1]));
        return "200 OK";
    }
    if (g_str_has_prefix(command,"preset/")) {
        if (!control_number(value,PRESET_COUNT,&number)) return control_failure(error,bad,"Expected preset slot 1.." G_STRINGIFY(PRESET_COUNT));
        char group[16];g_snprintf(group,sizeof(group),"preset%u",(unsigned)number);
        if (!g_key_file_has_key(a->presets,group,"settings",NULL))
            return control_failure(error,"404 Not Found","Empty preset");
        gtk_button_clicked(GTK_BUTTON(a->preset_buttons[number-1]));
        if (a->pending_preset) return "202 Accepted";
        if (a->active_preset!=(int)number) return control_failure(error,conflict,"Preset could not be loaded");
    } else if (g_str_has_prefix(command,"frequency/")) {
        int channel=-1;
        if (!control_number(value,G_GINT64_CONSTANT(9007199254740991),&number)) {
            if (a->standard!=4)
                return control_failure(error,bad,"Expected a positive whole frequency in Hz");
            char *name=g_ascii_strup(value,-1);
            channel=dab_channel_index(name);
            g_free(name);
            if (channel<0)
                return control_failure(error,bad,"Expected a DAB channel such as 5A or a positive whole frequency in Hz");
            number=dab_channels[channel].hz;
        }
        if (a->source==SOURCE_MT_EXPRESS) {
            if (number<144000000 || number>2450000000LL || number%1000)
                return control_failure(error,bad,"MT Express requires 144–2450 MHz in whole kHz");
            if (!tune_frequency(a,number,FALSE)) return control_failure(error,conflict,a->status_message);
        } else if (a->source==SOURCE_RTL_DVBT) {
            if (a->running) return control_failure(error,conflict,"Stop the frontend before tuning");
            if (!rx_frequency_valid("rtlsdr",number) || number%1000)
                return control_failure(error,bad,"Expected an RTL-SDR receive frequency in whole kHz");
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),number/1000);
        } else if (knucker_source(a)) {
            if (a->running) return control_failure(error,conflict,"Stop the Knucker before tuning");
            if (number<KNUCKER_MIN_KHZ*1000 || number>KNUCKER_MAX_KHZ*1000 || number%1000)
                return control_failure(error,bad,knucker_frequency_range);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),number/1000);
        } else {
            if (!hardware_source(a) || (a->running && moon_enabled(a)))
                return control_failure(error,conflict,"Frequency control unavailable for the current input or tracking state");
            if (!tune_frequency(a,number,channel>=0)) return control_failure(error,conflict,a->status_message);
        }
    } else {
        if (a->source==SOURCE_MT_EXPRESS) return control_failure(error,conflict,"Set MT Express acquisition parameters in Input");
        if (a->running) return control_failure(error,conflict,"Stop the receiver before changing decoder settings");
        if (g_str_has_prefix(command,"mode/")) {
            char *name=g_ascii_strup(value,-1);
            int mode=find_choice(name,standards,G_N_ELEMENTS(standards));
            g_free(name);
            if (mode<0 || (terrestrial_ts_source(a) && mode!=2))
                return control_failure(error,bad,"Unsupported mode for this input");
            select_standard(a->standard_box,mode);
        } else if (g_str_has_prefix(command,"rate/")) {
            if (!control_number(value,100000000,&number) || a->standard>=3)
                return control_failure(error,bad,"Unsupported rate for this mode");
            int rate=(int)number;
            const int *rates=a->standard==2 ? terrestrial_rates : sat_rates;
            unsigned count=a->standard==2 ? G_N_ELEMENTS(terrestrial_rates) : G_N_ELEMENTS(sat_rates);
            gboolean valid=a->source==SOURCE_FILE;
            for (unsigned i=0;i<count;++i) if (rate==rates[i]) valid=TRUE;
            if (!(knucker_source(a) ? knucker_band_index(rate)>=0 : a->source==SOURCE_RTL_DVBT ? rtl_dvbt_bandwidth(rate) : valid))
                return control_failure(error,bad,"Unsupported rate for this input and mode");
            a->sr=rate;
            if (terrestrial_ts_source(a)) g_key_file_set_integer(a->config,sources[a->source],"bandwidth",rate);
            populate_rates(a);refresh_preview(a);
        } else if (g_str_has_prefix(command,"gpu-ldpc/")) {
            gboolean enable=!g_ascii_strcasecmp(value,"on");
            if (!enable && g_ascii_strcasecmp(value,"off"))
                return control_failure(error,bad,"Expected on or off");
            if (a->standard!=1 && a->standard!=3)
                return control_failure(error,conflict,"Select DVB-S2 or DVB-T2 to configure GPU LDPC");
            GtkWidget *toggle=a->standard==1 ? a->s2_gpu_box : a->t2_gpu_box;
            if (enable && a->standard==1) {
                char *backend=setting(a,"leandvb","backend");
                gboolean supported=!strcmp(backend,"embedded") && gtk_widget_get_sensitive(toggle);
                g_free(backend);
                if (!supported)
                    return control_failure(error,conflict,"DVB-S2 GPU LDPC requires the embedded soft-decision decoder on Linux");
            }
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle),enable);
        } else if (g_str_has_prefix(command,"constellation/")) {
            if (a->standard!=1)
                return control_failure(error,conflict,"Select DVB-S2 to configure the constellation");
            char *name=g_ascii_strup(value,-1);
            int index=find_choice(name,constellations,G_N_ELEMENTS(constellations));
            g_free(name);
            if (index<0) return control_failure(error,bad,"Expected QPSK or 8PSK");
            gtk_combo_box_set_active(GTK_COMBO_BOX(a->constellation_box),index);
        } else if (g_str_has_prefix(command,"gi/")) {
            if (a->standard!=2 || hardware_ts_source(a))
                return control_failure(error,conflict,"Guard interval requires software DVB-T");
            int gi=find_choice(value,guards,G_N_ELEMENTS(guards));
            if (gi<0) return control_failure(error,bad,"Expected 1/32, 1/16, 1/8 or auto");
            gtk_combo_box_set_active(GTK_COMBO_BOX(a->gi_box),gi);
        } else if (g_str_has_prefix(command,"fec/")) {
            gboolean automatic=terrestrial_ts_source(a) || a->standard>=3;
            int fec=automatic ? (!strcmp(value,"auto") ? 0 : -1) : find_choice(value,fecs,G_N_ELEMENTS(fecs));
            if (!valid_fec(a,fec)) return control_failure(error,bad,"Unsupported FEC for this mode and constellation");
            a->fec=fec;populate_fecs(a);refresh_preview(a);
        } else return control_failure(error,"404 Not Found","Unknown command");
    }
    presets_refresh(a);
    return "200 OK";
}

/* Main-context snapshot: no GTK access from network threads, no status files. */
static json_object *status_number(double value) {
    return isfinite(value) ? json_object_new_double(value) : NULL;
}
static json_object *status_counter(guint64 value) {
    if (value <= G_MAXINT64) return json_object_new_int64((gint64)value);
    /* Older json-c versions accept exact numeric text through double_s. */
    char decimal[21];
    g_snprintf(decimal, sizeof(decimal), "%" G_GUINT64_FORMAT, value);
    return json_object_new_double_s((double)value, decimal);
}
/* Times refer to receipt of this particular local monitor frame. */
static void add_measurement_time(json_object *object, App *a, gint64 stamp, gint64 received_us, double max_age_ms) {
    double age = stamp ? (g_get_monotonic_time()-stamp)/1000.0 : NAN;
    json_object_object_add(object,"age_ms",status_number(age));
    json_object_object_add(object,"received_unix_ms",status_number(stamp ? received_us/1000.0 : NAN));
    json_object_object_add(object,"fresh",json_object_new_boolean(
        a->running && !a->stopping && isfinite(age) && age < max_age_ms));
}

static char *network_constellation(gpointer data) {
    App *a = data;
    DecoderView *v = &a->decoder_view;
    json_object *root = json_object_new_object();
    json_object *points = json_object_new_array();
    gboolean supported=a->standard==STANDARD_DIGINICAM || a->source==SOURCE_MT_EXPRESS || (a->standard==2 && !terrestrial_ts_source(a));
    gint64 stamp = supported ? v->points_time : 0;
    json_object_object_add(root,"standard",json_object_new_string(standards[a->standard]));
    json_object_object_add(root,"supported",json_object_new_boolean(supported));
    json_object_object_add(root,"configured_frequency_hz",status_number(supported ? configured_channel_hz(a) : NAN));
    add_measurement_time(root,a,stamp,v->points_received_us,2000);
    for (unsigned i=0; stamp && i<v->points.count; ++i) {
        float re=v->points.iq[2*i], im=v->points.iq[2*i+1];
        if (!isfinite(re) || !isfinite(im)) continue;
        json_object *pair=json_object_new_array();
        json_object_array_add(pair,json_object_new_double(re));
        json_object_array_add(pair,json_object_new_double(im));
        json_object_array_add(points,pair);
    }
    if (a->standard==STANDARD_DIGINICAM && stamp)
        json_object_object_add(root,"point_type",json_object_new_string(
            v->points.type==DECODER_DX_SOFT_BITS ? "trellis_msb_lsb" : "iq"));
    json_object_object_add(root,"points",points);
    char *text=g_strdup(json_object_to_json_string_ext(root,JSON_C_TO_STRING_PLAIN));
    json_object_put(root);
    return text;
}

static char *network_status(gpointer data) {
    App *a=data;json_object *root=json_object_new_object();
    json_object_object_add(root,"dsmcc",dsmcc_messages_status(&a->messages));
#define STR(o,k,v) json_object_object_add(o,k,json_object_new_string(v))
#define NUM(o,k,v) json_object_object_add(o,k,status_number(v))
#define BOOL(o,k,v) json_object_object_add(o,k,json_object_new_boolean(v))
    NUM(root,"schema_version",1);NUM(root,"updated_unix_ms",g_get_real_time()/1000);
    json_object *build=json_object_new_object();
    STR(build,"version",LINRAD_APP_VERSION);STR(build,"id",LINRAD_BUILD_ID);
    STR(build,"git_commit",LINRAD_GIT_COMMIT);STR(build,"source_state",LINRAD_SOURCE_STATE);
    STR(build,"compiled",LINRAD_BUILD_DATE);
    STR(build,"compiled_timezone","compiler local time");
    json_object_object_add(root,"build",build);
#ifdef _WIN32
    STR(root,"platform","windows");
#else
    STR(root,"platform","linux");
#endif
    STR(root,"state",a->stopping ? "stopping" : a->exit_code ? "error" : a->running ? "running" : "stopped");
    BOOL(root,"running",a->running);NUM(root,"exit_code",a->exit_code);
    STR(root,"message",a->status_message ? a->status_message : "Ready");
    STR(root,"standard",standards[a->standard]);
    if (a->standard==STANDARD_AVM) STR(root,"submode",avm_profiles[a->avm_profile]);
    STR(root,"source",sources[a->source]);
    if (a->standard==STANDARD_DIGINICAM) {
        json_object *channels=json_object_new_array();
        json_object *channel=pzn_service_json(&a->pzn_info);
        double mer=pzn_fresh(a) && a->pzn_sync ? a->pzn_mer_db : NAN;
        NUM(channel,"mer_db",mer);
        BOOL(channel,"mer_infinite",mer==INFINITY);
        json_object_array_add(channels,channel);
        json_object_object_add(root,"diginicam",channels);
    }
    NUM(root,"rate",a->sr);
    if (a->config && !hardware_ts_source(a) && (a->standard==1 || a->standard==3))
        BOOL(root,"configured_gpu_ldpc",g_key_file_get_boolean(a->config,a->standard==1 ? "leandvb" : "dvbt2","gpu_ldpc",NULL));
    if (a->standard==1 && !hardware_ts_source(a)) STR(root,"configured_constellation",constellations[a->constellation]);
    if (a->source==SOURCE_MT_EXPRESS) {
        const char *code=(a->standard ? mt_s2_codes : mt_s1_codes)[mt_code_index(a)];
        char **parts=g_strsplit(code," ",2);
        STR(root,"configured_constellation",parts[1] ? parts[0] : a->standard ? "auto" : "QPSK");
        STR(root,"configured_fec",parts[1] ? parts[1] : "auto");
        g_strfreev(parts);
    } else if (a->source==SOURCE_RTL_DVBT) {
        const char *names[]={"configured_fft","configured_constellation","configured_fec","configured_gi"};
        for (guint i=0;i<G_N_ELEMENTS(names);i++) {
            char *value=setting(a,"rtl_dvbt",rtl_dvbt_options[i].key);
            STR(root,names[i],value); g_free(value);
        }
    } else STR(root,"configured_fec",a->standard>=3 || hardware_ts_source(a) ? "auto" : fecs[a->fec]);
    if (a->standard==2 && !hardware_ts_source(a)) STR(root,"configured_gi",guards[a->gi]);
    BOOL(root,"iq_recording",a->recording);
    BOOL(root,"iq_record_pending",a->record_pending);
    BOOL(root,"control_enabled",a->presets && g_key_file_get_boolean(a->config,"status","control",NULL));
    NUM(root,"hdmi_monitor",a->video_view.hdmi_monitor);
    STR(root,"hdmi_state",video_view_hdmi_state(&a->video_view));
    STR(root,"hdmi_osd",hdmi_menu_side(a));
    gboolean hdmi_text=a->information.hdmi_page && gtk_widget_get_visible(a->information.hdmi_page);
    BOOL(root,"tsscatterfix_enabled",use_scatter(a));
    STR(root,"wbfm_fmdetector",wbfm_fft_detector(a) ? "fm1" : "fm0");
    STR(root,"fmatv_fmdetector",a->fmatv_detector==2 ? "fm2" : a->fmatv_detector ? "fm1" : "fm0");
    NUM(root,"fmatv_framestack_fields",a->framestack_depth ?
        gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->framestack_depth)) : FMATV_STACK_DEFAULT);
    BOOL(root,"fmatv_framestack_enabled",a->framestack_box && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->framestack_box)));
    gboolean monitor_on=usb_receiver_running(a->usb_receiver);
    STR(root,"monitor_mode",monitor_on ? monitor_api_modes[usb_receiver_mode(a->usb_receiver)] : "off");
    BOOL(root,"monitor_fm_squelch_enabled",usb_receiver_fm_squelch(a->usb_receiver));
    BOOL(root,"monitor_speaker_muted",usb_receiver_muted(a->usb_receiver) || usb_receiver_tci_only(a->usb_receiver));
    BOOL(root,"network_info_visible",a->network_dialog!=NULL);
    BOOL(root,"eit_overlay_enabled",ts_info_view_eit_visible(&a->information));
    BOOL(root,"hdmi_teletext_visible",hdmi_text);
    BOOL(root,"teletext_visible",hdmi_text || (a->information.dialogs[1] && gtk_widget_get_visible(a->information.dialogs[1])));
    if (a->running && !a->stopping && a->standard!=4 && a->information.backend) {
        const TsInfoSnapshot *info=&a->information.snapshot;
        NUM(root,"teletext_page",info->page_number);
        BOOL(root,"teletext_page_received",info->page!=NULL);
        BOOL(root,"teletext_index_shortcuts",info->index_shortcuts);
        json_object *links=json_object_new_object();
        for (unsigned i=0;i<G_N_ELEMENTS(teletext_colors);++i)
            if (info->color_pages[i])
                json_object_object_add(links,teletext_colors[i],json_object_new_int(info->color_pages[i]));
        json_object_object_add(root,"teletext_color_links",links);
    }
    json_object *programs=json_object_new_array();
    guint16 playing=0;
    if (a->running && !a->stopping && a->standard!=4 && a->scatter_backend) {
        TsInfoSnapshot snapshot={0};
        ts_info_backend_snapshot(a->scatter_backend->information,&snapshot);
        for (unsigned i=0;i<snapshot.count;++i) {
            const TsInfoService *service=&snapshot.services[i];
            json_object *entry=json_object_new_object();
            json_object_object_add(entry,"id",json_object_new_int(service->id));
            STR(entry,"name",service->name);STR(entry,"provider",service->provider);
            json_object_array_add(programs,entry);
            if (a->video_view.active && a->video_view.local_display && service->id==a->video_view.program)
                playing=service->id;
        }
        ts_info_snapshot_clear(&snapshot);
    }
    json_object_object_add(root,"programs",programs);
    json_object_object_add(root,"selected_program",playing ? json_object_new_int(playing) : NULL);
    NUM(root,"active_preset",a->active_preset);
    json_object *slots=json_object_new_array();
    for (int i=1;a->presets && i<=PRESET_COUNT;++i) {
        char group[16];g_snprintf(group,sizeof(group),"preset%d",i);
        json_object *slot=json_object_new_object();
        char *label=preset_label(a,i);
        NUM(slot,"slot",i);STR(slot,"label",label);g_free(label);
        BOOL(slot,"saved",g_key_file_has_key(a->presets,group,"settings",NULL));
        json_object_array_add(slots,slot);
    }
    json_object_object_add(root,"presets",slots);
    gint64 stamp=a->standard==4 ? a->dab.snapshot_time : a->decoder_view.status_time;
    FmatvFieldInfo fm_info={0};
    if (a->standard==STANDARD_FMATV) {
        VideoView *v=&a->video_view;
        g_mutex_lock(&v->mutex);
        stamp=v->ready && v->analog ? v->frame_time : 0;
        fm_info=v->analog_info;
        g_mutex_unlock(&v->mutex);
    }
    double age=stamp ? (g_get_monotonic_time()-stamp)/1000.0 : NAN;
    NUM(root,"telemetry_age_ms",age);
    BOOL(root,"telemetry_fresh",a->running && !a->stopping && isfinite(age) && age<(a->standard==STANDARD_FMATV ? 500 : 2000));
    NUM(root,"configured_frequency_hz",configured_channel_hz(a));
    if (a->config && shift_section(a)) {
        double center=g_key_file_has_key(a->config,sources[a->source],"frequency",NULL) ? moon_center(a) : NAN;
        double shift=receiver_offset(a);
        NUM(root,"iq_center_hz",center);
        NUM(root,"tune_shift_hz",shift);
        NUM(root,"demod_frequency_hz",center+shift);
    }
    if (a->config && moon_enabled(a) && a->running && a->moon_report_time) {
        json_object *m=json_object_new_object();
        NUM(m,"sample_utc",a->moon_sample_utc);
        NUM(m,"echo_rf_hz",moon_center(a)+a->moon_applied_offset);
        NUM(m,"predicted_doppler_hz",moon_center(a)+a->moon_applied_offset-configured_channel_hz(a));
        NUM(m,"mixer_hz",-a->moon_applied_offset);
        json_object_object_add(root,"moon",m);
    }
    if (a->source == SOURCE_RTLSDR && a->config) {
        json_object *tuning = json_object_new_object();
        double set_hz = g_key_file_has_key(a->config,"rtlsdr","frequency",NULL)
            ? g_key_file_get_double(a->config,"rtlsdr","frequency",NULL) : NAN;
        double lo = g_key_file_get_double(a->config,"rtlsdr","lo_offset",NULL);
        double offset = receiver_offset(a);
        double readback = a->running && !a->stopping && a->rtlsdr_readback_hz > 0
            ? a->rtlsdr_readback_hz : NAN;
        NUM(tuning,"sdr_set_hz",set_hz);
        NUM(tuning,"sdr_readback_hz",readback);
        NUM(tuning,"lo_offset_hz",lo);
        NUM(tuning,"receiver_offset_hz",offset);
        NUM(tuning,"rf_frequency_hz",readback + lo + offset);
        json_object_object_add(root,"tuning",tuning);
    }
    if (a->standard==2 && !terrestrial_ts_source(a)) {
        json_object *window=NULL;
        if (a->decoder_view.health_time) {
            const DecoderDvbtHealth *h=&a->decoder_view.health;
            window=json_object_new_object();
            add_measurement_time(window,a,a->decoder_view.health_time,a->decoder_view.health_received_us,10000);
            NUM(window,"window_seconds",h->window_seconds);
            NUM(window,"chunks",h->chunks);
            NUM(window,"pilot_lock_min",h->chunks ? h->pilot_min : NAN);
            NUM(window,"pilot_lock_avg",h->chunks ? h->pilot_avg : NAN);
            NUM(window,"snr_db_min",h->chunks ? h->snr_min : NAN);
            NUM(window,"snr_db_avg",h->chunks ? h->snr_avg : NAN);
            NUM(window,"symbols",h->symbols);
            NUM(window,"weak_pilot_symbols",h->weak_pilot_symbols);
            NUM(window,"phase_repairs",h->phase_repairs);
            NUM(window,"frontend_discontinuities",h->frontend_discontinuities);
            NUM(window,"low_pilot_drops",h->low_pilot_drops);
            NUM(window,"fifo_drop_symbols",h->fifo_drop_symbols);
            NUM(window,"rs_corrected",h->rs_corrected);
            NUM(window,"cc_errors",h->cc_errors);
            NUM(window,"transport_errors",h->transport_errors);
            NUM(window,"sync_bad",h->sync_bad);
            json_object_object_add(window,"outer_state",strcmp(h->outer_state,"-") ? json_object_new_string(h->outer_state) : NULL);
            json_object_object_add(window,"outer_acquire_pending",strcmp(h->outer_state,"-") ? status_counter(h->outer_acquire_pending) : NULL);
            json_object_object_add(window,"iq_dropped_samples_total",status_counter(h->iq_dropped_samples_total));
            json_object_object_add(window,"iq_producer_waits_total",status_counter(h->iq_producer_waits_total));
            NUM(window,"rs_uncorrectable",h->rs_uncorrectable);
            NUM(window,"written_packets",h->written_packets);
        }
        json_object_object_add(root,"dvbt_health",window);
    }
    json_object *sdr=NULL;
    if (a->sdr_status_time) {
        sdr=json_object_new_object();SdrRxStatus *s=&a->sdr_status;
        double sdr_age=(g_get_monotonic_time()-a->sdr_status_time)/1000.0;
        NUM(sdr,"telemetry_age_ms",sdr_age);
        BOOL(sdr,"telemetry_fresh",a->running && !a->stopping && sdr_age<3000);
        STR(sdr,"driver","uhd");NUM(sdr,"sample_rate",s->rate);
#define COUNT(k,v) json_object_object_add(sdr,k,status_counter(v))
        COUNT("recv_calls",s->calls);COUNT("received_samples",s->samples);
        COUNT("hardware_overflows",s->overflows);COUNT("recv_timeouts",s->timeouts);
        COUNT("output_dropped_samples",s->output_dropped);
        COUNT("service_gaps_over_5ms",s->gaps_over_5ms);
        COUNT("spectrum_snapshots_dropped",s->spectrum_dropped);
#undef COUNT
        BOOL(sdr,"spectrum_async",s->spectrum_async);
        NUM(sdr,"interval_ms",s->interval_ms);NUM(sdr,"recv_mean_ms",s->recv_mean_ms);
        NUM(sdr,"recv_max_ms",s->recv_max_ms);NUM(sdr,"service_gap_max_ms",s->gap_max_ms);
        NUM(sdr,"call_interval_max_ms",s->call_interval_max_ms);
        NUM(sdr,"overflow_service_gap_max_ms",s->overflow_gap_max_ms);
        NUM(sdr,"monitor_max_ms",s->monitor_max_ms);NUM(sdr,"output_push_max_ms",s->output_max_ms);
    }
    json_object_object_add(root,"sdr",sdr);
    if (a->standard==STANDARD_FMATV) {
        json_object *d=json_object_new_object();
        gboolean fresh=a->running && !a->stopping && stamp && age<500;
        STR(d,"audio_source",fmatv_audio_names[a->fmatv_audio]);
        NUM(d,"rf_snr_db",fresh ? fm_info.rf_snr_db : NAN);
        NUM(d,"video_snr_db",fresh ? fm_info.snr_db : NAN);
        NUM(d,"lf_deviation_hz",fresh ? fm_info.lf_deviation_hz : NAN);
        NUM(d,"nicam_valid_percent",fresh ? fm_info.nicam_valid_percent : NAN);
        BOOL(d,"nicam_enabled",fresh && (fm_info.enabled&FMATV_NICAM));
        BOOL(d,"nicam_locked",fresh && (fm_info.detected&FMATV_NICAM));
        json_object_object_add(root,"decoder",d);
    } else if (a->standard==4) json_object_object_add(root,"dab",json_object_get(a->dab.snapshot));
    else {
        json_object *d=NULL;
        if (stamp) {
            d=json_object_new_object();DecoderStatus *v=&a->decoder_view.status;
            NUM(d,"locks",v->locks);NUM(d,"lock_valid",v->lock_valid);
            NUM(d,"snr_db",v->snr_db);NUM(d,"mer_db",a->standard==2 ? NAN : v->mer_db);NUM(d,"cfo_hz",v->cfo_hz);
            if (a->standard<2) NUM(d,"d_margin_db",a->running && !a->stopping && age<2000 && v->satellite==(unsigned)a->standard+1 ? decoder_margin_db(v) : NAN);
            if (a->standard==2) {
                NUM(d,"pilot_lock",v->pilot_lock);
                NUM(d,"d_margin_db",a->running && !a->stopping && age<2000 && !hardware_ts_source(a) && !v->satellite ? decoder_margin_db(v) : NAN);
            }
            NUM(d,"rms_dbfs",v->rms_dbfs);NUM(d,"peak_dbfs",v->peak_dbfs);
            NUM(d,"packets",v->packets);NUM(d,"written_packets",v->written_packets);
            if (hardware_ts_source(a)) {
                if (a->source==SOURCE_MT_EXPRESS && a->decoder_view.mt_valid) {
                    NUM(d,"lna_gain_estimate_db",a->decoder_view.mt_lna_gain_db);
                    NUM(d,"rf_input_estimate_dbm",a->decoder_view.mt_rf_input_dbm);
                    NUM(d,"agc1_raw",a->decoder_view.mt_agc1);
                    NUM(d,"agc2_raw",a->decoder_view.mt_agc2);
                    if (a->decoder_view.mt_bch_flag>=0) BOOL(d,"bch_error_flag",a->decoder_view.mt_bch_flag);
                }
                if (a->source==SOURCE_RTL_DVBT) {
                    json_object_object_add(d,"dvr_overflows",status_counter(a->rtl_dvr_overflows));
                    NUM(d,"ts_bitrate_bps",a->decoder_view.rtl_ts_bps);
                    NUM(d,"cc_errors",v->cc_errors);
                }
                if (knucker_source(a) && !a->batc_receiver) json_object_object_add(d,"sync_discarded_bytes",status_counter(a->knucker_sync_bytes));
            } else {
                NUM(d,"rs_ok",v->rs_ok);NUM(d,"rs_uncorrectable",v->rs_uncorrectable);NUM(d,"cc_errors",v->cc_errors);
                NUM(d,"fec_good",v->fec_good);NUM(d,"fec_bad",v->fec_bad);
                json_object_object_add(d,"input_dropped",status_counter(v->input_dropped));
                json_object_object_add(d,"fec_frames_dropped",status_counter(v->fec_frames_dropped));
            }
            BOOL(d,"buffer_valid",v->buffer_valid);
            if (v->buffer_valid) NUM(d,"buffer_percent",v->buffer_percent);
            STR(d,"service",v->service);STR(d,"provider",v->provider);
            STR(d,"modulation",v->modulation);STR(d,"fec",v->fec);STR(d,"guard",v->guard);
            NUM(d,"plp_id",v->plp_id);
            if (a->standard==3) {
                BOOL(d,"ldpc_gpu_requested",v->ldpc_gpu_requested);
                STR(d,"ldpc_backend",v->ldpc_backend==2 ? "gpu" : v->ldpc_backend==1 ? "cpu" : "waiting");
                json_object_object_add(d,"ldpc_gpu_frames",status_counter(v->ldpc_gpu_frames));
                json_object_object_add(d,"ldpc_cpu_frames",status_counter(v->ldpc_cpu_frames));
            }
        }
        json_object_object_add(root,"decoder",d);
    }
    json_object *bond=json_object_new_object();
    BOOL(bond,"detected",a->bond_detected && a->running);BOOL(bond,"active",a->bond_active && a->running);
    BOOL(bond,"pair_verified",a->bond_pair && a->running);NUM(bond,"partner_offset_hz",a->bond_peer_offset);
    if (a->bond_json) {
        json_object *detail=json_tokener_parse(a->bond_json);
        if (detail) json_object_object_add(bond,"merger",detail);
    }
    json_object_object_add(root,"bonding",bond);
    json_object *stages=json_object_new_array();
    for (int i=0;i<a->stage_count;++i) {
        json_object *stage=json_object_new_object();NUM(stage,"index",i);BOOL(stage,"running",a->stages[i].pid!=0);
        json_object_array_add(stages,stage);
    }
    json_object_object_add(root,"stages",stages);
    STR(root,"recent_log",a->status_log ? a->status_log->str : "");
    char *result=g_strdup(json_object_to_json_string_ext(root,JSON_C_TO_STRING_PLAIN));json_object_put(root);
#undef STR
#undef NUM
#undef BOOL
    return result;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    argv=g_win32_get_command_line();
#endif
    if (argc>1 && (!strcmp(argv[1],"--decoder-worker=nicam") || !strcmp(argv[1],"--decoder-worker=diginicam"))) return nicam_worker(argc-1,argv+1);
    if (argc>1 && (!strcmp(argv[1],"--decoder-worker=wbfm") || !strcmp(argv[1],"--decoder-worker=wbfm-oirt"))) return wbfm_worker(argc-1,argv+1);
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=amatv")) return amatv_worker(argc-1,argv+1);
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=fmatv")) return fmatv_worker(argc-1,argv+1);
    if (argc > 1 && !strcmp(argv[1], "--srt-worker"))
        return srt_output_main(argc-1, argv+1);
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=leansdr"))
        return leansdr_backend_main(argc-1,argv+1);
    if (argc > 1 && !strcmp(argv[1], "--decoder-worker=bonding"))
        return dvbt_bonding_main(argc-1,argv+1);
    if (argc > 1 && !strcmp(argv[1], "--decoder-worker=dvbt"))
        return dvbt_backend_main(argc-1, argv+1);
    if (argc > 1 && !strcmp(argv[1], "--decoder-worker=dvbt2"))
        return dvbt2_backend_main(argc-1, argv+1);
    App a = {.standard = 0, .sr = 125000, .tune_fd = -1};
    char *source = NULL, *constellation = NULL, *renderer = NULL, *srt_url = NULL, *rtlsdr_serial = NULL;
    char *udp_destination = NULL;
    char *avm_submode=NULL;
    char *config = NULL, *standard = NULL, *fec = NULL, *gi = NULL, *iq_file = NULL;
    gboolean start_usb = FALSE;
    gboolean print = FALSE, run = FALSE, scatter = FALSE, no_scatter = FALSE, version = FALSE;
    int sr = -1, plp = -2, status_port=-1;
    char *status_bind=NULL;
    a.decoder_view.fd=-1;
    GOptionEntry entries[] = {
        {"version",0,0,G_OPTION_ARG_NONE,&version,"Show application version and build identity",NULL},
        {"status-port",0,0,G_OPTION_ARG_INT,&status_port,"Enable HTTP status endpoint on this TCP port (0 disables)","PORT"},
        {"status-bind",0,0,G_OPTION_ARG_STRING,&status_bind,"HTTP status listen address (default 127.0.0.1)","IP"},
        {"renderer",0,0,G_OPTION_ARG_STRING,&renderer,"embedded, udp, srt, cvlc, vlc, ffplay, custom or mpegts","OUTPUT"},
        {"udp-output",0,0,G_OPTION_ARG_STRING,&udp_destination,"Send MPEG-TS over UDP","IPv4:PORT"},
        {"srt-output",0,0,G_OPTION_ARG_STRING,&srt_url,"Select gated 1920x1080 H.264/AAC SRT caller output","URL"},
        {"rtlsdr-fallback-serial",0,0,G_OPTION_ARG_STRING,&a.rtlsdr_fallback,"Backup for --rtlsdr-serial at headless IQ startup","SERIAL"},
        {"rtlsdr-serial",0,0,G_OPTION_ARG_STRING,&rtlsdr_serial,"Select RTL-SDR by USB serial number (IQ by default, or --source rtl_dvbt)","SERIAL"},
        {"usb",0,0,G_OPTION_ARG_NONE,&start_usb,"Enable the USB audio and TCI monitor when the window opens",NULL},
        {"iq-file",0,0,G_OPTION_ARG_FILENAME,&iq_file,"Play an IQ file in real time (with JSON metadata)","FILE"},
        {"constellation", 0, 0, G_OPTION_ARG_STRING, &constellation, "DVB-S2: QPSK or 8PSK", "MODULATION"},
        {"source", 0, 0, G_OPTION_ARG_STRING, &source, "linrad, hackrf, b210, sdriq, afedri, rtlsdr, fcdpp, lime, rsp1a, rsp1b, rsp2, airspyhf, airspyr2, pluto, file"
#ifdef HAVE_KNUCKER
          ", knucker"
#endif
#ifdef HAVE_MT_EXPRESS
          ", mt_express"
#endif
#ifdef HAVE_RTL_DVBT
          ", rtl_dvbt"
#endif
          , "SOURCE"},
        {"config", 'c', 0, G_OPTION_ARG_FILENAME, &config, "Custom configuration file", "FILE"},
        {"standard", 0, 0, G_OPTION_ARG_STRING, &standard, "AVM, DVB-S, DVB-S2, DVB-T, DVB-T2, AM-ATV, FM-ATV, DAB, WBFM-CCIR, WBFM-OIRT, NICAM-728 or digiNICAM", "MODE"},
        {"sr", 0, 0, G_OPTION_ARG_INT, &sr, "Symbol rate (25000, 30000, 33000, 35000, 66000, 125000, 250000, 333000, 500000, 1000000, 1500000, 2000000, 4000000, 5000000; DVB-T BW: 35000, 40000, 150000, 250000, 333000, 500000, 1000000, 2000000; DVB-T2 BW: 8000000)", "RATE"},
        {"avm-submode",0,0,G_OPTION_ARG_STRING,&avm_submode,"AVM profile (VU80, VU160, VU250, SH10, SH20, SH40, SH10-8PSK, SH20-8PSK, SH40-8PSK)","PROFILE"},
        {"plp", 0, 0, G_OPTION_ARG_INT, &plp, "DVB-T2 PLP ID (-1 = automatic, 0..255 = explicit)", "ID"},
        {"fec", 0, 0, G_OPTION_ARG_STRING, &fec, "FEC supported by the standard/constellation (e.g. 3/4)", "FEC"},
        {"gi", 0, 0, G_OPTION_ARG_STRING, &gi, "DVB-T: 1/32, 1/16, 1/8 or auto", "GI"},
        {"no-scatterfix", 0, 0, G_OPTION_ARG_NONE, &no_scatter, "Disable the saved ScatterFix setting", NULL},
        {"scatterfix", 0, 0, G_OPTION_ARG_NONE, &scatter, "Enable ScatterFix", NULL},
        {"print-pipeline", 0, 0, G_OPTION_ARG_NONE, &print, "Show the pipeline without starting processes", NULL},
        {"run", 0, 0, G_OPTION_ARG_NONE, &run, "Run without a GUI; stop with Ctrl+C", NULL},
        {"headless", 0, 0, G_OPTION_ARG_NONE, &run, "Alias for --run (no display required)", NULL}, {NULL}
    };
    GOptionContext *context = g_option_context_new("- Linrad DVB receiver with embedded DVB-S/S2/T/T2 decoders");
    g_option_context_set_description(context,
        "DVB-S2 LDPC method, worker count and latency are configured in Mode or [leandvb] in the INI file.\n"
        "Direct decoder help (IQ on stdin, TS on stdout):\n"
        "  linrad_dvb --decoder-worker=leansdr --help\n"
        "  linrad_dvb --decoder-worker=dvbt --help\n"
        "  linrad_dvb --decoder-worker=dvbt2 --help\n"
        "Bundled LDPC helper: ldpc_tool --help / --version");
    g_option_context_add_main_entries(context, entries, NULL);
    GError *error = NULL;
#ifdef _WIN32
    if (!g_option_context_parse_strv(context, &argv, &error)) fatal("%s", error->message);
    argc=(int)g_strv_length(argv);
#else
    if (!g_option_context_parse(context, &argc, &argv, &error)) fatal("%s", error->message);
#endif
    if (argc != 1 || (print && run)) fatal("Invalid arguments; see --help");
    if (version) { fputs(LINRAD_VERSION_TEXT,stdout);g_option_context_free(context);return 0; }
    if (!config) {
        char *exe = g_file_read_link("/proc/self/exe", &error);
        if (!exe) fatal("Cannot determine the program directory: %s", error->message);
        char *dir = g_path_get_dirname(exe);
#ifdef _WIN32
        config = g_build_filename(dir, "linrad-dvb.ini", NULL);
        /* Updates ship only the example, preserving the user's active INI.
         * Copy without overwrite: another simultaneous first start is safe. */
        if (!g_file_test(config, G_FILE_TEST_EXISTS)) {
            char *example = g_build_filename(dir, "linrad-dvb.example.ini", NULL);
            GFile *from = g_file_new_for_path(example), *to = g_file_new_for_path(config);
            if (!g_file_copy(from, to, G_FILE_COPY_NONE, NULL, NULL, NULL, &error) &&
                !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_EXISTS))
                fatal("Cannot create %s: %s", config, error->message);
            g_clear_error(&error);
            g_object_unref(from); g_object_unref(to); g_free(example);
        }
#else
        config = g_build_filename(dir, "..", "linrad-dvb.ini", NULL);
#endif
        g_free(exe); g_free(dir);
    }
    a.config_path = g_canonicalize_filename(config, NULL); a.directory = g_path_get_dirname(a.config_path);
    a.config = g_key_file_new();
    if (!g_key_file_load_from_file(a.config, a.config_path, G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS, &error)) fatal("%s: %s", a.config_path, error->message);
    source_defaults(&a);
    load_session(&a);
    if (udp_destination) {
        if (srt_url || (renderer && strcmp(renderer,"udp")))
            fatal("--udp-output conflicts with other output selections");
        char *port = strchr(udp_destination, ':');
        if (!port || port == udp_destination || !port[1] || strspn(port+1,"0123456789") != strlen(port+1))
            fatal("--udp-output requires IPv4:PORT");
        *port++ = '\0';
        g_key_file_set_string(a.config, "renderer", "udp_host", udp_destination);
        g_key_file_set_string(a.config, "renderer", "udp_port", port);
        g_free(udp_destination);
        if (!renderer) renderer = g_strdup("udp");
    }
    if (srt_url && renderer && strcmp(renderer, "srt")) fatal("--srt-output conflicts with --renderer %s", renderer);
    if (renderer) {
        a.renderer = choice(renderer, renderers, G_N_ELEMENTS(renderers), "renderer");
        g_key_file_set_string(a.config, "session", "renderer", renderer);
        g_free(renderer);
    }
    if (srt_url) {
        a.renderer = RENDER_SRT;
        g_key_file_set_string(a.config, "session", "renderer", "srt");
        g_key_file_set_string(a.config, "srt", "url", srt_url);
        g_free(srt_url);
    }
    if (source) a.source = choice(source, sources, G_N_ELEMENTS(sources), "input");
    if (a.source==SOURCE_MT_EXPRESS) {
        if (standard && strcmp(standard,"DVB-S") && strcmp(standard,"DVB-S2"))
            fatal("MT Express supports DVB-S and DVB-S2");
        mt_load_mode(&a);
        if (standard) {
            a.standard=!strcmp(standard,"DVB-S2");
            g_key_file_set_integer(a.config,"mt_express","standard",a.standard+1);
        }
        if (sr!=-1) g_key_file_set_integer(a.config,"mt_express","symbol_rate",sr);
        if (fec || constellation) {
            int index=0;
            if (!fec) fatal("Specify --fec with --constellation for MT Express");
            if (strcmp(fec,"auto")) {
                char *name=g_strdup_printf("%s %s",constellation ? constellation : "QPSK",fec);
                index=choice(name,a.standard ? mt_s2_codes : mt_s1_codes,a.standard ? G_N_ELEMENTS(mt_s2_codes) : G_N_ELEMENTS(mt_s1_codes),"MT Express MODCOD");
                g_free(name);
            }
            g_key_file_set_integer(a.config,"mt_express",a.standard ? "s2_modcod" : "s1_rate",index);
            g_clear_pointer(&fec,g_free); g_clear_pointer(&constellation,g_free);
        }
    }
    if (terrestrial_ts_source(&a)) {
        if (standard && strcmp(standard,"DVB-T")) fatal("This hardware input supports DVB-T only");
        a.standard=2; a.constellation=0; a.fec=0; a.gi=3;
        a.sr=g_key_file_get_integer(a.config,sources[a.source],"bandwidth",NULL);
    }
    if (a.rtlsdr_fallback) {
        if ((!run && !print) || !rtlsdr_serial || (source && a.source != SOURCE_RTLSDR))
            fatal("--rtlsdr-fallback-serial requires --headless or --print-pipeline and --rtlsdr-serial with RTL-SDR IQ input");
        validate_rtlsdr_serial(a.rtlsdr_fallback);
        if (!strcmp(rtlsdr_serial,a.rtlsdr_fallback)) fatal("Choose two different RTL-SDR serials");
    }
    if (rtlsdr_serial) {
        if (iq_file || (source && a.source != SOURCE_RTLSDR && a.source != SOURCE_RTL_DVBT)) fatal("--rtlsdr-serial requires RTL-SDR input");
        if (source && a.source==SOURCE_RTL_DVBT) {
            char *selector=g_strconcat("serial:",rtlsdr_serial,NULL);
            g_key_file_set_string(a.config,"rtl_dvbt","device",selector);
            g_free(selector);
        } else select_rtlsdr_serial(&a, rtlsdr_serial);
        g_free(rtlsdr_serial);
    }
    if (iq_file && !select_iq_file(&a,iq_file,&error)) fatal("%s",error->message);
    if (standard) {
        int selected = choice(standard, standards, G_N_ELEMENTS(standards), "standard");
        if (selected != a.standard) {
            a.standard = selected; a.constellation = 0; a.fec = 0;
            fmatv_input_defaults(&a);
            a.sr = a.standard == 4 ? 1536000 : a.standard == 3 ? 8000000 : a.standard == 2 ? 150000 : 125000;
        }
    }
    if (avm_submode) {
        if (a.standard!=STANDARD_AVM) fatal("--avm-submode requires AVM");
        a.avm_profile=choice(avm_submode,avm_profiles,G_N_ELEMENTS(avm_profiles),"AVM submode");
        g_key_file_set_string(a.config,"avm","submode",avm_profiles[a.avm_profile]);
        g_free(avm_submode);
    }
    if (constellation) {
        a.constellation = choice(constellation, constellations, 2, "constellation");
        if (!fec && !valid_fec(&a, a.fec)) a.fec = a.constellation ? 1 : 0;
    }
    g_free(constellation);
    if (a.constellation && a.standard != 1) fatal("8PSK requires DVB-S2");
    if (a.standard >= 3 || terrestrial_ts_source(&a)) {
        if ((fec && strcmp(fec,"auto")) || (gi && strcmp(gi,"auto")))
            fatal("This mode detects FEC and guard interval automatically; use auto");
        a.fec = 0; a.gi = 3;
    } else if (fec) a.fec = choice(fec, fecs, G_N_ELEMENTS(fecs), "FEC");
    if (plp != -2) {
        if (a.standard != 3 || plp < -1 || plp > 255) fatal("--plp requires DVB-T2 and a value from -1 to 255");
        g_key_file_set_integer(a.config,"dvbt2","plp",plp);
    }
    if (!valid_fec(&a, a.fec)) fatal("Invalid FEC for the selected standard/constellation");
    if (gi) a.gi = choice(gi, guards, 4, "guard interval");
    if (sr != -1) a.sr = sr;
    const int *rates = a.standard == 4 ? dab_rates : a.standard == 3 ? t2_rates : a.standard == 2 ? terrestrial_rates : sat_rates;
    gboolean valid = FALSE;
    for (int i = 0; i < (a.standard >= 3 ? 1 : a.standard == 2 ? (int)G_N_ELEMENTS(terrestrial_rates) : (int)G_N_ELEMENTS(sat_rates)); ++i)
        if (a.sr == rates[i]) valid = TRUE;
    if (a.standard==STANDARD_AVM || direct_audio(&a)) a.sr=channel_bandwidth(&a);
    if (!valid && a.standard!=STANDARD_AVM && !direct_audio(&a) && !analog_tv(&a) && !hardware_ts_source(&a) && !(a.standard < 3 && a.source==SOURCE_FILE && a.sr>0 && a.sr<=100000000)) fatal("Invalid SR %d for %s", a.sr, standards[a.standard]);
    if (terrestrial_ts_source(&a)) g_key_file_set_integer(a.config,sources[a.source],"bandwidth",a.sr);
    if (scatter && no_scatter) fatal("Choose either --scatterfix or --no-scatterfix");
    if (scatter) a.scatter = TRUE;
    if (no_scatter) a.scatter = FALSE;
    if (a.standard==4 && hardware_source(&a)) {
        store_dab_tuning(&a);
    }
    if (a.standard!=4 && converter_ranges_active(&a)) store_converter_tuning(&a,moon_center(&a));
    a.headless = run;
    g_free(source); g_free(iq_file);
    const char *offset_problem=pipeline_problem(&a);
    if ((print || run) && offset_problem) fatal("%s",offset_problem);
    if (!offset_problem) build_pipeline(&a);
    if (print) { char *text = describe(&a); puts(text); g_free(text); }
    else {
        if (status_port < -1 || status_port > 65535) fatal("Invalid status port (0..65535)");
        if (status_port==-1) status_port=g_key_file_get_boolean(a.config,"status","enabled",NULL)
            ? integer_setting(&a,"status","port",1,65535) : 0;
        if (!status_bind) status_bind=g_key_file_get_string(a.config,"status","bind",NULL);
        if (!status_bind) status_bind=g_strdup("127.0.0.1");
        if (status_port) {
            a.status_http=status_http_start(status_bind,status_port,network_status,network_constellation,network_pzn_logo,run ? NULL : network_control,configured_tci_port,&a.messages,&a,&error);
            if (!a.status_http) fatal("Cannot start status endpoint: %s",error->message);
            fprintf(stderr,"[status] HTTP listening on %s port %d (/status)\n",status_bind,status_port);
        }
        g_key_file_set_boolean(a.config,"status","enabled",a.status_http!=NULL);
        g_key_file_set_string(a.config,"status","bind",status_bind);
        if (status_port) g_key_file_set_integer(a.config,"status","port",status_port);
        signal(SIGPIPE, SIG_IGN);
        guint sigint = g_unix_signal_add(SIGINT, exit_signal, &a), sigterm = g_unix_signal_add(SIGTERM, exit_signal, &a);
        if (run) {
            video_view_init(&a.video_view);
            a.loop = g_main_loop_new(NULL, FALSE); start_pipeline(&a);
            guint output_timer = g_timeout_add(100, decoder_tick, &a);
            if (a.running) g_main_loop_run(a.loop);
            g_source_remove(output_timer);
            g_main_loop_unref(a.loop);
            video_view_destroy(&a.video_view);
        } else gui(&a, start_usb);
        g_source_remove(sigint); g_source_remove(sigterm);
    }
    status_http_stop(a.status_http);a.status_http=NULL;
    g_free(status_bind);g_free(a.status_message);
    if (a.status_log) g_string_free(a.status_log,TRUE);
    if (a.dab.directory) dab_view_destroy(&a.dab);
    clear_stages(&a); g_key_file_unref(a.config); g_free(a.config_path); g_free(a.directory);
    g_free(config); g_free(standard); g_free(fec); g_free(gi); g_option_context_free(context);
    dsmcc_messages_clear(&a.messages);
    g_free(a.rtlsdr_fallback);
    return a.exit_code;
}
