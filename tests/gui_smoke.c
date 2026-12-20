/* Exercise actual GTK controls and pipeline callbacks on a headless display. */
#define main application_main
#include "../src/linrad_dvb.c"
#undef main
#include "sdr_status_endpoint_test.h"
#include "../src/tune_control.h"
#include "../src/decoder_margin.h"

static void exercise_status_endpoint(App *a) {
    gtk_button_clicked(GTK_BUTTON(a->status_endpoint_item));
    g_assert_true(gtk_widget_get_visible(a->status_endpoint_dialog));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled)));
    gboolean running=a->running;
    gtk_entry_set_text(GTK_ENTRY(a->status_endpoint_bind),"invalid-address");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled),TRUE);
    g_assert_null(a->status_http);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled)));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->status_endpoint_message)),"Cannot start"));
    GSocketListener *occupied=g_socket_listener_new();
    guint16 port=g_socket_listener_add_any_inet_port(occupied,NULL,NULL);g_assert_cmpuint(port,>,0);
    gtk_entry_set_text(GTK_ENTRY(a->status_endpoint_bind),"127.0.0.1");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->status_endpoint_port),port);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled),TRUE);
    g_assert_null(a->status_http);
    g_assert_false(g_key_file_get_boolean(a->config,"status","enabled",NULL));
    g_socket_listener_close(occupied);g_object_unref(occupied);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled),TRUE);
    g_assert_nonnull(a->status_http);g_assert_cmpuint(status_http_port(a->status_http),==,port);
    g_assert_true(g_key_file_get_boolean(a->config,"status","enabled",NULL));
    g_assert_false(gtk_widget_get_sensitive(a->status_endpoint_port));
    gtk_dialog_response(GTK_DIALOG(a->status_endpoint_dialog),GTK_RESPONSE_CLOSE);
    gtk_button_clicked(GTK_BUTTON(a->status_endpoint_item));
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled)));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->status_endpoint_enabled),FALSE);
    g_assert_null(a->status_http);
    g_assert_false(g_key_file_get_boolean(a->config,"status","enabled",NULL));
    g_assert_true(gtk_widget_get_sensitive(a->status_endpoint_port));
    g_assert_cmpint(a->running,==,running);
    gtk_dialog_response(GTK_DIALOG(a->status_endpoint_dialog),GTK_RESPONSE_CLOSE);
}

static void exercise_signal_meter(App *a) {
    IQMonitorFrame frame={.magic=IQ_MONITOR_MAGIC,.rate=204800};
    for (int i=0; i<IQ_MONITOR_BINS; ++i) frame.power[i]=-120;
    /* Flat PSD integrates to bandwidth, including fractional edge bins. */
    g_assert_cmpfloat_with_epsilon(signal_meter_power(&frame,FALSE,0,0),204800e-12,1e-15);
    g_assert_cmpfloat_with_epsilon(signal_meter_power(&frame,TRUE,12345,2137),12345e-12,1e-15);
    g_assert_cmpfloat_with_epsilon(signal_meter_power(&frame,TRUE,204800,0),204800e-12,1e-15);
    g_assert_cmpfloat_with_epsilon(signal_meter_power(&frame,TRUE,1000,102400),500e-12,1e-15);
    g_assert_true(isnan(signal_meter_power(&frame,TRUE,100,300000)));
    g_assert_true(isnan(signal_meter_power(&frame,TRUE,NAN,0)));
    /* A 0.25 full-scale tone in a 100 Hz bin must read -12.0412 dBFS. */
    frame.power[1124]=10*log10(.0625/100);
    g_assert_cmpfloat_with_epsilon(10*log10(signal_meter_power(&frame,FALSE,0,0)),20*log10(.25),.0001);
    g_assert_cmpfloat_with_epsilon(10*log10(signal_meter_power(&frame,TRUE,2000,10000)),20*log10(.25),.0001);
    g_assert_cmpfloat_with_epsilon(signal_meter_power(&frame,TRUE,2000,-10000),2000e-12,1e-15);
    frame.power[1124]=-120; frame.power[0]=10*log10(.0625/100);
    g_assert_cmpfloat_with_epsilon(signal_meter_power(&frame,TRUE,100,102400),.03125,1e-8);
    g_assert_cmpfloat_with_epsilon(signal_meter_power(&frame,TRUE,100,-102400),.03125,1e-8);
    frame.power[0]=NAN;
    g_assert_true(isnan(signal_meter_power(&frame,FALSE,0,0)));

    SignalMeter *m=&a->iq_view.meter;
    m->interval=1;
    signal_meter_configure(m,TRUE,FALSE,2000,0,437e6,frame.rate);
    for (int i=0; i<IQ_MONITOR_BINS; ++i) frame.power[i]=-100;
    signal_meter_feed(m,&frame,10);
    for (int i=0; i<IQ_MONITOR_BINS; ++i) frame.power[i]=-90;
    signal_meter_feed(m,&frame,10.5);
    double mean=10*log10(frame.rate*5.5e-10);
    g_assert_cmpfloat_with_epsilon(m->value,mean,1e-6);
    signal_meter_feed(m,&frame,11);
    g_assert_cmpuint(m->count,==,1);
    g_assert_cmpfloat_with_epsilon(m->points[0].db,mean,1e-6);
    signal_meter_configure(m,FALSE,FALSE,2000,0,437e6,frame.rate);
    signal_meter_feed(m,&frame,12);
    g_assert_cmpfloat(m->last,==,11); /* stop freezes history */
    signal_meter_configure(m,TRUE,FALSE,2000,0,437e6,frame.rate);
    g_assert_cmpuint(m->count,==,0);
    g_assert_cmpuint(m->average_count,==,0);
    signal_meter_feed(m,&frame,13);
    signal_meter_configure(m,TRUE,TRUE,2000,0,437e6,frame.rate);
    g_assert_cmpuint(m->average_count,==,0);
    signal_meter_feed(m,&frame,14);
    signal_meter_configure(m,TRUE,TRUE,2000,10000,437e6,frame.rate);
    g_assert_cmpuint(m->average_count,==,0);
    signal_meter_feed(m,&frame,15);
    signal_meter_configure(m,TRUE,TRUE,2000,10000,438e6,frame.rate);
    g_assert_cmpuint(m->average_count,==,0);

    double span=m->span, reference=m->reference;
    gtk_button_clicked(GTK_BUTTON(m->buttons[0])); g_assert_cmpfloat(m->span,<,span);
    gtk_button_clicked(GTK_BUTTON(m->buttons[1])); g_assert_cmpfloat(m->span,>,span);
    gtk_button_clicked(GTK_BUTTON(m->buttons[2])); g_assert_cmpfloat(m->reference,<,reference);
    gtk_button_clicked(GTK_BUTTON(m->buttons[3])); g_assert_cmpfloat_with_epsilon(m->reference,reference,1e-10);
    gtk_button_clicked(GTK_BUTTON(m->buttons[4])); g_assert_cmpfloat(m->interval,==,.5);
    gtk_button_clicked(GTK_BUTTON(m->buttons[5])); g_assert_cmpfloat(m->interval,==,1);
    signal_meter_save(m,a->config);
    g_assert_cmpfloat(signal_meter_setting(a->config,"meter_range_db",80,1,160),==,m->span);
    g_assert_cmpfloat(signal_meter_setting(a->config,"meter_reference_dbfs",-50,-200,20),==,m->reference);
    g_assert_cmpfloat(signal_meter_setting(a->config,"meter_seconds_per_point",.1,.1,12.8),==,1);
    g_key_file_set_string(a->config,"display","meter_seconds_per_point","nan");
    g_assert_cmpfloat(signal_meter_setting(a->config,"meter_seconds_per_point",.1,.1,12.8),==,.1);

    m->reference=-50; m->span=80; m->interval=.1;
    signal_meter_reset(m);
    double now=g_get_monotonic_time()/1e6;
    for (int j=0; j<4500; ++j) {
        for (int i=0; i<IQ_MONITOR_BINS; ++i)
            frame.power[i]=-85+6*sin(j*.04)+2*sin(j*.31);
        signal_meter_feed(m,&frame,now-(4499-j)*.1);
    }
    g_assert_cmpuint(m->count,==,SIGNAL_METER_POINTS);
    GtkRequisition minimum,natural;
    gtk_widget_get_preferred_size(gtk_widget_get_parent(m->area),&minimum,&natural);
    GtkAllocation allocation={0,0,430,110};
    gtk_widget_size_allocate(gtk_widget_get_parent(m->area),&allocation);
    if (g_getenv("LINRAD_GUI_SCREENSHOT")) {
        cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,430,110);
        cairo_t *cr=cairo_create(surface);
        gtk_widget_draw(gtk_widget_get_parent(m->area),cr);
        g_assert_cmpint(cairo_status(cr),==,CAIRO_STATUS_SUCCESS);
        char *dir=g_path_get_dirname(g_getenv("LINRAD_GUI_SCREENSHOT"));
        char *path=g_build_filename(dir,"signal-meter-smoke.png",NULL);
        g_assert_cmpint(cairo_surface_write_to_png(surface,path),==,CAIRO_STATUS_SUCCESS);
        g_free(path); g_free(dir); cairo_destroy(cr); cairo_surface_destroy(surface);
    }
    signal_meter_reset(m); signal_meter_refresh(m);
}

static void exercise_margin_reference(void) {
    DecoderStatus s={.satellite=2,.constellation_order=4,.modcod=4,.short_frame=0,
        .mer_db=6,.lock_valid=DECODER_OFDM,.locks=DECODER_OFDM};
    g_assert_cmpfloat_with_epsilon(decoder_margin_db(&s),5,1e-6); /* QPSK 1/2 */
    s.short_frame=1;
    g_assert_cmpfloat_with_epsilon(decoder_margin_db(&s),4.7,1e-6);
    s.short_frame=0; s.modcod=1; s.mer_db=-1;
    g_assert_cmpfloat_with_epsilon(decoder_margin_db(&s),1.35,1e-6);
    s.modcod=14; s.constellation_order=8; s.mer_db=7;
    g_assert_cmpfloat_with_epsilon(decoder_margin_db(&s),-.91,1e-6);
    /* No invented reference for unknown or impossible received parameters. */
    s.short_frame=-1; g_assert_true(isnan(decoder_margin_db(&s)));
    s.short_frame=1; s.modcod=17; g_assert_true(isnan(decoder_margin_db(&s)));
    s.short_frame=0; s.modcod=29; g_assert_true(isnan(decoder_margin_db(&s)));
    s.modcod=0; g_assert_true(isnan(decoder_margin_db(&s)));
    s.modcod=4; g_assert_true(isnan(decoder_margin_db(&s))); /* wrong constellation */
    s.constellation_order=4; s.mer_db=INFINITY; g_assert_true(isnan(decoder_margin_db(&s)));
    s.mer_db=NAN; g_assert_true(isnan(decoder_margin_db(&s)));
    s.mer_db=6; s.locks=0; g_assert_true(isnan(decoder_margin_db(&s)));
    s.locks=DECODER_OFDM; s.lock_valid=0; g_assert_true(isnan(decoder_margin_db(&s)));
    s.lock_valid=DECODER_OFDM; s.satellite=1;
    strcpy(s.fec,"1/2");
    g_assert_cmpfloat_with_epsilon(decoder_margin_reference(&s),4.145,0.001);
    strcpy(s.fec,"7/8");
    g_assert_cmpfloat_with_epsilon(decoder_margin_reference(&s),8.476,0.001);
    strcpy(s.fec,"auto"); g_assert_true(isnan(decoder_margin_db(&s)));
    s.satellite=0; g_assert_true(isnan(decoder_margin_db(&s)));
    strcpy(s.modulation,"DVB-T 2K QPSK"); s.snr_db=10.4f;
    g_assert_true(isnan(decoder_margin_db(&s))); /* unknown FEC */
    strcpy(s.fec,"7/8"); g_assert_cmpfloat_with_epsilon(decoder_margin_db(&s),2.5,1e-5);
    s.snr_db=6; g_assert_cmpfloat_with_epsilon(decoder_margin_db(&s),-1.9,1e-5);
    s.locks=0; g_assert_true(isnan(decoder_margin_db(&s)));
}

static void exercise_live_gain_locale(App *a) {
    /* GTK uses the user's numeric locale; the SDR helper parses in C locale. */
    locale_t decimal = newlocale(LC_NUMERIC_MASK, "nl_NL.UTF-8", (locale_t)0);
    if (!decimal) decimal = newlocale(LC_NUMERIC_MASK, "de_DE.UTF-8", (locale_t)0);
    if (!decimal) {
        g_printerr("Skipping comma-locale gain regression: no Dutch/German locale installed\n");
        return;
    }
    locale_t parser = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    g_assert_nonnull(parser);
    locale_t saved_locale = uselocale((locale_t)0);
    int source = a->source, saved_fd = a->tune_fd, fds[2];
    g_assert_false(a->running);
    g_assert_cmpint(pipe(fds), ==, 0);
    g_assert_true(g_unix_set_fd_nonblocking(fds[0], TRUE, NULL));
    a->running = TRUE; a->tune_fd = fds[1];
    GPtrArray *source_args = a->stages[0].args;
    const struct { int source; double initial, low, high, step; } cases[] = {
        {1, 44, 12, 64, 8}, {2, 30.5, 0, 76, 1},
        {3, -10, -20, 10, 10}, {SOURCE_AFEDRI, 14, -10, 35, 3},
        {SOURCE_FCDPP, 20, 0, 59, 1}, {SOURCE_LIME, 30, 0, 73, 1}
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(cases); ++i) {
        a->source = cases[i].source;
        const char *section = sources[a->source];
        double saved_gain = g_key_file_get_double(a->config, section, "gain", NULL);
        g_key_file_set_double(a->config, section, "gain", cases[i].initial);
        TuneControl control = {0};
        double received = cases[i].initial, frequency = 0, bandwidth = 0;
        for (int direction = 1; direction >= -1; direction -= 2) {
            uselocale(decimal);
            gain_step(a, direction);
            uselocale(parser);
            g_assert_cmpint(tune_control_read(&control, fds[0], 1, 0, &frequency,
                cases[i].low, cases[i].high, cases[i].source == 3 || cases[i].source == SOURCE_AFEDRI ? cases[i].step : 0,
                &received, 111111, &bandwidth), ==, 2);
            g_assert_cmpfloat(received, ==, cases[i].initial + (direction == 1 ? cases[i].step : 0));
            g_assert_cmpfloat(received, ==, g_key_file_get_double(a->config, section, "gain", NULL));
            g_assert_true(a->running);
            g_assert_true(source_args == a->stages[0].args);
        }
        g_key_file_set_double(a->config, section, "gain", saved_gain);
    }
    uselocale(saved_locale); freelocale(decimal); freelocale(parser);
    close(fds[0]); close(fds[1]);
    a->source = source; a->tune_fd = saved_fd; a->running = FALSE;
    tuning_refresh(a);
}

static void assert_no_tabs(GtkWidget *widget) {
    g_assert_false(GTK_IS_NOTEBOOK(widget));
    if (!GTK_IS_CONTAINER(widget)) return;
    GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
    for (GList *p=children; p; p=p->next) assert_no_tabs(p->data);
    g_list_free(children);
}

static void exercise_record_controls(App *a) {
    g_assert_false(a->running);
    g_assert_false(gtk_widget_get_sensitive(a->record_button));
    g_assert_true(gtk_widget_get_parent(a->record_button) == gtk_widget_get_parent(a->power_button));
    GtkAllocation record_position, power_position;
    gtk_widget_get_allocation(a->record_button, &record_position);
    gtk_widget_get_allocation(a->power_button, &power_position);
    g_assert_cmpint(record_position.x + record_position.width, <=, power_position.x);
    int source = a->source, fds[2];
    g_assert_cmpint(pipe(fds), ==, 0);
    g_assert_true(g_unix_set_fd_nonblocking(fds[0], TRUE, NULL));
    a->running = TRUE; a->tune_fd = fds[1]; a->source = 0;
    record_refresh(a);
    g_assert_true(gtk_widget_get_sensitive(a->record_button));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->record_button), TRUE);
    char command[256] = {0};
    ssize_t n = read(fds[0], command, sizeof(command)-1);
    g_assert_cmpint(n, >, 0);
    g_assert_nonnull(strstr(command, " linrad-dvb-"));
    char *suffix = g_strdup_printf("-%.0f-%d.iq\n",
        g_key_file_get_double(a->config, "linrad", "frequency", NULL),
        g_key_file_get_integer(a->config, "linrad", "sample_rate", NULL));
    g_assert_true(g_str_has_suffix(command, suffix)); g_free(suffix);
    g_assert_true(a->record_pending);
    g_assert_false(gtk_widget_get_sensitive(a->record_button));
    const char *first = "unrelated log\n[iq-rec", *last = "ord] started test.iq\n";
    record_log(a, first, strlen(first));
    g_assert_false(a->recording);
    record_log(a, last, strlen(last));
    g_assert_true(a->recording);
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->record_button)));
    g_assert_true(gtk_widget_get_sensitive(a->record_button));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->record_button), FALSE);
    memset(command, 0, sizeof(command));
    g_assert_cmpint(read(fds[0], command, sizeof(command)-1), >, 0);
    g_assert_cmpstr(command, ==, "record-stop\n");
    const char *stopped = "[iq-record] stopped test.iq\n";
    record_log(a, stopped, strlen(stopped));
    g_assert_false(a->recording); g_assert_false(a->record_pending);
    a->recording = TRUE; a->record_pending = TRUE;
    const char *failed = "[iq-record] error Disk full\n";
    record_log(a, failed, strlen(failed));
    g_assert_false(a->recording); g_assert_false(a->record_pending);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->record_button)));
    a->source = SOURCE_FILE;
    record_refresh(a);
    g_assert_false(gtk_widget_get_sensitive(a->record_button));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->record_button), TRUE);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->record_button)));
    g_assert_cmpint(read(fds[0], command, sizeof(command)), ==, -1);
    a->source = source; a->running = FALSE; a->tune_fd = -1;
    close(fds[0]); close(fds[1]); record_refresh(a);
    status(a, "");
}

static void exercise_model_limits(App *a) {
    int source=a->source, standard=a->standard, sr=a->sr;
    a->standard=0; a->sr=125000;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_AIRSPYHF);
    double low,high;
    gtk_spin_button_get_range(GTK_SPIN_BUTTON(a->frequency_box),&low,&high);
    g_assert_cmpfloat(low,==,64000); g_assert_cmpfloat(high,==,260000);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),144000);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->offset_box),293000);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)),==,"437.000000 MHz");
    g_assert_null(receiver_offset_problem(a));
    g_key_file_set_double(a->config,"airspyhf","frequency",260000000);
    tune_step(a,1);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"airspyhf","frequency",NULL),==,260000000);
    /* A digital offset cannot move the channel beyond the physical VHF input. */
    g_key_file_set_double(a->config,"dvbs","tune_shift_hz",1000);
    g_assert_nonnull(receiver_offset_problem(a));
    g_key_file_set_double(a->config,"dvbs","tune_shift_hz",0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_AIRSPYR2);
    gtk_spin_button_get_range(GTK_SPIN_BUTTON(a->frequency_box),&low,&high);
    g_assert_cmpfloat(low,==,24000); g_assert_cmpfloat(high,==,1700000);
    g_assert_true(gtk_widget_get_visible(a->sdriq_rate_box));
    g_assert_false(gtk_widget_get_visible(a->rate_box));
    g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box)),==,"10000000");
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->sdriq_rate_box),"2500000");
    a->sr=2000000; refresh_preview(a);
    g_assert_nonnull(receiver_offset_problem(a));
    g_assert_false(gtk_widget_get_sensitive(a->power_button));
    a->sr=1000000; refresh_preview(a);
    g_assert_null(receiver_offset_problem(a));
    gain_step(a,1);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->gain_display)),==,"Gain setting 31");
    g_key_file_set_double(a->config,"airspyr2","frequency",1700000000);
    tune_step(a,1);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"airspyr2","frequency",NULL),==,1700000000);
    a->sr=125000;
    for (int input=SOURCE_RSP1A;input<=SOURCE_RSP1B;++input) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),input);
        gtk_spin_button_get_range(GTK_SPIN_BUTTON(a->frequency_box),&low,&high);
        g_assert_cmpfloat(low,==,1); g_assert_cmpfloat(high,==,2000000);
        gain_step(a,1);
        g_assert_cmpfloat(g_key_file_get_double(a->config,sources[input],"gain",NULL),==,41);
        g_assert_null(receiver_offset_problem(a));
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),3);
    double saved_rate=g_key_file_get_double(a->config,"sdriq","sample_rate",NULL);
    g_key_file_set_double(a->config,"sdriq","sample_rate",196078);
    a->sr=333000; populate_rates(a); refresh_preview(a);
    g_assert_nonnull(receiver_offset_problem(a));
    g_assert_false(gtk_widget_get_sensitive(a->power_button));
    /* Check the actual popup renderer, not just the validation function. */
    GtkTreeModel *model=gtk_combo_box_get_model(GTK_COMBO_BOX(a->sr_box));
    GtkTreeIter iter;
    g_assert_true(gtk_tree_model_iter_nth_child(model,&iter,NULL,7)); /* 333000 */
    GtkCellRenderer *cell=gtk_cell_renderer_text_new();
    g_object_ref_sink(cell);
    rate_cell_data(GTK_CELL_LAYOUT(a->sr_box),cell,model,&iter,a);
    gboolean sensitive=TRUE;
    g_object_get(cell,"sensitive",&sensitive,NULL);
    g_assert_false(sensitive);
    g_assert_true(gtk_tree_model_iter_nth_child(model,&iter,NULL,5)); /* 125000 */
    rate_cell_data(GTK_CELL_LAYOUT(a->sr_box),cell,model,&iter,a);
    g_object_get(cell,"sensitive",&sensitive,NULL);
    g_assert_true(sensitive); g_object_unref(cell);
    a->sr=125000; refresh_preview(a);
    g_assert_null(receiver_offset_problem(a));
    g_assert_true(gtk_widget_get_sensitive(a->power_button));
    g_key_file_set_double(a->config,"sdriq","sample_rate",saved_rate);
    a->standard=standard; a->sr=sr;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),source);
    populate_rates(a); refresh_preview(a);
}

typedef struct { const char *text; int response; } FrequencyDialogAnswer;
static gboolean answer_frequency_dialog(gpointer data) {
    FrequencyDialogAnswer *answer=data;
    GtkWidget *dialog=NULL;
    GList *windows=gtk_window_list_toplevels();
    for (GList *l=windows;l;l=l->next)
        if (GTK_IS_DIALOG(l->data) && gtk_widget_get_visible(l->data) &&
            !strcmp(gtk_window_get_title(GTK_WINDOW(l->data)),"Tune frequency")) dialog=l->data;
    g_assert_nonnull(dialog);
    if (answer->text) {
        GList *children=gtk_container_get_children(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))));
        GtkWidget *entry=NULL;
        for (GList *l=children;l;l=l->next) if (GTK_IS_ENTRY(l->data)) entry=l->data;
        g_assert_nonnull(entry);
        gtk_entry_set_text(GTK_ENTRY(entry),answer->text);
        g_assert_true(gtk_entry_get_activates_default(GTK_ENTRY(entry)));
        g_list_free(children);
    }
    gtk_dialog_response(GTK_DIALOG(dialog),answer->response);
    g_list_free(windows);
    return G_SOURCE_REMOVE;
}

static void exercise_direct_frequency(App *a) {
    int source=a->source;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),2);
    double frequency=g_key_file_get_double(a->config,"b210","frequency",NULL);
    double lo=g_key_file_get_double(a->config,"b210","lo_offset",NULL);
    double offset=g_key_file_get_double(a->config,"b210","receiver_offset",NULL);
    /* Cancel leaves reception and settings alone. */
    FrequencyDialogAnswer answer={NULL,GTK_RESPONSE_CANCEL};
    g_idle_add(answer_frequency_dialog,&answer);
    gtk_button_clicked(GTK_BUTTON(a->frequency_button));
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","frequency",NULL),==,frequency);
    int pipes[2]; g_assert_cmpint(pipe(pipes),==,0);
    a->running=TRUE; a->tune_fd=pipes[1];
    GPtrArray *args=a->stages[0].args;
    g_key_file_set_double(a->config,"b210","lo_offset",1000000000);
    g_key_file_set_double(a->config,"b210","receiver_offset",125000);
    answer=(FrequencyDialogAnswer){" 1570,125000 ",GTK_RESPONSE_ACCEPT};
    g_idle_add(answer_frequency_dialog,&answer);
    gtk_button_clicked(GTK_BUTTON(a->frequency_button));
    char command[80]={0};
    g_assert_cmpint(read(pipes[0],command,sizeof(command)-1),==,10);
    g_assert_cmpstr(command,==,"570125000\n");
    g_assert_true(a->running); g_assert_true(a->stages[0].args==args);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","frequency",NULL),==,570125000);
    const char *invalid[]={"", "oops", "nan", "inf", "570 MHz", "1.2.3", "-1", "999999999"};
    for (unsigned i=0;i<G_N_ELEMENTS(invalid);++i) g_assert_false(tune_frequency_text(a,invalid[i]));
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","frequency",NULL),==,570125000);
    close(pipes[1]); a->tune_fd=-1;
    g_assert_false(tune_frequency_text(a,"1600"));
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","frequency",NULL),==,570125000);
    close(pipes[0]); a->running=FALSE;
    g_key_file_set_double(a->config,"b210","frequency",frequency);
    g_key_file_set_double(a->config,"b210","lo_offset",lo);
    g_key_file_set_double(a->config,"b210","receiver_offset",offset);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),source);
    refresh_preview(a);
}

static void exercise_lime(App *a) {
    int source=a->source;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), SOURCE_LIME);
    g_assert_true(hardware_source(a));
    g_assert_null(a->hardware_entries[SOURCE_LIME][1]);
    double low, high;
    gtk_spin_button_get_range(GTK_SPIN_BUTTON(a->rate_box), &low, &high);
    g_assert_cmpfloat(low, ==, 100000); g_assert_cmpfloat(high, ==, 30720000);
    gtk_spin_button_get_range(GTK_SPIN_BUTTON(a->frequency_box), &low, &high);
    g_assert_cmpfloat(low, ==, 10000); g_assert_cmpfloat(high, ==, 3500000);
    gtk_entry_set_text(GTK_ENTRY(a->hardware_entries[SOURCE_LIME][0]), "serial=123");
    gtk_entry_set_text(GTK_ENTRY(a->hardware_entries[SOURCE_LIME][2]), "AUTO");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->rate_box), 30720000);
    tune_step(a,1); gain_step(a,1);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"lime","frequency",NULL), ==, 437001000);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"lime","gain",NULL), ==, 31);
    char *preview=describe(a);
    g_assert_nonnull(strstr(preview,"'--source' 'lime'"));
    g_assert_nonnull(strstr(preview,"'--sample-rate' '30720000'"));
    g_assert_nonnull(strstr(preview,"'--args' 'serial=123'"));
    g_free(preview);
    g_key_file_set_double(a->config,"lime","gain",73);
    gain_step(a,1);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"lime","gain",NULL), ==, 73);
    g_key_file_set_double(a->config,"lime","frequency",3.5e9);
    tune_step(a,1);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"lime","frequency",NULL), ==, 3.5e9);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), source);
}

static void exercise_rtlsdr(App *a) {
    int source = a->source;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), SOURCE_RTLSDR);
    g_assert_true(hardware_source(a));
    g_assert_false(gtk_widget_get_visible(a->rate_box));
    g_assert_true(gtk_widget_get_visible(a->sdriq_rate_box));
    g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box)), ==, "2400000");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->hardware_entries[SOURCE_RTLSDR][0])), ==, "driver=rtlsdr");
    g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->sdriq_rate_box), "250000"));
    gtk_entry_set_text(GTK_ENTRY(a->hardware_entries[SOURCE_RTLSDR][0]), "driver=rtlsdr,serial=1007");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 437000);
    tune_step(a, 1);
    gain_step(a, 1);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "rtlsdr", "frequency", NULL), ==, 437001000);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "rtlsdr", "gain", NULL), ==, 31);
    char *preview = describe(a);
    g_assert_nonnull(strstr(preview, "'--source' 'rtlsdr'"));
    g_assert_nonnull(strstr(preview, "'--sample-rate' '250000'"));
    g_assert_nonnull(strstr(preview, "'--args' 'driver=rtlsdr,serial=1007'"));
    g_free(preview);
    g_key_file_set_double(a->config, "rtlsdr", "gain", 49);
    gain_step(a, 1);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "rtlsdr", "gain", NULL), ==, 49.6);
    gain_step(a, 1);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "rtlsdr", "gain", NULL), ==, 49.6);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 3);
    g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->sdriq_rate_box), "111111"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), SOURCE_RTLSDR);
    g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box)), ==, "250000");
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), source);
}

static void exercise_funcube(App *a) {
    int source = a->source;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), SOURCE_FCDPP);
    g_assert_true(hardware_source(a));
    g_assert_false(gtk_widget_get_visible(a->rate_box));
    g_assert_true(gtk_widget_get_visible(a->sdriq_rate_box));
    g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box)), ==, "192000");
    GtkTreeModel *rates = gtk_combo_box_get_model(GTK_COMBO_BOX(a->sdriq_rate_box));
    g_assert_cmpint(gtk_tree_model_iter_n_children(rates, NULL), ==, 1);
    gtk_entry_set_text(GTK_ENTRY(a->hardware_entries[SOURCE_FCDPP][0]), "lna=0,mixer=1");
    tune_step(a, 1); gain_step(a, 1);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "fcdpp", "frequency", NULL), ==, 437001000);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "fcdpp", "gain", NULL), ==, 21);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->gain_display)), ==, "IF gain 21 dB");
    char *preview = describe(a);
    g_assert_nonnull(strstr(preview, "'--source' 'fcdpp'"));
    g_assert_nonnull(strstr(preview, "'--sample-rate' '192000'"));
    g_assert_nonnull(strstr(preview, "'--args' 'lna=0,mixer=1'"));
    g_free(preview);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 240000);
    tune_step(a, 1); /* Do not step into the tuner's frequency gap. */
    g_assert_cmpfloat(g_key_file_get_double(a->config, "fcdpp", "frequency", NULL), ==, 240000000);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 437001);
    g_key_file_set_double(a->config, "fcdpp", "gain", 59);
    gain_step(a, 1);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "fcdpp", "gain", NULL), ==, 59);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 3);
    g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->sdriq_rate_box), "111111"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), SOURCE_FCDPP);
    g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box)), ==, "192000");
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), source);
}

/* Drive the actual modal editor through Add, duplicate rejection and Apply,
 * then reopen it and remove the selected row. */
static gboolean edit_converter_range(gpointer data) {
    int *step=data;
    GList *windows=gtk_window_list_toplevels();
    GtkDialog *dialog=NULL;
    for (GList *item=windows;item;item=item->next) {
        const char *title=gtk_window_get_title(GTK_WINDOW(item->data));
        if (title && g_str_has_prefix(title,"Converter ranges")) dialog=GTK_DIALOG(item->data);
    }
    g_list_free(windows);
    g_assert_nonnull(dialog);
    GList *children=gtk_container_get_children(GTK_CONTAINER(gtk_dialog_get_content_area(dialog)));
    GtkGrid *grid=NULL;
    for (GList *item=children;item;item=item->next)
        if (GTK_IS_GRID(item->data)) grid=GTK_GRID(item->data);
    g_list_free(children);
    g_assert_nonnull(grid);
    GtkTreeView *view=GTK_TREE_VIEW(gtk_bin_get_child(GTK_BIN(gtk_grid_get_child_at(grid,0,0))));
    GtkTreeModel *model=gtk_tree_view_get_model(view);
    int n=gtk_tree_model_iter_n_children(model,NULL);
    switch ((*step)++) {
    case 0:
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(gtk_grid_get_child_at(grid,1,2)),6000000000.);
        for (int sign=-1;sign<=1;sign+=2) {
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(gtk_grid_get_child_at(grid,1,3)),sign*900000000.);
            const char *calculation=gtk_label_get_text(GTK_LABEL(gtk_grid_get_child_at(grid,0,4)));
            g_assert_nonnull(strstr(calculation,sign>0 ? "(+900.000000)" : "(-900.000000)"));
        }
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(gtk_grid_get_child_at(grid,1,1)),2300000000.);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(gtk_grid_get_child_at(grid,1,2)),2450000000.);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(gtk_grid_get_child_at(grid,1,3)),90000000.);
        gtk_dialog_response(dialog,1);break;
    case 1:
        g_assert_cmpint(n,==,1);gtk_dialog_response(dialog,1);break;
    case 2:
        g_assert_cmpint(n,==,1);gtk_dialog_response(dialog,GTK_RESPONSE_APPLY);return G_SOURCE_REMOVE;
    case 3: {
        GtkTreeIter iter;
        g_assert_true(gtk_tree_model_get_iter_first(model,&iter));
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(view),&iter);
        gtk_dialog_response(dialog,2);break;
    }
    default:
        g_assert_cmpint(n,==,0);gtk_dialog_response(dialog,GTK_RESPONSE_APPLY);return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void exercise_receiver_offset(App *a) {
    int source=a->source, standard=a->standard, sr=a->sr;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_FCDPP);
    select_standard(a->standard_box,2);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),2); /* DVB-T 40 kHz */
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),144600);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),50);
    g_assert_null(receiver_offset_problem(a));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)),==,"144.600000 MHz");
    g_assert_cmpfloat(g_key_file_get_double(a->config,"fcdpp","frequency",NULL),==,144600000);
    monitor_tick(a);
    g_assert_cmpfloat(a->iq_view.center,==,144600000);
    g_assert_cmpfloat(a->iq_view.receiver_offset,==,50000);
    /* 192 kS/s gives 182.4 kHz usable. An 80 kHz filter limits the
     * center to ±51.2 kHz even though the 40 kHz channel alone fits. */
    gboolean enabled=g_key_file_get_boolean(a->config,"fcdpp","filter_enabled",NULL);
    int width=g_key_file_get_integer(a->config,"fcdpp","filter_bandwidth",NULL);
    g_key_file_set_boolean(a->config,"fcdpp","filter_enabled",TRUE);
    g_key_file_set_integer(a->config,"fcdpp","filter_bandwidth",80000);
    for (int sign=-1;sign<=1;sign+=2) {
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),sign*51.2);
        g_assert_cmpfloat(receiver_offset(a),==,sign*51200);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),sign*51.201);
        g_assert_cmpfloat(receiver_offset(a),==,sign*51200);
        g_assert_cmpfloat(a->iq_view.receiver_offset,==,sign*51200);
        g_assert_true(gtk_widget_get_visible(a->shift_warning));
    }
    g_key_file_set_boolean(a->config,"fcdpp","filter_enabled",enabled);
    g_key_file_set_integer(a->config,"fcdpp","filter_bandwidth",width);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),50);
    g_assert_false(gtk_widget_get_visible(a->shift_warning));
    const char *screenshot=g_getenv("LINRAD_GUI_SCREENSHOT");
    if (screenshot) {
        GtkRequisition minimum,natural;
        gtk_widget_get_preferred_size(a->window,&minimum,&natural);
        GtkAllocation allocation={0,0,1280,900};
        gtk_widget_size_allocate(a->window,&allocation);
        cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,
            gtk_widget_get_allocated_width(a->window),gtk_widget_get_allocated_height(a->window));
        cairo_t *cr=cairo_create(surface); gtk_widget_draw(a->window,cr);
        char *path=g_strconcat(screenshot,".offset.png",NULL);
        g_assert_cmpint(cairo_surface_write_to_png(surface,path),==,CAIRO_STATUS_SUCCESS);
        g_free(path); cairo_destroy(cr); cairo_surface_destroy(surface);
    }
    char *pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"'--anchor-offset' '50000'"));
    g_assert_nonnull(strstr(pipeline,"'--channel-bandwidth' '40000'"));
    g_assert_nonnull(strstr(pipeline,"'--frequency' '144600000'")); g_free(pipeline);
    /* Arrow tuning sends hardware frequency while the display includes offset. */
    int fds[2]; g_assert_cmpint(pipe(fds),==,0);
    g_assert_true(g_unix_set_fd_nonblocking(fds[0],TRUE,NULL));
    a->running=TRUE; a->tune_fd=fds[1];
    for (int n=0;n<50;++n) tune_step(a,-1);
    TuneControl control={0}; double frequency=0,gain=0,bandwidth=0;
    g_assert_cmpint(tune_control_read(&control,fds[0],150000,1900000000,&frequency,
        0,59,1,&gain,192000,&bandwidth),==,1);
    g_assert_cmpfloat(frequency,==,144550000);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)),==,"144.550000 MHz");
    monitor_tick(a); g_assert_cmpfloat(a->iq_view.center,==,144550000);
    /* Recording stays raw: its RF metadata must NOT include receiver offset. */
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->record_button),TRUE);
    char command[256]={0};
    g_assert_cmpint(read(fds[0],command,sizeof(command)-1),>,0);
    g_assert_true(g_str_has_prefix(command,"record 144550000 "));
    a->record_pending=FALSE; a->recording=FALSE;
    close(fds[0]); close(fds[1]); a->tune_fd=-1; a->running=FALSE; record_refresh(a);
    select_standard(a->standard_box,0);
    g_assert_cmpfloat(receiver_offset(a),==,0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),50);
    g_assert_cmpfloat(receiver_offset(a),==,0);
    g_assert_true(gtk_widget_get_visible(a->shift_warning));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),-50);
    g_assert_cmpfloat(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->receiver_offset_box)),==,0);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->shift_warning)),"Allowed:"));
    g_assert_null(receiver_offset_problem(a));
    pipeline=describe(a); g_assert_null(strstr(pipeline,"--receiver-offset")); g_free(pipeline);
    select_standard(a->standard_box,2);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),2);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),-50);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)),==,"144.550000 MHz");
    /* Converter offset changes labels but does not change the digital shift. */
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->offset_box),100000);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)),==,"244.550000 MHz");
    /* Resolve on requested RF, including both endpoints and the digital shift. */
    g_assert_cmpfloat(converter_lo(a,2400000000.),==,100000000);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),2);
    int editor_step=0;
    g_idle_add(edit_converter_range,&editor_step);
    gtk_button_clicked(GTK_BUTTON(a->converter_ranges_button));
    double saved_rf=moon_center(a);
    double saved_shift=receiver_offset(a);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),50);
    g_assert_true(tune_frequency_text(a,"2300"));
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","frequency",NULL),==,2210000000.);
    g_assert_true(tune_frequency_text(a,"2450"));
    g_assert_cmpfloat(moon_center(a),==,2450000000.);
    tune_step(a,1);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","lo_offset",NULL),==,0);
    tune_step(a,-1);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","lo_offset",NULL),==,90000000);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),2299999.999);
    g_assert_cmpfloat(moon_center(a),==,2299999999.);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"b210","lo_offset",NULL),==,0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),saved_shift/1000.);
    g_assert_true(tune_frequency(a,saved_rf,FALSE));
    g_idle_add(edit_converter_range,&editor_step);
    gtk_button_clicked(GTK_BUTTON(a->converter_ranges_button));
    g_assert_false(converter_ranges_active(a));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_FCDPP);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->offset_box),0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),437001);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),50);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),source);
    g_assert_cmpfloat(receiver_offset(a),==,50000);
    select_standard(a->standard_box,standard);
    a->sr=sr; populate_rates(a); refresh_preview(a);
}

static void exercise_afedri(App *a) {
    int source = a->source;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), SOURCE_AFEDRI);
    g_assert_true(hardware_source(a));
    g_assert_true(gtk_widget_get_visible(a->rate_box));
    g_assert_false(gtk_widget_get_visible(a->sdriq_rate_box));
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->hardware_entries[SOURCE_AFEDRI][0])), ==, "192.168.0.118");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->hardware_entries[SOURCE_AFEDRI][1])), ==, "50005");
    gtk_entry_set_text(GTK_ENTRY(a->hardware_entries[SOURCE_AFEDRI][1]), "50006");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 28001);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->rate_box), 200000);
    gain_step(a, 1);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "afedri", "gain", NULL), ==, 17);
    g_assert_cmpfloat(g_key_file_get_double(a->config, "afedri", "frequency", NULL), ==, 28001000);
    char *preview = describe(a);
    g_assert_nonnull(strstr(preview, "'--ip' '192.168.0.118'"));
    g_assert_nonnull(strstr(preview, "'--port' '50006'"));
    g_free(preview);
    a->running = TRUE; a->afedri_receiving = FALSE;
    power_refresh(a);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->power_label)), "connecting Afedri"));
    const char *online = "[AFEDRI] Online: AFE822x (192.168.0.118:50005), TCP reply confirmed\n";
    record_log(a, online, strlen(online));
    g_assert_false(a->afedri_receiving);
    const char *iq = "[AFEDRI] Receiving IQ: single channel, s16, UDP confirmed\n";
    record_log(a, iq, 12);
    record_log(a, iq + 12, strlen(iq) - 12);
    g_assert_true(a->afedri_receiving);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->power_label)), "running"));
    a->running = FALSE; a->afedri_receiving = FALSE;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), source);
    power_refresh(a);
}

static gboolean constellation_green_at(DecoderView *v, double re, double im) {
    int w=gtk_widget_get_allocated_width(v->area), h=gtk_widget_get_allocated_height(v->area);
    double size=MIN(w,h), scale=size/(4*.70710678);
    int x=floor((w-size)/2+size/2+re*scale), y=floor((h-size)/2+size/2-im*scale);
    cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,w,h);
    cairo_t *cr=cairo_create(surface);
    gboolean handled=FALSE;
    g_signal_emit_by_name(v->area,"draw",cr,&handled);
    cairo_surface_flush(surface);
    uint32_t pixel;
    memcpy(&pixel,cairo_image_surface_get_data(surface)+y*cairo_image_surface_get_stride(surface)+4*x,4);
    gboolean green=((pixel>>8)&255) > ((pixel>>16)&255);
    cairo_destroy(cr); cairo_surface_destroy(surface);
    return green;
}

static void exercise_decoder_view(App *a) {
    exercise_margin_reference();
    DecoderView *v=&a->decoder_view;
    g_assert_true(decoder_view_start(v));
    int sender=socket(AF_INET,SOCK_DGRAM,0);
    g_assert_cmpint(sender,>=,0);
    struct sockaddr_in dest={.sin_family=AF_INET,.sin_port=htons(v->port),
        .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    DecoderStatus status={.magic=DECODER_MONITOR_MAGIC,.type=DECODER_STATUS,
        .locks=15,.lock_valid=DECODER_OFDM,.snr_db=24,.pilot_lock=.97,.cfo_hz=12,.rms_dbfs=-20,.peak_dbfs=-8,
        .packets=100,.written_packets=98,.rs_ok=100,.service="Test <service>",
        .provider="PE1ITR",.modulation="DVB-T 2K QPSK",.fec="3/4",.guard="1/32"};
    DecoderBuffer queue={.magic=DECODER_MONITOR_MAGIC,.type=DECODER_BUFFER,.queued=256,.capacity=1024};
    DecoderConstellation points={.magic=DECODER_MONITOR_MAGIC,.type=DECODER_CONSTELLATION,.count=4,
        .iq={.707,.707,-.707,.707,-.707,-.707,.707,-.707}};
    g_strlcpy(v->selected_video_codec,"H.264/AVC",sizeof(v->selected_video_codec));
    g_strlcpy(v->selected_audio_codec,"AAC",sizeof(v->selected_audio_codec));
    g_assert_cmpint(sendto(sender,&status,sizeof(status),0,(struct sockaddr *)&dest,sizeof(dest)),==,sizeof(status));
    g_assert_cmpint(sendto(sender,&queue,sizeof(queue),0,(struct sockaddr *)&dest,sizeof(dest)),==,sizeof(queue));
    g_assert_cmpint(sendto(sender,&points,sizeof(points),0,(struct sockaddr *)&dest,sizeof(dest)),==,sizeof(points));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"+17.7");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->service)),==,"Test <service>");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->provider)),==,"PE1ITR");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->video_codec)),==,"H.264/AVC");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->audio_codec)),==,"AAC");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->buffer)),==,"25");
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->lamps[1])),"#36d866"));
    g_assert_cmpint(v->points.count,==,4);
    /* New frames add to the trail; expired points vanish, even while the
     * newest frame is retained during a brief pause in incoming telemetry. */
    points.iq[0]=.4; points.iq[1]=.4;
    sendto(sender,&points,sizeof(points),0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_true(constellation_green_at(v,.707,.707));
    g_assert_true(constellation_green_at(v,.4,.4));
    v->history_time[0]-=DECODER_HISTORY_AGE+10000;
    g_assert_false(constellation_green_at(v,.707,.707));
    g_assert_true(constellation_green_at(v,.4,.4));
    /* A block without SI still belongs to the selected DVB-T service. */
    v->selected_service_id=1;
    v->service_valid=TRUE;
    g_strlcpy(v->selected_service,"PE1ITR",sizeof(v->selected_service));
    g_strlcpy(v->selected_provider,"Provider",sizeof(v->selected_provider));
    status.service[0]=status.provider[0]=0;
    status.locks=DECODER_OFDM|DECODER_TS|DECODER_FEC;
    sendto(sender,&status,sizeof(status),0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->service)),==,"PE1ITR");
    g_assert_cmpstr(v->status.provider,==,"Provider");
    g_assert_true((v->status.locks & DECODER_SERVICE)!=0);
    status.locks=DECODER_OFDM;
    sendto(sender,&status,sizeof(status),0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_false((v->status.locks & DECODER_SERVICE)!=0);
    for (unsigned i=1;i<4;++i) {
        g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->lamps[i])),"#36d866"));
        v->dvbt_lamp_last_seen[i]-=2*G_USEC_PER_SEC;
    }
    decoder_view_tick(v,TRUE,"DVB-T");
    for (unsigned i=1;i<4;++i)
        g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->lamps[i])),"#e05a55"));
    v->selected_service_id=2;
    v->selected_service[0]=v->selected_provider[0]=0;
    v->service_valid=FALSE;
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpstr(v->status.service,==,"");
    /* A complete report and a partial one may arrive in the same GUI tick. */
    status.cfo_hz=0; status.rms_dbfs=-26.5f; status.peak_dbfs=-12.0f;
    sendto(sender,&status,sizeof(status),0,(struct sockaddr *)&dest,sizeof(dest));
    status.cfo_hz=status.rms_dbfs=status.peak_dbfs=NAN;
    sendto(sender,&status,sizeof(status),0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->cfo)),==,"+0.0");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rms)),==,"-26.5");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->peak)),==,"-12.0");
    g_assert_true(isnan(v->status.rms_dbfs));
    v->last_rf[1].time-=3*G_USEC_PER_SEC;
    sendto(sender,&status,sizeof(status),0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rms)),==,"—");
    points.count=DECODER_POINTS+1;
    sendto(sender,&points,sizeof(points),0,(struct sockaddr *)&dest,sizeof(dest));
    sendto(sender,&status,7,0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpint(v->points.count,==,4);
    v->status_time-=11*G_USEC_PER_SEC; v->points_time-=11*G_USEC_PER_SEC; v->buffer_time-=11*G_USEC_PER_SEC;
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->buffer)),==,"—");
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->lamps[0])),"#888888"));
    g_assert_true(decoder_view_start(v));
    decoder_view_tick(v,TRUE,"DVB-T");
    g_assert_cmpint(v->points.count,==,0);
    for (unsigned i=0;i<DECODER_HISTORY_FRAMES;++i) g_assert_cmpint(v->history_time[i],==,0);
    g_assert_false(constellation_green_at(v,.4,.4));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->service)),==,"—");
    dest.sin_port=htons(v->port);
    status.locks=DECODER_OFDM|DECODER_FEC|DECODER_TS;
    status.satellite=2; status.constellation_order=8; status.mer_db=12.5;
    status.modcod=14; status.short_frame=1; status.pilots=1;
    status.lock_valid=DECODER_OFDM|DECODER_FEC|DECODER_TS;
    status.fec_good=42; status.fec_bad=2;
    g_strlcpy(v->selected_service,"PE1ORG",sizeof(v->selected_service));
    g_strlcpy(v->selected_provider,"0201",sizeof(v->selected_provider));
    g_strlcpy(v->selected_video_codec,"H.265/HEVC",sizeof(v->selected_video_codec));
    g_strlcpy(v->selected_audio_codec,"AAC",sizeof(v->selected_audio_codec));
    v->service_valid=TRUE;
    g_strlcpy(status.modulation,"DVB-S2 8PSK",sizeof(status.modulation));
    sendto(sender,&status,sizeof(status),0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->service)),==,"PE1ORG");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->provider)),==,"0201");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->video_codec)),==,"H.265/HEVC");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->audio_codec)),==,"AAC");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->snr)),==,"12.5");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->guard)),==,"short");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->pilot)),==,"on");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rs_ok)),==,"42");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rs_errors)),==,"2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->snr),"caption"))),==,"MER");
    g_assert_cmpuint(v->status.constellation_order,==,8);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"+4.3");
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->margin)),"#36d866"));
    v->hardware_ts=TRUE;
    v->status.packets=5678;
    v->status.written_packets=5670;
    v->status.locks|=DECODER_TS;
    status.packets=status.written_packets=0;
    status.lock_valid=status.locks=DECODER_OFDM|DECODER_FEC;
    DecoderMtStatus mt={.rf=status,.agc1=33001,.agc2=149,.lna_gain_db=13,.rf_input_dbm=-3,.bch_flag=1};
    sendto(sender,&mt,sizeof(mt),0,(struct sockaddr *)&dest,sizeof(dest));
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->buffer)),==,"13.0");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rms)),==,"33001");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rs_errors)),==,"Error");
    g_assert_cmpuint(v->status.packets,==,5678);
    g_assert_cmpuint(v->status.written_packets,==,5670);
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->lamps[2])),"#36d866"));
    v->hardware_ts=FALSE;
    /* The reference follows received MODCOD/frame, not a selected GUI FEC. */
    v->status.short_frame=0; v->status.mer_db=8.9;
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"+1.0");
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->margin)),"#e8b44c"));
    v->status.mer_db=7; v->status.locks=DECODER_OFDM; /* No FEC/TS lock needed. */
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"-0.9");
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->margin)),"#e05a55"));
    v->status.locks=0;
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"—");
    v->status.locks=DECODER_OFDM; v->status.mer_db=NAN;
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"—");
    v->status.mer_db=12.5; v->status.modcod=-1;
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"—");
    v->status.modcod=14;
    decoder_view_tick(v,TRUE,"DVB-S"); /* Previous mode's telemetry is not a margin. */
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"—");
    v->status_time-=11*G_USEC_PER_SEC;
    decoder_view_tick(v,TRUE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"—");
    decoder_view_stop(v); close(sender);
    g_assert_cmpstr(v->selected_provider,==,"");
    decoder_view_tick(v,FALSE,"DVB-S2");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->margin)),==,"—");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->video_codec)),==,"—");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->audio_codec)),==,"—");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->state)),"stopped"));
    g_assert_cmpint(abs(gtk_widget_get_allocated_width(v->area)-gtk_widget_get_allocated_height(v->area)),<=,1);
}

static void exercise_file_selection(App *a) {
    int source=a->source, standard=a->standard, constellation=a->constellation;
    int fec=a->fec, gi=a->gi, sr=a->sr;
    char *path=g_build_filename(a->directory,"GUI recording.iq",NULL);
    char *metadata=g_strconcat(path,".json",NULL);
    char samples[4000]={0};
    GError *error=NULL;
    g_assert_true(g_file_set_contents(path,samples,sizeof(samples),&error));
    g_assert_true(g_file_set_contents(metadata,
        "{\"format\":\"cs16_le\",\"sample_rate_hz\":250000,\"standard\":\"DVB-T\","
        "\"bandwidth_hz\":40000,\"fec\":\"1/2\",\"gi\":\"1/32\",\"center_frequency_hz\":144600000}",-1,&error));
    g_assert_true(select_iq_file(a,path,&error));
    g_assert_no_error(error);
    file_selection_sync(a);
    g_assert_cmpint(a->source, ==, SOURCE_FILE);
    /* File selection can precede the first opening of Input. GtkStack
     * ignores selection of a page that has not been shown yet. */
    for (int opening=0; opening<2; ++opening) {
        show_config(NULL,a);
        GtkWidget *page=gtk_stack_get_visible_child(GTK_STACK(a->hardware_stack));
        g_assert_true(page==gtk_widget_get_parent(a->file_path));
        g_assert_true(gtk_widget_is_visible(a->file_path));
        GtkWidget *browse=gtk_grid_get_child_at(GTK_GRID(page),2,0);
        g_assert_true(GTK_IS_BUTTON(browse));
        g_assert_true(gtk_widget_is_visible(browse));
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->file_path)),==,path);
        gtk_widget_hide(a->config_dialog);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_RTLSDR);
    show_config(NULL,a);
    g_assert_cmpstr(gtk_stack_get_visible_child_name(GTK_STACK(a->hardware_stack)),==,sources[SOURCE_RTLSDR]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_FILE);
    g_assert_true(gtk_stack_get_visible_child(GTK_STACK(a->hardware_stack))==gtk_widget_get_parent(a->file_path));
    gtk_widget_hide(a->config_dialog);
    a->running=TRUE;
    show_config(NULL,a);
    g_assert_true(gtk_widget_is_visible(a->file_path));
    g_assert_true(gtk_stack_get_visible_child(GTK_STACK(a->hardware_stack))==gtk_widget_get_parent(a->file_path));
    gtk_widget_hide(a->config_dialog);
    a->running=FALSE;
    g_assert_cmpint(a->standard, ==, 2);
    g_assert_cmpint(a->sr, ==, 40000);
    g_assert_cmpfloat(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->rate_box)), ==, 250000);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->file_path)), ==, path);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->power_label)), ==, "Play file");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)), ==, "144.600000 MHz");
    g_assert_false(gtk_widget_get_sensitive(a->frequency_box));
    g_assert_false(gtk_widget_get_sensitive(a->gain_display));
    g_assert_false(gtk_widget_get_sensitive(a->offset_box));
    g_assert_false(gtk_widget_get_sensitive(a->format_box));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->file_details)), "0.004 s"));
    g_assert_true(gtk_widget_is_sensitive(a->receiver_offset_box));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),50);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)), ==, "144.600000 MHz");
    char *command=describe(a);
    g_assert_nonnull(strstr(command,"'--anchor-offset' '50000'"));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),0);
    g_assert_nonnull(strstr(command,"iq_file_to_stdout"));
    g_assert_nonnull(strstr(command,"'--sr' '40000'")); g_free(command);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->rate_box),200000);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->file_details)), "0.005 s"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->file_format),1);
    g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->format_box)), ==, 1);
    g_assert_true(g_file_set_contents(metadata,"{broken",-1,&error));
    g_assert_false(select_iq_file(a,path,&error));
    g_clear_error(&error);
    g_assert_cmpint(a->source, ==, SOURCE_FILE);
    g_assert_cmpint(a->sr, ==, 40000);
    a->source=source; a->standard=standard; a->constellation=constellation;
    a->fec=fec; a->gi=gi; a->sr=sr;
    file_selection_sync(a);
    g_free(path); g_free(metadata);
}

static gboolean close_reference(gboolean *seen, const char *title, const char *filename) {
    GList *windows=gtk_window_list_toplevels();
    for (GList *p=windows;p;p=p->next) {
        if (GTK_IS_DIALOG(p->data) && gtk_widget_get_visible(p->data) &&
            !g_strcmp0(gtk_window_get_title(GTK_WINDOW(p->data)),title)) {
            *seen=TRUE;
            GtkAllocation allocation;
            gtk_widget_get_allocation(p->data,&allocation);
            GdkMonitor *monitor=gdk_display_get_monitor_at_window(gtk_widget_get_display(p->data),gtk_widget_get_window(p->data));
            GdkRectangle work;
            g_assert_nonnull(monitor);
            gdk_monitor_get_workarea(monitor,&work);
            if (work.width<=0) work.width=1024;
            if (work.height<=0) work.height=768;
            const char *screenshot=g_getenv("LINRAD_GUI_SCREENSHOT");
            if (screenshot) {
                cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,allocation.width,allocation.height);
                cairo_t *cr=cairo_create(surface);
                gtk_widget_draw(p->data,cr);
                char *dir=g_path_get_dirname(screenshot), *path=g_build_filename(dir,filename,NULL);
                g_assert_cmpint(cairo_surface_write_to_png(surface,path),==,CAIRO_STATUS_SUCCESS);
                g_free(dir); g_free(path); cairo_destroy(cr); cairo_surface_destroy(surface);
            }
            /* The command/credits reference scrolls inside the screen bounds. */
            g_assert_cmpint(allocation.height,<=,work.height);
            g_assert_cmpint(allocation.width,<=,work.width);
            gtk_dialog_response(GTK_DIALOG(p->data),GTK_RESPONSE_CLOSE);
        }
    }
    g_list_free(windows);
    return G_SOURCE_REMOVE;
}

static gboolean close_about(gpointer data) {
    return close_reference(data,"About · Linrad DVB","about-smoke.png");
}

static gboolean close_help(gpointer data) {
    return close_reference(data,"Help · Linrad DVB","help-smoke.png");
}

static void click_menu_button(GtkWidget *button, int x, int y) {
    GdkWindow *window = gtk_button_get_event_window(GTK_BUTTON(button));
    GdkDevice *pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_window_get_display(window)));
    GdkEvent *event = gdk_event_new(GDK_ENTER_NOTIFY);
    event->crossing.window = g_object_ref(window);
    event->crossing.x = x; event->crossing.y = y;
    event->crossing.mode = GDK_CROSSING_NORMAL;
    event->crossing.detail = GDK_NOTIFY_NONLINEAR;
    gdk_event_set_device(event, pointer);
    gtk_main_do_event(event);
    gdk_event_free(event);
    /* Deliver one press/release through GTK, not the clicked signal directly. */
    for (int release = 0; release < 2; ++release) {
        event = gdk_event_new(release ? GDK_BUTTON_RELEASE : GDK_BUTTON_PRESS);
        event->button.window = g_object_ref(window);
        event->button.time = GDK_CURRENT_TIME;
        event->button.x = x; event->button.y = y;
        event->button.button = GDK_BUTTON_PRIMARY;
        event->button.state = release ? GDK_BUTTON1_MASK : 0;
        gdk_event_set_device(event, pointer);
        gtk_main_do_event(event);
        gdk_event_free(event);
    }
}

static void exercise_menu_clicks(App *a) {
    GtkWidget *top_bar = gtk_widget_get_parent(a->power_button);
    GList *controls = gtk_container_get_children(GTK_CONTAINER(top_bar));
    GtkWidget *menu = controls->data;
    g_assert_cmpstr(gtk_widget_get_name(menu), ==, "receiver-menu");
    GList *buttons = gtk_container_get_children(GTK_CONTAINER(menu));
    show_presets(NULL,a);gtk_widget_hide(a->presets_dialog);
    GtkWidget *dialogs[] = {a->config_dialog, a->mode_dialog, a->presets_dialog, a->tci_dialog};
    g_assert_cmpuint(g_list_length(buttons), ==, G_N_ELEMENTS(dialogs) + 3);
    GtkWidget *output = g_list_nth_data(buttons, 2);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(output)), ==, "Output");
    GtkPopover *popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(output));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(output), TRUE);
    g_assert_true(gtk_widget_get_visible(GTK_WIDGET(popover)));
    GtkWidget *options = gtk_bin_get_child(GTK_BIN(popover));
    GList *items = gtk_container_get_children(GTK_CONTAINER(options));
    g_assert_cmpuint(g_list_length(items), ==, 5);
    g_assert_true(g_list_nth_data(items,2) == a->information.buttons[2]);
    g_assert_true(g_list_nth_data(items,3) == a->status_endpoint_item);
    gtk_button_clicked(GTK_BUTTON(items->data));
    g_assert_true(gtk_widget_get_visible(a->renderer_dialog));
    gtk_dialog_response(GTK_DIALOG(a->renderer_dialog), GTK_RESPONSE_CLOSE);
    g_list_free(items);
    buttons = g_list_remove(buttons, output);
    g_assert_nonnull(g_list_find(buttons,a->log_menu));
    buttons=g_list_remove(buttons,a->log_menu);
    GList *spectrum_buttons=gtk_container_get_children(GTK_CONTAINER(a->iq_view.filter_controls));
    GList *fm_data=g_list_find(spectrum_buttons,a->fm_data_toggle);
    g_assert_nonnull(fm_data); g_assert_nonnull(fm_data->next);
    g_assert_true(fm_data->next->data==a->reception_button);
    g_list_free(spectrum_buttons);
    gboolean running=a->running;
    a->running=TRUE; power_refresh(a);
    gtk_button_clicked(GTK_BUTTON(a->reception_button));
    g_assert_nonnull(a->reception_dialog);
    gtk_dialog_response(GTK_DIALOG(a->reception_dialog),GTK_RESPONSE_CANCEL);
    g_assert_null(a->reception_dialog);
    a->running=running; power_refresh(a);
    g_assert_true(gtk_menu_button_get_popover(GTK_MENU_BUTTON(a->log_menu))==GTK_POPOVER(a->log_popover));
    GtkWidget *log_items[]={a->application_log_item,a->logbook_item,a->my_station_item,a->bearing_item};
    const char *log_titles[]={"Application log","RX log","My Station","Bearing"};
    for (unsigned i=0;i<G_N_ELEMENTS(log_items);++i) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->log_menu),TRUE);
        g_assert_true(gtk_widget_get_visible(a->log_popover));
        gtk_button_clicked(GTK_BUTTON(log_items[i]));
        GtkWidget *dialog=i==3 ? a->bearing_dialog : i==2 ? a->my_station_dialog : i==1 ? a->logbook_dialog : a->diagnostics_dialog;
        g_assert_true(gtk_widget_get_visible(dialog));
        g_assert_cmpstr(gtk_window_get_title(GTK_WINDOW(dialog)),==,log_titles[i]);
        gtk_dialog_response(GTK_DIALOG(dialog),GTK_RESPONSE_CLOSE);
        g_assert_false(gtk_widget_get_visible(dialog));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->log_menu),FALSE);
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(output), TRUE);
    exercise_status_endpoint(a);
    /* A missing station should explain where to set it, without a stale result. */
    show_bearing(NULL,a);
    gtk_entry_set_text(GTK_ENTRY(a->bearing_target),"JO22QK");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_distance)),==,"—");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->bearing_message)),"My Station"));
    char *previous_call=g_key_file_get_string(a->config,"logging","my_callsign",NULL);
    show_my_station(NULL,a);
    gtk_entry_set_text(GTK_ENTRY(a->my_callsign)," pe1itr/p ");
    gtk_entry_set_text(GTK_ENTRY(a->my_locator),"INVALID");
    gtk_dialog_response(GTK_DIALOG(a->my_station_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_true(gtk_widget_get_visible(a->my_station_dialog));
    g_assert_true(*gtk_label_get_text(GTK_LABEL(a->my_station_error))!=0);
    gtk_entry_set_text(GTK_ENTRY(a->my_locator)," jo21qk ");
    char *config_path=a->config_path;
    a->config_path=g_build_filename(config_path,"cannot-write.ini",NULL);
    gtk_dialog_response(GTK_DIALOG(a->my_station_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_true(gtk_widget_get_visible(a->my_station_dialog));
    char *failed_call=g_key_file_get_string(a->config,"logging","my_callsign",NULL);
    g_assert_cmpstr(failed_call,==,previous_call); g_free(failed_call); g_free(previous_call);
    g_free(a->config_path); a->config_path=config_path;
    gtk_dialog_response(GTK_DIALOG(a->my_station_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_false(gtk_widget_get_visible(a->my_station_dialog));
    /* Saving My Station refreshes an already-open Bearing window. */
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_from)),==,"JO21QK");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_distance)),==,"111 km");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_direction)),==,"0°");
    gtk_entry_set_text(GTK_ENTRY(a->bearing_target)," jo20qk ");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_distance)),==,"111 km");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_direction)),==,"180°");
    gtk_entry_set_text(GTK_ENTRY(a->bearing_target),"JO22QK49");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_direction)),==,"0°");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_distance)),==,"113 km");
    gtk_entry_set_text(GTK_ENTRY(a->bearing_target),"JO21QK");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_distance)),==,"0 km");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_direction)),==,"—");
    gtk_entry_set_text(GTK_ENTRY(a->bearing_target),"INVALID");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_distance)),==,"—");
    g_assert_true(*gtk_label_get_text(GTK_LABEL(a->bearing_message))!=0);
    gtk_entry_set_text(GTK_ENTRY(a->bearing_target),"JO22QK");
    gtk_dialog_response(GTK_DIALOG(a->bearing_dialog),GTK_RESPONSE_CLOSE);
    show_bearing(NULL,a);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->bearing_target)),==,"JO22QK");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->bearing_distance)),==,"111 km");
    gtk_dialog_response(GTK_DIALOG(a->bearing_dialog),GTK_RESPONSE_APPLY);
    g_assert_true(gtk_widget_get_visible(a->bearing_dialog));
    gtk_dialog_response(GTK_DIALOG(a->bearing_dialog),GTK_RESPONSE_CLOSE);
    GKeyFile *station_saved=g_key_file_new();
    g_assert_true(g_key_file_load_from_file(station_saved,a->config_path,0,NULL));
    char *saved_call=g_key_file_get_string(station_saved,"logging","my_callsign",NULL);
    char *saved_locator=g_key_file_get_string(station_saved,"logging","my_locator",NULL);
    g_assert_cmpstr(saved_call,==,"PE1ITR/P"); g_assert_cmpstr(saved_locator,==,"JO21QK");
    g_free(saved_call); g_free(saved_locator); g_key_file_unref(station_saved);
    show_my_station(NULL,a);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->my_callsign)),==,"PE1ITR/P");
    gtk_entry_set_text(GTK_ENTRY(a->my_callsign),"CANCELLED");
    gtk_dialog_response(GTK_DIALOG(a->my_station_dialog),GTK_RESPONSE_CANCEL);
    show_my_station(NULL,a);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->my_callsign)),==,"PE1ITR/P");
    gtk_dialog_response(GTK_DIALOG(a->my_station_dialog),GTK_RESPONSE_CANCEL);
    GtkWidget *help_menu=g_list_last(buttons)->data;
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(help_menu)),==,"Help");
    GtkPopover *help_popover=gtk_menu_button_get_popover(GTK_MENU_BUTTON(help_menu));
    GtkWidget *help_options=gtk_bin_get_child(GTK_BIN(help_popover));
    GList *help_items=gtk_container_get_children(GTK_CONTAINER(help_options));
    g_assert_cmpuint(g_list_length(help_items),==,2);
    for (unsigned i=0;i<2;++i) {
        gboolean seen=FALSE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(help_menu),TRUE);
        g_assert_true(gtk_widget_get_visible(GTK_WIDGET(help_popover)));
        g_idle_add(i ? close_about : close_help,&seen);
        gtk_button_clicked(GTK_BUTTON(g_list_nth_data(help_items,i)));
        g_assert_true(seen);
    }
    g_list_free(help_items);
    for (unsigned i = 0; i < G_N_ELEMENTS(dialogs); ++i) {
        GtkWidget *button = g_list_nth_data(buttons, i);
        for (int lower_edge = 0; lower_edge < 2; ++lower_edge) {
            gtk_window_set_focus(GTK_WINDOW(a->window), a->power_button);
            g_assert_false(gtk_widget_has_focus(button));
            GdkWindow *window = gtk_button_get_event_window(GTK_BUTTON(button));
            int x = gdk_window_get_width(window) / 2;
            int y = lower_edge ? gdk_window_get_height(window) - 3 : gdk_window_get_height(window) / 2;
            g_assert_false(gtk_widget_get_visible(dialogs[i]));
            click_menu_button(button, x, y);
            g_assert_true(gtk_widget_get_visible(dialogs[i]));
            gtk_dialog_response(GTK_DIALOG(dialogs[i]), GTK_RESPONSE_CLOSE);
            g_assert_false(gtk_widget_get_visible(dialogs[i]));
        }
    }
    g_list_free(buttons);
    g_list_free(controls);
}

static void exercise_menu_shortcuts(App *a) {
    g_assert_false(a->video_view.muted);
    for (unsigned upper=0;upper<2;++upper) {
        GdkEventKey event={.keyval=upper ? GDK_KEY_M : GDK_KEY_m};
        gboolean handled=FALSE;
        g_signal_emit_by_name(a->window,"key-press-event",&event,&handled);
        g_assert_true(handled);
        g_assert_cmpint(a->video_view.muted,==,!upper);
        g_assert_cmpint(usb_receiver_muted(a->usb_receiver),==,!upper);
        g_assert_cmpstr(gtk_frame_get_label(GTK_FRAME(a->video_view.container)),==,
            upper ? "Received video" : "Received video · Muted (M)");
        event.state=GDK_CONTROL_MASK;
        g_assert_false(tuning_key(a->window,&event,a));
        g_assert_cmpint(a->video_view.muted,==,!upper);
        g_assert_cmpint(usb_receiver_muted(a->usb_receiver),==,!upper);
    }
    const guint keys[]={GDK_KEY_i,GDK_KEY_m,GDK_KEY_r,GDK_KEY_t,GDK_KEY_l};
    GtkWidget *dialogs[]={a->config_dialog,a->mode_dialog,a->renderer_dialog,a->tci_dialog,a->diagnostics_dialog};
    gtk_window_set_focus(GTK_WINDOW(a->window),a->power_button);
    for (unsigned i=0;i<G_N_ELEMENTS(keys);++i) for (unsigned upper=0;upper<2;++upper) {
        GdkEventKey event={.keyval=upper ? gdk_keyval_to_upper(keys[i]) : keys[i]};
        /* Plain letters must not open menus (R is reserved for recovery). */
        tuning_key(a->window,&event,a);
        g_assert_false(gtk_widget_get_visible(dialogs[i]));
        event.state=GDK_MOD1_MASK;
        gboolean handled=FALSE;
        g_signal_emit_by_name(a->window,"key-press-event",&event,&handled);
        g_assert_true(handled);
        g_assert_true(gtk_widget_get_visible(dialogs[i]));
        gtk_dialog_response(GTK_DIALOG(dialogs[i]),GTK_RESPONSE_CLOSE);
        g_assert_false(gtk_widget_get_visible(dialogs[i]));
        event.state=GDK_CONTROL_MASK | GDK_MOD1_MASK;
        g_assert_false(tuning_key(a->window,&event,a));
        g_assert_false(gtk_widget_get_visible(dialogs[i]));
    }
    for (unsigned upper=0;upper<2;++upper) {
        gboolean seen=FALSE, handled=FALSE;
        GdkEventKey event={.keyval=upper ? GDK_KEY_A : GDK_KEY_a};
        g_assert_false(tuning_key(a->window,&event,a));
        event.state=GDK_MOD1_MASK;
        g_idle_add(close_about,&seen);
        g_signal_emit_by_name(a->window,"key-press-event",&event,&handled);
        g_assert_true(handled); g_assert_true(seen);
    }
}

static gboolean usb_preview(gpointer data) {
    App *a=data;
    /* Stop or panel changes can queue a resize in the same timer iteration. */
    GtkRequisition minimum, natural;
    GtkAllocation allocation;
    gtk_widget_get_preferred_size(a->window, &minimum, &natural);
    gtk_widget_get_allocation(a->window, &allocation);
    gtk_widget_size_allocate(a->window, &allocation);
    int width=gtk_widget_get_allocated_width(a->window), height=gtk_widget_get_allocated_height(a->window);
    cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,width,height);
    cairo_t *cr=cairo_create(surface);
    gtk_widget_draw(a->window,cr);
    char *dir=g_path_get_dirname(g_getenv("LINRAD_GUI_SCREENSHOT"));
    char *path=g_build_filename(dir,a->iq_view.monitor_mode==MONITOR_FM ? "fm-smoke.png" : "usb-smoke.png",NULL);
    g_assert_cmpint(cairo_surface_write_to_png(surface,path),==,CAIRO_STATUS_SUCCESS);
    g_free(dir); g_free(path); cairo_destroy(cr); cairo_surface_destroy(surface);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->usb_toggle),FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fm_toggle),FALSE);
    return G_SOURCE_REMOVE;
}

static void exercise_usb_clicks(App *a, gboolean enabled) {
    monitor_tick(a);
    double left=65, right=gtk_widget_get_allocated_width(a->iq_view.area)-40;
    double height=gtk_widget_get_allocated_height(a->iq_view.area);
    GdkEventButton click={.type=GDK_BUTTON_PRESS,.button=1,.y=height-45};
    double source_frequency=g_key_file_get_double(a->config,"linrad","frequency",NULL);
    for (unsigned i=0;i<2;++i) {
        double fraction=i ? .75 : .25;
        click.x=left+fraction*(right-left);
        double before=usb_receiver_frequency(a->usb_receiver);
        gboolean handled=FALSE;
        g_signal_emit_by_name(a->iq_view.area,"button-press-event",&click,&handled);
        g_assert_cmpint(handled,==,enabled);
        double expected=enabled ? round(a->iq_view.center+(fraction-.5)*a->iq_view.rate) : before;
        g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,expected);
        g_assert_cmpfloat(a->iq_view.usb_frequency,==,expected);
        g_assert_cmpfloat(g_key_file_get_double(a->config,"linrad","frequency",NULL),==,source_frequency);
    }
    double before=usb_receiver_frequency(a->usb_receiver);
    click.x=left-1;
    g_assert_false(usb_spectrum_clicked(a->iq_view.area,&click,a));
    click.x=(left+right)/2; click.y=10; /* Waterfall is not the spectrum. */
    g_assert_false(usb_spectrum_clicked(a->iq_view.area,&click,a));
    click.y=height-10; /* Frequency axis. */
    g_assert_false(usb_spectrum_clicked(a->iq_view.area,&click,a));
    click.y=height-45; click.button=3;
    g_assert_false(usb_spectrum_clicked(a->iq_view.area,&click,a));
    click.button=1; click.state=GDK_CONTROL_MASK;
    g_assert_false(usb_spectrum_clicked(a->iq_view.area,&click,a));
    click.state=0; click.x=right;
    /* The 3 kHz USB passband must still fit within the captured spectrum. */
    g_assert_cmpint(usb_spectrum_clicked(a->iq_view.area,&click,a),==,enabled);
    g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before);
}

static void exercise_fm(App *a) {
    GPid source=a->stages[0].pid, decoder=a->stages[1].pid;
    double frequency=g_key_file_get_double(a->config,"linrad","frequency",NULL);
    double rate=g_key_file_get_double(a->config,"linrad","sample_rate",NULL);
    double bandwidth=g_key_file_get_double(a->config,"linrad","filter_bandwidth",NULL);
    GList *buttons=gtk_container_get_children(GTK_CONTAINER(a->iq_view.filter_controls));
    GList *fm=g_list_find(buttons,a->fm_toggle);
    g_assert_nonnull(fm); g_assert_nonnull(fm->prev); g_assert_true(fm->prev->data==a->usb_toggle);
    g_list_free(buttons);
    GdkEventKey key={.keyval=GDK_KEY_f,.state=GDK_CONTROL_MASK};
    g_assert_false(tuning_key(a->window,&key,a)); key.state=0;
    g_assert_true(tuning_key(a->window,&key,a));
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_toggle)));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
    g_assert_cmpint(usb_receiver_mode(a->usb_receiver),==,MONITOR_FM);
    g_assert_cmpint(a->iq_view.monitor_mode,==,MONITOR_FM);
    double before=usb_receiver_frequency(a->usb_receiver);
    key.keyval=GDK_KEY_Page_Down; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before+2500);
    key.keyval=GDK_KEY_Page_Up; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before);
    exercise_usb_clicks(a,TRUE);
    key.keyval=GDK_KEY_m; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_true(usb_receiver_muted(a->usb_receiver));
    key.keyval=GDK_KEY_u; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_true(usb_receiver_running(a->usb_receiver));
    g_assert_cmpint(usb_receiver_mode(a->usb_receiver),==,MONITOR_USB);
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_toggle)));
    g_assert_true(usb_receiver_muted(a->usb_receiver));
    /* Reject FM if the IQ source is too narrow, keeping USB selected. */
    g_key_file_set_double(a->config,"linrad","sample_rate",8138);
    key.keyval=GDK_KEY_F; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_toggle)));
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
    g_assert_cmpint(usb_receiver_mode(a->usb_receiver),==,MONITOR_USB);
    g_key_file_set_double(a->config,"linrad","sample_rate",rate);
    g_assert_true(tuning_key(a->window,&key,a));
    g_assert_cmpint(usb_receiver_mode(a->usb_receiver),==,MONITOR_FM);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
    /* DATA is exclusive too, retains mute and has symmetric 20 kHz tuning. */
    key.keyval=GDK_KEY_d; key.state=GDK_CONTROL_MASK;
    g_assert_false(tuning_key(a->window,&key,a)); key.state=0;
    g_assert_true(tuning_key(a->window,&key,a));
    g_assert_cmpint(usb_receiver_mode(a->usb_receiver),==,MONITOR_FM_DATA);
    g_assert_cmpint(a->iq_view.monitor_mode,==,MONITOR_FM_DATA);
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_data_toggle)));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_toggle)));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
    g_assert_true(usb_receiver_muted(a->usb_receiver));
    before=usb_receiver_frequency(a->usb_receiver);
    key.keyval=GDK_KEY_Page_Up; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before-2500);
    key.keyval=GDK_KEY_Page_Down; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before);
    exercise_usb_clicks(a,TRUE);
    key.keyval=GDK_KEY_D; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_false(usb_receiver_running(a->usb_receiver));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_data_toggle)));
    key.keyval=GDK_KEY_u; g_assert_true(tuning_key(a->window,&key,a));
    key.keyval=GDK_KEY_d; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
    key.keyval=GDK_KEY_f; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_data_toggle)));
    /* Voice FM fits a 16 kHz source, DATA must reject that transition. */
    g_key_file_set_double(a->config,"linrad","sample_rate",16000);
    key.keyval=GDK_KEY_d; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_data_toggle)));
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_toggle)));
    g_assert_cmpint(usb_receiver_mode(a->usb_receiver),==,MONITOR_FM);
    g_key_file_set_double(a->config,"linrad","sample_rate",rate);
    key.keyval=GDK_KEY_M; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_false(usb_receiver_muted(a->usb_receiver));
    key.keyval=GDK_KEY_F; g_assert_true(tuning_key(a->window,&key,a));
    g_assert_false(usb_receiver_running(a->usb_receiver));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->fm_toggle)));
    g_assert_cmpint(a->stages[0].pid,==,source); g_assert_cmpint(a->stages[1].pid,==,decoder);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"linrad","frequency",NULL),==,frequency);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"linrad","filter_bandwidth",NULL),==,bandwidth);
}

static void exercise_pcm_udp(App *a) {
    GPid source=a->stages[0].pid, decoder=a->stages[1].pid;
    g_assert_true(gtk_widget_is_ancestor(a->pcm_udp_enabled,a->tci_dialog));
    g_assert_false(usb_receiver_pcm_udp_enabled(a->usb_receiver));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fm_data_toggle),TRUE);
    gtk_entry_set_text(GTK_ENTRY(a->pcm_udp_host),"invalid address");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->pcm_udp_enabled),TRUE);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->pcm_udp_enabled)));
    g_assert_false(usb_receiver_pcm_udp_enabled(a->usb_receiver));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->status)),"PCM UDP"));
    g_assert_true(usb_receiver_running(a->usb_receiver));
    gtk_entry_set_text(GTK_ENTRY(a->pcm_udp_host),"127.0.0.1");
    /* Exercise a custom destination and an enable while already receiving. */
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->pcm_udp_port),7356);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->pcm_udp_enabled),TRUE);
    g_assert_true(usb_receiver_pcm_udp_enabled(a->usb_receiver));
    g_assert_false(gtk_widget_get_sensitive(a->pcm_udp_host));
    g_assert_false(gtk_widget_get_sensitive(a->pcm_udp_port));
    g_assert_true(g_key_file_get_boolean(a->config,"usb","pcm_udp_enabled",NULL));
    save_settings(a);
    App restored={.window=a->window,.config=g_key_file_new(),.usb_receiver=usb_receiver_new(NULL)};
    g_assert_nonnull(restored.usb_receiver);
    g_assert_true(g_key_file_load_from_file(restored.config,a->config_path,G_KEY_FILE_NONE,NULL));
    create_tci(&restored,NULL);
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(restored.pcm_udp_enabled)));
    g_assert_true(usb_receiver_pcm_udp_enabled(restored.usb_receiver));
    g_assert_false(usb_receiver_running(restored.usb_receiver));
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(restored.pcm_udp_host)),==,"127.0.0.1");
    g_assert_cmpint(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(restored.pcm_udp_port)),==,7356);
    gtk_widget_destroy(restored.tci_dialog);
    usb_receiver_free(restored.usb_receiver); g_key_file_unref(restored.config);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fm_toggle),TRUE);
    g_assert_true(usb_receiver_pcm_udp_enabled(a->usb_receiver));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fm_toggle),FALSE);
    g_assert_false(usb_receiver_running(a->usb_receiver));
    g_assert_true(usb_receiver_pcm_udp_enabled(a->usb_receiver)); /* Armed for next start. */
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->pcm_udp_enabled),FALSE);
    g_assert_false(usb_receiver_pcm_udp_enabled(a->usb_receiver));
    g_assert_true(gtk_widget_get_sensitive(a->pcm_udp_host));
    g_assert_true(gtk_widget_get_sensitive(a->pcm_udp_port));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->pcm_udp_port),7355);
    save_settings(a);
    g_assert_cmpint(a->stages[0].pid,==,source); g_assert_cmpint(a->stages[1].pid,==,decoder);
}

static void exercise_usb(App *a) {
    g_assert_nonnull(a->usb_receiver);
    g_assert_true(gtk_widget_get_parent(a->usb_toggle)==a->iq_view.filter_controls);
    g_assert_true(gtk_widget_is_ancestor(a->usb_port,a->tci_dialog));
    GList *buttons=gtk_container_get_children(GTK_CONTAINER(a->iq_view.filter_controls));
    GList *usb=g_list_find(buttons,a->usb_toggle);
    g_assert_nonnull(usb); g_assert_nonnull(usb->prev);
    g_assert_true(usb->prev->data==a->bonding_button);
    g_assert_nonnull(usb->prev->prev);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(usb->prev->prev->data)),==,"Teletext");
    g_list_free(buttons);
    GPid source=a->stages[0].pid, decoder=a->stages[1].pid;
    double frequency=g_key_file_get_double(a->config,"linrad","frequency",NULL);
    double bandwidth=g_key_file_get_double(a->config,"linrad","filter_bandwidth",NULL);
    g_key_file_set_string(a->config,"usb","audio_device","null");
    int fd=socket(AF_INET,SOCK_STREAM,0);
    struct sockaddr_in address={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    g_assert_cmpint(bind(fd,(struct sockaddr *)&address,sizeof(address)),==,0);
    socklen_t length=sizeof(address);
    g_assert_cmpint(getsockname(fd,(struct sockaddr *)&address,&length),==,0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->usb_port),ntohs(address.sin_port));
    /* A busy port must only reject USB, leaving the running DVB pipeline intact. */
    GdkEventKey event={.keyval=GDK_KEY_u};
    g_assert_true(tuning_key(a->window,&event,a));
    g_assert_false(usb_receiver_running(a->usb_receiver));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->usb_toggle)));
    gboolean control_enabled=g_key_file_get_boolean(a->config,"status","control",NULL);
    g_key_file_set_boolean(a->config,"status","control",TRUE);
    const char *error=NULL;
    g_assert_false(usb_receiver_fm_squelch(a->usb_receiver));
    g_assert_cmpstr(network_control(a,"monitor/squelch/on",&error),==,"200 OK");
    g_assert_true(usb_receiver_fm_squelch(a->usb_receiver));
    g_assert_cmpstr(network_control(a,"monitor/squelch/5",&error),==,"400 Bad Request");
    g_assert_cmpstr(network_control(a,"monitor/usb",&error),==,"409 Conflict");
    g_assert_false(usb_receiver_tci_only(a->usb_receiver));
    close(fd);
    gboolean video_muted=a->video_view.muted;
    const char *commands[]={"monitor/usb","monitor/fm","monitor/fm-data","monitor/fm-data"};
    for (unsigned i=0;i<G_N_ELEMENTS(commands);++i) {
        g_assert_cmpstr(network_control(a,commands[i],&error),==,"200 OK");
        g_assert_true(usb_receiver_running(a->usb_receiver));
        g_assert_true(usb_receiver_tci_only(a->usb_receiver));
        g_assert_cmpint(a->video_view.muted,==,video_muted);
    }
    event.keyval=GDK_KEY_m;
    for (int i=0;i<2;++i) {
        g_assert_true(tuning_key(a->window,&event,a));
        g_assert_true(usb_receiver_tci_only(a->usb_receiver));
    }
    g_assert_cmpstr(network_control(a,"monitor/off",&error),==,"200 OK");
    g_assert_cmpstr(network_control(a,"monitor/off",&error),==,"200 OK");
    g_assert_false(usb_receiver_tci_only(a->usb_receiver));
    g_assert_false(usb_receiver_running(a->usb_receiver));
    g_assert_true(usb_receiver_fm_squelch(a->usb_receiver));
    g_assert_cmpstr(network_control(a,"monitor/squelch/off",&error),==,"200 OK");
    g_assert_false(usb_receiver_fm_squelch(a->usb_receiver));
    g_key_file_set_boolean(a->config,"status","control",control_enabled);
    for (unsigned upper=0;upper<2;++upper) {
        event.keyval=upper ? GDK_KEY_U : GDK_KEY_u;
        g_assert_true(tuning_key(a->window,&event,a));
        g_assert_cmpint(usb_receiver_running(a->usb_receiver),==,!upper);
        g_assert_cmpint(a->iq_view.usb_enabled,==,!upper);
        g_assert_cmpint(gtk_widget_get_sensitive(a->usb_port),==,upper);
        exercise_usb_clicks(a,!upper);
        event.state=GDK_CONTROL_MASK;
        g_assert_false(tuning_key(a->window,&event,a)); event.state=0;
        g_assert_true(a->running); g_assert_false(a->stopping);
        g_assert_cmpint(a->stages[0].pid,==,source);
        g_assert_cmpint(a->stages[1].pid,==,decoder);
    }
    g_assert_true(usb_receiver_tune(a->usb_receiver,frequency+1000));
    g_assert_false(usb_receiver_tune(a->usb_receiver,frequency+1e9));
    g_assert_cmpfloat(g_key_file_get_double(a->config,"linrad","frequency",NULL),==,frequency);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"linrad","filter_bandwidth",NULL),==,bandwidth);
    GtkWidget *focus=gtk_window_get_focus(GTK_WINDOW(a->window));
    monitor_tick(a);
    const guint usb_keys[]={GDK_KEY_Page_Up,GDK_KEY_Page_Down,GDK_KEY_KP_Page_Up,GDK_KEY_KP_Page_Down};
    for (unsigned i=0;i<G_N_ELEMENTS(usb_keys);++i) {
        gtk_window_set_focus(GTK_WINDOW(a->window),i<2 ? a->power_button : a->usb_toggle);
        double before=usb_receiver_frequency(a->usb_receiver);
        event.keyval=usb_keys[i];
        g_assert_true(tuning_key(a->window,&event,a));
        g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before+(i%2 ? 100 : -100));
        event.state=GDK_CONTROL_MASK;
        g_assert_false(tuning_key(a->window,&event,a)); event.state=0;
        g_assert_cmpint(a->stages[0].pid,==,source);
        g_assert_cmpint(a->stages[1].pid,==,decoder);
        g_assert_cmpfloat(g_key_file_get_double(a->config,"linrad","frequency",NULL),==,frequency);
    }
    int source_index=a->source;
    a->source=1; /* Up/down must still send hardware gain with the USB button focused. */
    double gain=g_key_file_get_double(a->config,"hackrf","gain",NULL);
    g_key_file_set_double(a->config,"hackrf","gain",44);
    int control[2], saved_tune_fd=a->tune_fd;
    g_assert_cmpint(pipe(control),==,0); a->tune_fd=control[1];
    gtk_window_set_focus(GTK_WINDOW(a->window),a->usb_toggle);
    double before=usb_receiver_frequency(a->usb_receiver);
    event.keyval=GDK_KEY_Up;
    g_assert_true(tuning_key(a->window,&event,a));
    char command[64]={0};
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"gain 52.0\n");
    event.keyval=GDK_KEY_Down;
    g_assert_true(tuning_key(a->window,&event,a));
    memset(command,0,sizeof(command));
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"gain 44.0\n");
    g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before);
    close(control[0]); close(control[1]); a->tune_fd=saved_tune_fd;
    g_key_file_set_double(a->config,"hackrf","gain",gain);
    a->source=source_index;
    event.keyval=GDK_KEY_Up;
    g_assert_false(tuning_key(a->window,&event,a));
    g_assert_cmpfloat(usb_receiver_frequency(a->usb_receiver),==,before);
    monitor_tick(a);
    g_assert_cmpfloat(a->iq_view.usb_frequency,==,before);
    gtk_window_set_focus(GTK_WINDOW(a->window),focus);
    exercise_fm(a);
    exercise_pcm_udp(a);
    if (g_getenv("LINRAD_GUI_SCREENSHOT")) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->fm_toggle),TRUE);
        g_timeout_add(80,usb_preview,a);
    }
}

static void exercise_screenshot(App *a, guint key, const char *suffix) {
    /* Settle pending layout changes before sending a real window key event. */
    GtkRequisition minimum, natural;
    gtk_widget_get_preferred_size(a->window, &minimum, &natural);
    GtkAllocation allocation = {0, 0, 1280, 900};
    gtk_widget_size_allocate(a->window, &allocation);
    GdkEventKey event = {.keyval=key};
    gboolean handled = FALSE;
    g_signal_emit_by_name(a->window, "key-press-event", &event, &handled);
    g_assert_true(handled);
    const char *message = gtk_label_get_text(GTK_LABEL(a->status));
    g_assert_true(g_str_has_prefix(message, "Screenshot saved: "));
    const char *path = message + strlen("Screenshot saved: ");
    g_assert_true(g_str_has_suffix(path, suffix));
    char *name = g_path_get_basename(path);
    g_assert_true(g_regex_match_simple("^linrad-dvb-[0-9]{8}T[0-9]{6}\\.[0-9]{6}Z-", name, 0, 0));
    g_free(name);
    GdkPixbuf *png = gdk_pixbuf_new_from_file(path, NULL);
    g_assert_nonnull(png);
    int scale = gtk_widget_get_scale_factor(a->window);
    g_assert_cmpint(gdk_pixbuf_get_width(png), ==, allocation.width * scale);
    g_assert_cmpint(gdk_pixbuf_get_height(png), ==, allocation.height * scale);
    g_object_unref(png);
    event.state = GDK_CONTROL_MASK;
    g_assert_false(tuning_key(a->window, &event, a));
}

static void exercise_scatter_view(App *a) {
    g_assert_false(gtk_widget_get_visible(a->scatter_view.frame));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box), TRUE);
    g_assert_false(gtk_widget_get_visible(a->programs.frame));
    g_assert_true(gtk_widget_get_visible(a->scatter_view.frame));
    g_assert_true(gtk_widget_get_parent(a->scatter_view.frame) ==
                  gtk_widget_get_parent(gtk_widget_get_parent(a->video_view.container)));
    ScatterBackend sample = {0};
    g_mutex_init(&sample.mutex);
    const guint8 rgb[] = {255,0,0, 0,255,0, 0,0,255, 255,255,255};
    sample.image = g_bytes_new(rgb, sizeof(rgb));
    sample.width = sample.height = 2; sample.stride = 6;
    sample.status.phase = SF_IMAGE_READY; sample.status.progress_percent = 100;
    g_strlcpy(sample.status.provider_name, "PE1ITR", sizeof(sample.status.provider_name));
    g_strlcpy(sample.status.service_name, "Recovered test card", sizeof(sample.status.service_name));
    scatter_view_tick(&a->scatter_view, &sample);
    g_assert_nonnull(a->scatter_view.image);
    g_assert_cmpfloat(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(a->scatter_view.progress)), ==, 1);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->scatter_view.provider)), ==, "Provider: PE1ITR");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->scatter_view.service)), ==, "Service: Recovered test card");
    /* The view retains its own image reference after the snapshot is freed. */
    g_bytes_unref(sample.image); g_mutex_clear(&sample.mutex);
    GtkAllocation allocation = {0, 0, 1600, 900};
    gtk_widget_size_allocate(a->window, &allocation);
    const char *screenshot = g_getenv("LINRAD_GUI_SCREENSHOT");
    if (screenshot) {
        cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1600, 900);
        cairo_t *cr = cairo_create(surface); gtk_widget_draw(a->window, cr);
        char *dir = g_path_get_dirname(screenshot), *path = g_build_filename(dir, "scatter-smoke.png", NULL);
        g_assert_cmpint(cairo_surface_write_to_png(surface, path), ==, CAIRO_STATUS_SUCCESS);
        g_free(path); g_free(dir); cairo_destroy(cr); cairo_surface_destroy(surface);
    }
    scatter_view_reset(&a->scatter_view);
    g_assert_null(a->scatter_view.image);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box), FALSE);
    g_assert_false(gtk_widget_get_visible(a->scatter_view.frame));
    g_assert_true(gtk_widget_get_visible(a->programs.frame));
}

static void record_program(guint16 service, gpointer data) {
    guint16 *chosen = data; *chosen = service;
}

static void exercise_programs(App *a, const TsInfoSnapshot *snapshot) {
    ProgramView *v = &a->programs;
    guint16 chosen = 0;
    v->select = record_program; v->data = &chosen;
    program_view_update(v, snapshot, 1, TRUE);
    g_assert_cmpuint(v->count, ==, 2);
    g_assert_cmpuint(chosen, ==, 0); /* Discovery must not simulate a click. */
    GtkListBoxRow *row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(v->list), 1);
    gtk_list_box_select_row(GTK_LIST_BOX(v->list), row);
    g_assert_cmpuint(chosen, ==, 2);
    TsInfoSnapshot renamed = *snapshot;
    g_strlcpy(renamed.services[1].name, "Second program", sizeof(renamed.services[1].name));
    chosen = 0;
    program_view_update(v, &renamed, 2, TRUE);
    g_assert_cmpuint(chosen, ==, 0);
    row = gtk_list_box_get_selected_row(GTK_LIST_BOX(v->list));
    g_assert_cmpint(gtk_list_box_row_get_index(row), ==, 1);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(gtk_bin_get_child(GTK_BIN(row)))), ==, "Second program");
    /* Information popups may select a different service without relabelling playback. */
    renamed.selected = 1;
    program_view_update(v, &renamed, 2, FALSE);
    g_assert_false(gtk_widget_is_sensitive(v->list));
    gtk_list_box_select_row(GTK_LIST_BOX(v->list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(v->list), 0));
    g_assert_cmpuint(chosen, ==, 0);
    program_view_update(v, &renamed, 2, TRUE);
    const char *screenshot = g_getenv("LINRAD_GUI_SCREENSHOT");
    if (screenshot) {
        GtkAllocation allocation = {0, 0, 1600, 900}; gtk_widget_size_allocate(a->window, &allocation);
        cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1600, 900);
        cairo_t *cr = cairo_create(surface); gtk_widget_draw(a->window, cr);
        char *dir = g_path_get_dirname(screenshot), *path = g_build_filename(dir, "programs-smoke.png", NULL);
        g_assert_cmpint(cairo_surface_write_to_png(surface, path), ==, CAIRO_STATUS_SUCCESS);
        g_free(path); g_free(dir); cairo_destroy(cr); cairo_surface_destroy(surface);
    }
    program_view_update(v, &(TsInfoSnapshot){0}, 0, FALSE);
    g_assert_cmpuint(v->count, ==, 0);
    g_assert_null(gtk_list_box_get_selected_row(GTK_LIST_BOX(v->list)));
    g_assert_cmpuint(chosen, ==, 0);
    v->select = select_program; v->data = a;
}

static void exercise_reception_log(App *a, TsInfoBackend *backend, const TsInfoSnapshot *snapshot) {
    App test=*a;
    /* The fixture owns its diagnostic buffers, independently of the live app. */
    test.status_message=NULL;test.status_log=NULL;test.status_http=NULL;
    test.config=g_key_file_new();
    g_key_file_set_string(test.config,"logging","my_callsign","PE1ITR/P");
    g_key_file_set_string(test.config,"logging","my_locator","JO21QK");
    test.running=TRUE; test.stopping=FALSE; test.source=2; test.standard=3;
    test.sr=8000000;
    test.decoder_view.status_time=g_get_monotonic_time();
    test.decoder_view.status.locks=DECODER_FEC;
    g_strlcpy(test.decoder_view.status.fec,"3/5",sizeof(test.decoder_view.status.fec));
    test.reception_dialog=NULL;
    ScatterBackend scatter={.information=backend};
    test.scatter_backend=&scatter;
    g_key_file_set_double(test.config,"b210","frequency",28000000);
    g_key_file_set_double(test.config,"b210","lo_offset",408000000);
    g_key_file_set_double(test.config,"b210","receiver_offset",125000);
    char *path=g_build_filename(a->directory,"reception-log.csv",NULL);
    show_reception_log(NULL,&test);
    g_assert_nonnull(test.reception_dialog);
    g_assert_null(gtk_window_get_transient_for(GTK_WINDOW(test.reception_dialog)));
    g_assert_false(gtk_window_get_modal(GTK_WINDOW(test.reception_dialog)));
    ReceptionEntry *entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    g_assert_cmpstr(entry->mode,==,"DVB-T2");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_MY_CALLSIGN])),==,"PE1ITR/P");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_MY_LOCATOR])),==,"JO21QK");
    g_assert_cmpstr(entry->symbol_rate,==,"");
    g_assert_cmpstr(entry->bandwidth,==,"8000000");
    g_assert_cmpstr(entry->fec,==,"3/5");
    g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(GTK_SPIN_BUTTON(entry->frequency)),436.0,.0000001);
    for (unsigned i=0;i<snapshot->count;++i) if (snapshot->services[i].id==snapshot->selected) {
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->service)),==,snapshot->services[i].name);
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->provider)),==,snapshot->services[i].provider);
    }
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_CANCEL);
    g_assert_null(test.reception_dialog);
    g_assert_false(g_file_test(path,G_FILE_TEST_EXISTS));

    show_reception_log(NULL,&test);
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    gtk_entry_set_text(GTK_ENTRY(entry->service),"Test, \"TV\" é");
    gtk_entry_set_text(GTK_ENTRY(entry->provider),"Provider, one");
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_HIS_CALLSIGN]),"PA0TV");
    GtkEntry *code=GTK_ENTRY(entry->fields[LOG_ATV_RX_CODE]);
    GtkGrid *grid=GTK_GRID(gtk_widget_get_parent(GTK_WIDGET(code)));
    GtkLabel *sum=GTK_LABEL(gtk_grid_get_child_at(grid,2,4));
    g_assert_cmpstr(gtk_label_get_text(sum),==,"");
    gtk_entry_set_text(code,"0000");
    g_assert_cmpstr(gtk_label_get_text(sum),==,"Som: 0");
    gtk_entry_set_text(code,"9999");
    g_assert_cmpstr(gtk_label_get_text(sum),==,"Som: 36");
    gtk_entry_set_text(code,"999");
    g_assert_cmpstr(gtk_label_get_text(sum),==,"");
    gtk_entry_set_text(code,"12X4");
    g_assert_cmpstr(gtk_label_get_text(sum),==,"");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_nonnull(test.reception_dialog);
    gtk_entry_set_text(code,"0042");
    g_assert_cmpstr(gtk_label_get_text(sum),==,"Som: 6");
    gtk_entry_set_text(GTK_ENTRY(entry->points),"1234");
    gtk_combo_box_set_active(GTK_COMBO_BOX(entry->direction),1);
    /* Later settings must not change the captured station, frequency or mode. */
    g_key_file_set_string(test.config,"logging","my_callsign","PA0NEW");
    g_key_file_set_string(test.config,"logging","my_locator","JO22AA");
    g_key_file_set_double(test.config,"b210","frequency",144000000);
    test.standard=0;
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_null(test.reception_dialog);
    GError *error=NULL;
    g_assert_true(reception_log_append(path,(char *[]){"2026-11-06T12:34:56.000000Z","227360000",
        "DAB service","Provider\nTwo","DAB+","12:03; 21:07","rtlsdr","","1536000","","","","","","","","","","","","","","",NULL},&error));
    g_assert_no_error(error);

    show_logbook(NULL,&test);
    g_assert_cmpint(gtk_tree_model_iter_n_children(GTK_TREE_MODEL(test.logbook_store),NULL),==,2);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(test.logbook_store),LOGBOOK_FREQUENCY,GTK_SORT_ASCENDING);
    GtkTreeIter station_iter;
    GtkTreeModel *model=GTK_TREE_MODEL(test.logbook_store);
    const char *stations[]={"DAB service","PA0TV"};
    for (int i=0;i<2;++i) {
        char *station=NULL;
        g_assert_true(gtk_tree_model_iter_nth_child(model,&station_iter,NULL,i));
        gtk_tree_model_get(model,&station_iter,LOGBOOK_STATION,&station,-1);
        g_assert_cmpstr(station,==,stations[i]);
        g_free(station);
    }
    GtkTreeSelection *selection=gtk_tree_view_get_selection(GTK_TREE_VIEW(test.logbook_view));
    /* Sorted row 1 is file row 0. Edit it while the receiver is stopped. */
    test.running=FALSE;
    GtkTreePath *second=gtk_tree_path_new_from_indices(1,-1);
    gtk_tree_view_row_activated(GTK_TREE_VIEW(test.logbook_view),second,
        gtk_tree_view_get_column(GTK_TREE_VIEW(test.logbook_view),0));
    gtk_tree_path_free(second);
    g_assert_nonnull(test.reception_dialog);
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    g_assert_cmpint(entry->edit_index,==,0);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_ATV_RX_CODE])),==,"0042");
    grid=GTK_GRID(gtk_widget_get_parent(entry->fields[LOG_ATV_RX_CODE]));
    sum=GTK_LABEL(gtk_grid_get_child_at(grid,2,4));
    g_assert_cmpstr(gtk_label_get_text(sum),==,"Som: 6");
    gtk_entry_set_text(GTK_ENTRY(entry->points),"4321");
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_FEC]),"2/3");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_null(test.reception_dialog);
    test.running=TRUE;
    g_assert_cmpint(gtk_tree_model_iter_n_children(GTK_TREE_MODEL(test.logbook_store),NULL),==,2);
    GtkTreePath *first=gtk_tree_path_new_from_indices(0,-1);
    gtk_tree_selection_select_path(selection,first); gtk_tree_path_free(first);
    GPtrArray *selected=logbook_rows(&test,TRUE), *all=logbook_rows(&test,FALSE);
    g_assert_cmpuint(selected->len,==,1);
    g_assert_cmpstr(((char **)selected->pdata[0])[LOG_TII],==,"12:03; 21:07");
    char *export_path=g_build_filename(a->directory,"selected.adi",NULL);
    g_assert_true(reception_log_export(export_path,path,selected,&error));
    g_assert_no_error(error); g_free(export_path);
    export_path=g_build_filename(a->directory,"all.adi",NULL);
    g_assert_true(reception_log_export(export_path,path,all,&error));
    g_assert_no_error(error); g_free(export_path);
    g_assert_false(reception_log_export(path,path,all,&error));
    g_assert_error(error,G_FILE_ERROR,G_FILE_ERROR_INVAL); g_clear_error(&error);
    g_ptr_array_unref(selected); g_ptr_array_unref(all);
    /* Manual entry from an empty log works with the receiver stopped. */
    test.running=FALSE;
    g_key_file_set_string(test.config,"logging","file","manual.csv");
    g_autofree char *contests=g_build_filename(a->directory,"manual.csv.contests.ini",NULL);
    g_assert_true(g_file_set_contents(contests,"[fixture]\nname=Test edition\nstart=2026-01-03T00:00:00Z\n"
        "end=2026-01-08T00:00:00Z\n70cm=0123\n23cm=0456\nmy_callsign=PE1ITR/P\nmy_locator=JO21QK\n",-1,NULL));
    logbook_refresh(&test);
    GtkWidget *manual=gtk_dialog_get_widget_for_response(GTK_DIALOG(test.logbook_dialog),5);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(manual)),==,"Add Manual");
    test.standard=3; test.sr=8000000;
    gtk_button_clicked(GTK_BUTTON(manual));
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_SYMBOL_RATE])),==,"");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_BANDWIDTH])),==,"8000000");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_FEC])),==,"auto");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_CANCEL);
    test.standard=1; test.fec=2; test.sr=333000;
    g_key_file_set_double(test.config,"b210","frequency",28000000);
    g_key_file_set_double(test.config,"dvbs2","tune_shift_hz",125000);
    gtk_button_clicked(GTK_BUTTON(manual));
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    g_assert_cmpfloat_with_epsilon(gtk_spin_button_get_value(GTK_SPIN_BUTTON(entry->frequency)),436.125,.000001);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_MODE])),==,"DVB-S2");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_SYMBOL_RATE])),==,"333000");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_FEC])),==,"3/4");
    grid=GTK_GRID(gtk_widget_get_parent(entry->fields[LOG_HIS_CALLSIGN]));
    g_assert_true(gtk_grid_get_child_at(grid,1,4)==entry->fields[LOG_ATV_RX_CODE]);
    g_assert_true(gtk_grid_get_child_at(grid,1,1)==entry->fields[LOG_HIS_LOCATOR]);
    grid=GTK_GRID(gtk_widget_get_parent(entry->fields[LOG_MY_CALLSIGN]));
    g_assert_true(gtk_grid_get_child_at(grid,1,0)==entry->fields[LOG_MY_CALLSIGN]);
    g_assert_true(gtk_grid_get_child_at(grid,1,1)==entry->fields[LOG_MY_LOCATOR]);
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_HIS_LOCATOR]),"jo21aa");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_HIS_LOCATOR])),==,"JO21AA");
    const char *initial=gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_TIME]));
    GDateTime *prefilled=g_date_time_new_from_iso8601(initial,NULL);
    g_assert_nonnull(prefilled);
    g_assert_cmpint(g_date_time_get_utc_offset(prefilled),==,0);
    g_assert_cmpint(llabs(g_get_real_time()/G_USEC_PER_SEC-g_date_time_to_unix(prefilled)),<=,5);
    g_date_time_unref(prefilled);
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_TIME]),"2026-01-03T04:05:06Z");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(entry->frequency),437.0);
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_MODE]),"DVB-S");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_HIS_REPORT])),==,"B");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_MY_REPORT])),==,"B");
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_MY_REPORT]),"B6");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(entry->error)),"My report"));
    const char *exchange[]={"PA0ABC/P","B0","007","B5","001"};
    for (unsigned i=0;i<G_N_ELEMENTS(exchange);++i)
        gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_HIS_CALLSIGN+i]),exchange[i]);
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_HIS_REPORT]),"0");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_null(test.reception_dialog);
    all=logbook_rows(&test,FALSE);
    g_assert_cmpuint(all->len,==,1);
    char **manual_row=g_ptr_array_index(all,0);
    g_assert_cmpstr(manual_row[LOG_TIME],==,"2026-01-03T04:05:06.000000Z");
    g_assert_cmpstr(manual_row[LOG_SOURCE],==,"manual");
    for (unsigned i=0;i<G_N_ELEMENTS(exchange);++i)
        g_assert_cmpstr(manual_row[LOG_HIS_CALLSIGN+i],==,exchange[i]);
    g_ptr_array_unref(all);
    gtk_button_clicked(GTK_BUTTON(manual));
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    GtkEntry *serial=GTK_ENTRY(entry->fields[LOG_MY_SERIAL]);
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_TIME]),"2026-01-10T04:05:06Z");
    g_assert_cmpstr(gtk_entry_get_text(serial),==,"");
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_TIME]),"2026-01-04T10:05:06Z");
    g_assert_cmpstr(gtk_entry_get_text(serial),==,"002");
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_TIME]),"2026-01-04T10:05:05Z");
    g_assert_cmpstr(gtk_entry_get_text(serial),==,"002");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(entry->frequency),1296.0);
    g_assert_cmpstr(gtk_entry_get_text(serial),==,"002");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_TX_CODE])),==,"0456");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(entry->frequency),432.0);
    g_assert_cmpstr(gtk_entry_get_text(serial),==,"002");
    gtk_entry_set_text(serial,"001");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(entry->error)),"My serial 001 is already used"));
    gtk_entry_set_text(serial,"002");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_null(test.reception_dialog);
    all=logbook_rows(&test,FALSE);
    for (unsigned i=0;i<all->len;++i) {
        char **saved=g_ptr_array_index(all,i);
        if (!strcmp(saved[LOG_MY_SERIAL],"002")) {
            g_assert_cmpstr(saved[LOG_HIS_REPORT],==,"");
            g_assert_cmpstr(saved[LOG_MY_REPORT],==,"");
        }
    }
    g_ptr_array_unref(all);
    test.running=TRUE;
    gtk_widget_destroy(test.logbook_dialog);
    test.logbook_dialog=test.logbook_view=test.logbook_message=NULL; test.logbook_store=NULL;

    test.standard=STANDARD_AVM;
    show_reception_log(NULL,&test);
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(entry->frequency),437.0);
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_TIME]),"2026-01-04T10:05:06Z");
    serial=GTK_ENTRY(entry->fields[LOG_MY_SERIAL]);
    g_assert_cmpstr(gtk_entry_get_text(serial),==,"003");
    gtk_entry_set_text(serial,"002");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(entry->error)),"My serial 002 is already used"));
    gtk_entry_set_text(serial,"003");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_null(test.reception_dialog);
    show_reception_log(NULL,&test);
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(entry->frequency),437.0);
    gtk_entry_set_text(GTK_ENTRY(entry->fields[LOG_TIME]),"2026-01-04T10:06:00Z");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_MY_SERIAL])),==,"004");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_CANCEL);

    /* Failed saves keep the dialog and its entries available. */
    g_key_file_set_string(test.config,"logging","file","missing-directory/log.csv");
    show_reception_log(NULL,&test);
    entry=g_object_get_data(G_OBJECT(test.reception_dialog),"reception-entry");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_nonnull(test.reception_dialog);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(entry->error)),!=,"");
    gtk_dialog_response(GTK_DIALOG(test.reception_dialog),GTK_RESPONSE_CANCEL);

    char *invalid=g_build_filename(a->directory,"unrelated.csv",NULL);
    g_assert_true(g_file_set_contents(invalid,"unrelated data\n",-1,NULL));
    g_assert_false(reception_log_append(invalid,(char *[]){"time","1",
        "s","p","DVB-T","","file","","8000000","auto","","","","","","","","","","","","","",NULL},&error));
    g_assert_error(error,G_FILE_ERROR,G_FILE_ERROR_INVAL); g_clear_error(&error);
    char *contents=NULL;
    g_assert_true(g_file_get_contents(invalid,&contents,NULL,NULL));
    g_assert_cmpstr(contents,==,"unrelated data\n");
    g_free(contents); g_free(invalid); g_free(path); g_key_file_unref(test.config);
    g_free(test.status_message);
    if (test.status_log) g_string_free(test.status_log,TRUE);
}

static void exercise_information(App *a) {
    TsInfoView *v=&a->information;
    g_assert_true(v->dialogs[0]!=v->dialogs[1]);
    for (int i=1;i>=0;i--) {
        g_assert_true(gtk_widget_get_parent(v->buttons[i])==gtk_widget_get_parent(a->scatter_box));
        g_assert_false(gtk_style_context_has_class(gtk_widget_get_style_context(v->buttons[i]),"information-ready"));
        gtk_button_clicked(GTK_BUTTON(v->buttons[i]));
        g_assert_true(gtk_widget_get_visible(v->dialogs[i]));
        g_assert_false(gtk_widget_get_visible(v->dialogs[!i]));
        g_assert_cmpstr(gtk_window_get_title(GTK_WINDOW(v->dialogs[i])),==,i ? "Teletext" : "EIT");
        assert_no_tabs(v->dialogs[i]);
        gtk_dialog_response(GTK_DIALOG(v->dialogs[i]),GTK_RESPONSE_CLOSE);
        g_assert_false(gtk_widget_get_visible(v->dialogs[i]));
    }
    char *path=g_build_filename(a->directory,"information.ts",NULL), *bytes=NULL; gsize size;
    g_assert_true(g_file_get_contents(path,&bytes,&size,NULL)); g_free(path);
    TsInfoBackend *backend=ts_info_backend_new();
    ts_info_backend_feed(backend,(guint8 *)bytes,size);
    gint64 deadline=g_get_monotonic_time()+3000000;
    do {
        v->next_tick=0; ts_info_view_tick(v,backend);
        if (v->snapshot.page) break;
        g_usleep(1000);
    } while (g_get_monotonic_time()<deadline);
    g_assert_nonnull(v->snapshot.page);
    gtk_button_clicked(GTK_BUTTON(v->buttons[2]));
    g_assert_true(gtk_widget_get_visible(v->dialogs[2]));
    GtkTextBuffer *pmt=gtk_text_view_get_buffer(GTK_TEXT_VIEW(v->pmt));
    GtkTextIter start,end;
    gtk_text_buffer_get_bounds(pmt,&start,&end);
    char *pmt_text=gtk_text_buffer_get_text(pmt,&start,&end,FALSE);
    g_assert_nonnull(strstr(pmt_text,"PMT PID 0x1000"));
    g_assert_nonnull(strstr(pmt_text,"H.264/AVC"));
    g_free(pmt_text);
    gtk_dialog_response(GTK_DIALOG(v->dialogs[2]),GTK_RESPONSE_CLOSE);
    g_assert_false(gtk_widget_get_visible(v->dialogs[2]));
    exercise_reception_log(a,backend,&v->snapshot);
    exercise_programs(a, &v->snapshot);
    g_assert_cmpstr(v->snapshot.video_codec,==,"H.264/AVC");
    g_assert_true(v->snapshot.events[0].valid);
    for (unsigned i=0;i<2;i++)
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(v->buttons[i]),"information-ready"));
    gtk_button_clicked(GTK_BUTTON(v->buttons[1]));
    gtk_button_clicked(GTK_BUTTON(v->buttons[0]));
    g_assert_true(gtk_widget_get_visible(v->dialogs[0]));
    g_assert_true(gtk_widget_get_visible(v->dialogs[1]));
    g_assert_true(gtk_widget_get_toplevel(v->eit)==v->dialogs[0]);
    g_assert_true(gtk_widget_get_toplevel(v->page)==v->dialogs[1]);
    gtk_dialog_response(GTK_DIALOG(v->dialogs[0]),GTK_RESPONSE_CLOSE);
    g_assert_true(gtk_widget_get_visible(v->dialogs[1]));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(v->reveal)));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(v->reveal),TRUE);
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(v->reveal)));
    /* Only the broadcast raster belongs inside the 4:3 screen. */
    GtkWidget *aspect=gtk_widget_get_parent(v->page);
    g_assert_true(GTK_IS_ASPECT_FRAME(aspect));
    g_assert_true(gtk_bin_get_child(GTK_BIN(aspect))==v->page);
    g_assert_false(gtk_widget_is_ancestor(v->status[1],aspect));
    g_assert_false(gtk_widget_is_ancestor(v->reveal,aspect));
    GtkRequisition minimum,natural; gtk_widget_get_preferred_size(v->dialogs[1],&minimum,&natural);
    GtkAllocation allocation={0,0,720,640}; gtk_widget_size_allocate(v->dialogs[1],&allocation);
    gint page_x,page_y,status_x,status_y;
    g_assert_true(gtk_widget_translate_coordinates(v->page,v->dialogs[1],0,0,&page_x,&page_y));
    g_assert_true(gtk_widget_translate_coordinates(v->status[1],v->dialogs[1],0,0,&status_x,&status_y));
    g_assert_cmpint(status_y,>=,page_y+gtk_widget_get_allocated_height(v->page));
    g_assert_cmpint(abs(3*gtk_widget_get_allocated_width(v->page)-4*gtk_widget_get_allocated_height(v->page)),<=,4);
    const char *screenshot=g_getenv("LINRAD_GUI_SCREENSHOT");
    if (screenshot) {
        cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,720,640);
        cairo_t *cr=cairo_create(surface); gtk_widget_draw(v->dialogs[1],cr);
        char *dir=g_path_get_dirname(screenshot), *file=g_build_filename(dir,"teletext-smoke.png",NULL);
        g_assert_cmpint(cairo_surface_write_to_png(surface,file),==,CAIRO_STATUS_SUCCESS);
        g_free(dir); g_free(file); cairo_destroy(cr); cairo_surface_destroy(surface);
    }
    for (unsigned i=0;i<4;i++) g_assert_true(gtk_widget_get_visible(v->color_buttons[i]));
    gtk_button_clicked(GTK_BUTTON(v->color_buttons[0]));
    deadline=g_get_monotonic_time()+1000000;
    do {
        v->next_tick=0; ts_info_view_tick(v,backend);
        if (v->snapshot.page) break;
        g_usleep(1000);
    } while (g_get_monotonic_time()<deadline);
    g_assert_cmpuint(v->snapshot.page_number,==,123);
    g_assert_nonnull(v->snapshot.page);
    g_assert_false(gtk_widget_get_visible(v->color_buttons[0]));
    /* Page commands work with no incoming TS, preserve EIT/service selection,
     * and immediately hide the image belonging to the old page. */
    gtk_entry_set_text(GTK_ENTRY(v->page_number),"200");
    v->next_tick=0; ts_info_view_tick(v,backend);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(v->page_number)),==,"200");
    gtk_spin_button_update(GTK_SPIN_BUTTON(v->page_number));
    g_assert_cmpuint(v->snapshot.page_number,==,200);
    g_assert_null(v->snapshot.page);
    g_assert_true(v->snapshot.events[0].valid);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->status[1])),==,"Waiting for Teletext page 200");
    g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(v->buttons[1]),"information-ready"));
    GList *navigation=gtk_container_get_children(GTK_CONTAINER(v->page_controls));
    GtkWidget *previous=g_list_nth_data(navigation,2), *next=g_list_nth_data(navigation,3);
    GtkWidget *index=g_list_nth_data(navigation,4);
    gtk_button_clicked(GTK_BUTTON(previous));
    g_assert_cmpuint(v->snapshot.page_number,==,199);
    gtk_button_clicked(GTK_BUTTON(next));
    g_assert_cmpuint(v->snapshot.page_number,==,200);
    gtk_button_clicked(GTK_BUTTON(index));
    g_assert_cmpuint(v->snapshot.page_number,==,100);
    gtk_button_clicked(GTK_BUTTON(previous));
    g_assert_cmpuint(v->snapshot.page_number,==,899);
    gtk_button_clicked(GTK_BUTTON(next));
    g_assert_cmpuint(v->snapshot.page_number,==,100);
    g_list_free(navigation);
    ts_info_backend_feed(backend,(guint8 *)bytes,size);
    ts_info_backend_set_page(backend,888); /* In-flight page 100 must stay hidden. */
    deadline=g_get_monotonic_time()+100000;
    do {
        v->next_tick=0; ts_info_view_tick(v,backend);
        g_assert_cmpuint(v->snapshot.page_number,==,888);
        g_assert_null(v->snapshot.page); g_usleep(1000);
    } while (g_get_monotonic_time()<deadline);
    gtk_button_clicked(GTK_BUTTON(index));
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(v->services[1]),"2");
    g_assert_cmpint(v->snapshot.selected,==,2);
    g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(v->services[0])),==,"2");
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(v->services[0]),"1");
    g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(v->services[1])),==,"1");
    g_assert_null(v->snapshot.page); g_assert_false(v->snapshot.events[0].valid);
    for (unsigned i=0;i<2;i++)
        g_assert_false(gtk_style_context_has_class(gtk_widget_get_style_context(v->buttons[i]),"information-ready"));
    /* A reset during queued work cannot republish the old generation. */
    ts_info_backend_feed(backend,(guint8 *)bytes,size);
    ts_info_backend_reset(backend);
    ts_info_view_reset(v);
    g_assert_null(v->backend); g_assert_null(v->snapshot.page);
    ts_info_backend_finish(backend);
    deadline=g_get_monotonic_time()+3000000;
    while (!ts_info_backend_done(backend) && g_get_monotonic_time()<deadline) g_usleep(1000);
    g_assert_true(ts_info_backend_done(backend));
    TsInfoSnapshot after={0}; ts_info_backend_snapshot(backend,&after);
    g_assert_cmpuint(after.count,==,0); g_assert_null(after.page);
    ts_info_snapshot_clear(&after); ts_info_backend_free(backend); g_free(bytes);
    for (unsigned i=0;i<2;i++) {
        g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(v->services[i])),==,-1);
        gtk_dialog_response(GTK_DIALOG(v->dialogs[i]),GTK_RESPONSE_CLOSE);
    }
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(v->reveal)));
}

static void exercise_s2_automatic(App *a) {
    int standard=a->standard, sr=a->sr;
    char *backend=setting(a,"leandvb","backend");
    g_key_file_set_string(a->config,"leandvb","backend","embedded");
    g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->ldpc_latency_box)),==,0);
    g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->s2_acquisition_box)),==,0);
    select_standard(a->standard_box,1);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->s2_gpu_box)));
#ifndef _WIN32
    g_assert_true(gtk_widget_get_sensitive(a->s2_gpu_box));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->ldpc_workers_box),3);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->s2_gpu_box),TRUE);
    char *gpu_command=describe(a);
    g_assert_nonnull(strstr(gpu_command,"'--ldpc-helper' 'builtin-gpu'"));
    g_assert_nonnull(strstr(gpu_command,"'--nhelpers' '1'"));
    g_free(gpu_command);
    g_assert_cmpint(integer_setting(a,"leandvb","helpers",1,8),==,3);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->ldpc_mode_box),1);
    g_assert_false(gtk_widget_get_sensitive(a->s2_gpu_box));
    gpu_command=describe(a);g_assert_null(strstr(gpu_command,"builtin-gpu"));g_free(gpu_command);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->ldpc_mode_box),0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->s2_gpu_box),FALSE);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->ldpc_workers_box),1);
#endif
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),5); // 125k
    char *command=describe(a);
    g_assert_nonnull(strstr(command,"'--fastlock'"));
    g_assert_nonnull(strstr(command,"'--ldpc-batch' '1'")); g_free(command);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),G_N_ELEMENTS(sat_rates)-1); // 5M
    g_assert_cmpint(a->sr,==,5000000);
    command=describe(a);
    g_assert_null(strstr(command,"'--fastlock'"));
    g_assert_nonnull(strstr(command,"'--ldpc-batch' '32'")); g_free(command);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->ldpc_latency_box),1);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->s2_acquisition_box),1);
    command=describe(a);
    g_assert_nonnull(strstr(command,"'--fastlock'"));
    g_assert_nonnull(strstr(command,"'--ldpc-batch' '1'")); g_free(command);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->ldpc_latency_box),0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->s2_acquisition_box),0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),5);
    command=describe(a);
    g_assert_nonnull(strstr(command,"'--fastlock'"));
    g_assert_nonnull(strstr(command,"'--ldpc-batch' '1'")); g_free(command);
    g_key_file_set_string(a->config,"leandvb","backend",backend); g_free(backend);
    select_standard(a->standard_box,standard);
    a->sr=sr; populate_rates(a); refresh_preview(a);
}

static void exercise_t2_mode(App *a) {
    int standard=a->standard, source=a->source, sr=a->sr, fec=a->fec, gi=a->gi;
    gboolean disable_bonding=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->bonding_box));
    for (int mode=0;mode<5;++mode) {
        a->standard=mode;
        for (int opening=0;opening<2;++opening) {
            show_mode(NULL,a);
            g_assert_cmpint(gtk_widget_get_visible(a->bonding_box),==,mode==2);
            g_assert_cmpint(gtk_widget_get_visible(a->s2_controls),==,mode==1);
            g_assert_cmpint(gtk_widget_is_drawable(a->ldpc_mode_box),==,mode==1);
            g_assert_cmpint(gtk_widget_is_drawable(a->s2_gpu_box),==,mode==1);
            g_assert_cmpint(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->bonding_box)),==,disable_bonding);
            gtk_widget_hide(a->mode_dialog);
        }
    }
    a->standard=standard;
    scatter_refresh(a);
    /* A compatible source lets the preview validate the complete T2 path. */
    a->source=2;
    select_standard(a->standard_box,3);
    g_assert_cmpint(a->sr,==,8000000);
    g_assert_false(gtk_widget_get_sensitive(a->fec_box));
    g_assert_false(gtk_widget_get_sensitive(a->gi_box));
    g_assert_false(gtk_widget_get_sensitive(a->constellation_box));
    g_assert_true(gtk_widget_get_sensitive(a->t2_plp_box));
    g_assert_true(gtk_widget_get_sensitive(a->t2_gpu_box));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->t2_gpu_box)));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->t2_plp_box),7);
    g_assert_cmpint(integer_setting(a,"dvbt2","plp",-1,255),==,7);
    char *pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"--decoder-worker=dvbt2"));
    g_assert_nonnull(strstr(pipeline,"'--bandwidth' '8000000'"));
    g_assert_nonnull(strstr(pipeline,"'--plp' '7'"));
    g_assert_nonnull(strstr(pipeline,"'--ldpc' 'cpu'"));
    g_free(pipeline);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->t2_gpu_box),TRUE);
    g_assert_true(g_key_file_get_boolean(a->config,"dvbt2","gpu_ldpc",NULL));
    pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"'--ldpc' 'gpu'"));
    g_free(pipeline);
    select_standard(a->standard_box,1);
    g_assert_false(gtk_widget_get_sensitive(a->t2_gpu_box));
    select_standard(a->standard_box,3);
    g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->t2_gpu_box)));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->t2_gpu_box),FALSE);
    /* Live filtering must never send a saved narrowband width to T2. */
    const char *section=sources[a->source];
    int saved_rate=g_key_file_get_integer(a->config,section,"sample_rate",NULL);
    int saved_width=g_key_file_get_integer(a->config,section,"filter_bandwidth",NULL);
    gboolean saved_enabled=g_key_file_get_boolean(a->config,section,"filter_enabled",NULL);
    int control[2]; g_assert_cmpint(pipe(control),==,0);
    g_assert_true(g_unix_set_fd_nonblocking(control[0],TRUE,NULL));
    g_assert_false(a->running); g_assert_cmpint(a->tune_fd,==,-1);
    a->running=TRUE; a->tune_fd=control[1];
    g_key_file_set_integer(a->config,section,"sample_rate",10000000);
    g_key_file_set_integer(a->config,section,"filter_bandwidth",50000);
    g_key_file_set_boolean(a->config,section,"filter_enabled",FALSE);
    filter_refresh(a);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->filter_box),TRUE);
    char command[64]={0};
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"bandwidth 8000000\n");
    filter_apply(a,50000,TRUE);
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),==,-1);
    g_assert_cmpint(errno,==,EAGAIN);
    g_assert_cmpint(g_key_file_get_integer(a->config,section,"filter_bandwidth",NULL),==,8000000);
    filter_step(a,-1);
    memset(command,0,sizeof(command));
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"bandwidth 8000000\n");
    filter_step(a,1);
    memset(command,0,sizeof(command));
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"bandwidth 8400000\n");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->filter_box),FALSE);
    memset(command,0,sizeof(command));
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"bandwidth 0\n");
    g_key_file_set_integer(a->config,section,"sample_rate",8000000);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->filter_box),TRUE);
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),==,-1);
    g_assert_cmpint(errno,==,EAGAIN);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->filter_box)));
    a->standard=STANDARD_FMATV;
    g_key_file_set_integer(a->config,section,"sample_rate",12000000);
    g_key_file_set_integer(a->config,section,"filter_bandwidth",8000000);
    filter_step(a,-1);
    memset(command,0,sizeof(command));
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"bandwidth 7600000\n");
    g_key_file_set_integer(a->config,section,"filter_bandwidth",251000);
    filter_step(a,-1);
    memset(command,0,sizeof(command));
    g_assert_cmpint(read(control[0],command,sizeof(command)-1),>,0);
    g_assert_cmpstr(command,==,"bandwidth 250000\n");
    a->standard=3;
    close(control[0]); close(control[1]); a->tune_fd=-1; a->running=FALSE;
    g_key_file_set_integer(a->config,section,"sample_rate",saved_rate);
    g_key_file_set_integer(a->config,section,"filter_bandwidth",saved_width);
    g_key_file_set_boolean(a->config,section,"filter_enabled",saved_enabled);
    filter_refresh(a);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->t2_plp_box),-1);
    a->source=source;
    select_standard(a->standard_box,standard);
    a->sr=sr; a->fec=fec; a->gi=gi;
    populate_rates(a); populate_fecs(a); refresh_preview(a);
}

#ifdef HAVE_LOCAL_KNUCKER
static void exercise_knucker(App *a) {
    int source=a->source, standard=a->standard, rate=a->sr;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_KNUCKER);
    g_assert_cmpint(a->standard,==,2);
    g_assert_false(gtk_widget_get_sensitive(a->standard_box));
    g_assert_false(gtk_widget_get_sensitive(a->fec_box));
    g_assert_false(gtk_widget_get_sensitive(a->gi_box));
    g_assert_false(gtk_widget_get_visible(a->format_box));
    GtkSpinButton *frequency=GTK_SPIN_BUTTON(a->frequency_box);
    gtk_spin_button_set_value(frequency,43999);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"knucker","frequency",NULL),==,44000000);
    g_assert_null(receiver_offset_problem(a));
    gtk_spin_button_set_value(frequency,1002001);
    g_assert_cmpfloat(g_key_file_get_double(a->config,"knucker","frequency",NULL),==,1002000000);
    g_assert_null(receiver_offset_problem(a));
    const double invalid_hz[]={43999000,1002001000,436000500};
    for (guint i=0;i<G_N_ELEMENTS(invalid_hz);++i) {
        g_key_file_set_double(a->config,"knucker","frequency",invalid_hz[i]);
        g_assert_cmpstr(receiver_offset_problem(a),==,knucker_frequency_range);
    }
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box),436125);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->knucker_band),0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->knucker_bw),149);
    g_assert_cmpint(a->sr,==,150000);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->knucker_bw),501);
    g_assert_cmpint(a->sr,==,500000);
    g_assert_cmpint(knucker_band_index(1500000),==,-1);
    g_assert_cmpint(knucker_band_index(333500),==,-1);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->knucker_band),7);
    g_assert_cmpint(a->sr,==,8000000);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->knucker_band),2);
    g_assert_false(gtk_widget_get_visible(a->knucker_bw));
    char *original=g_strdup(gtk_entry_get_text(GTK_ENTRY(a->knucker_program)));
    gtk_entry_set_text(GTK_ENTRY(a->knucker_program),"build/knucker_rx");
    char *pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"'--freq' '436125' '--bw' '1700'"));
    g_assert_null(strstr(pipeline,"--decoder-worker"));
    g_free(pipeline);
    gtk_entry_set_text(GTK_ENTRY(a->knucker_program),"");
    g_assert_nonnull(receiver_offset_problem(a));
    gtk_entry_set_text(GTK_ENTRY(a->knucker_program),"/tmp/BATC receiver/CombiTunerExpress");
    pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"'/tmp/BATC receiver/CombiTunerExpress' '-m' 'dvbt' '-f' '436125' '-b' '1700' '-n'"));
    g_free(pipeline);
    collect_settings(a,FALSE);
    char *saved=setting(a,"paths","knucker");
    g_assert_cmpstr(saved,==,"/tmp/BATC receiver/CombiTunerExpress");
    g_free(saved);
    gtk_entry_set_text(GTK_ENTRY(a->knucker_program),"build/knucker_rx");
    a->running=TRUE;
    const char *locked="[knucker] lock=1 snr=14.25 fft=2K constellation=16QAM fec=3/4 gi=1/8 packets=75 delta=5 sync_discarded_bytes=6\n";
    record_log(a,locked,10); record_log(a,locked+10,strlen(locked)-10);
    g_assert_cmpstr(a->decoder_view.status.modulation,==,"16QAM 2K");
    g_assert_cmpstr(a->decoder_view.status.fec,==,"3/4");
    g_assert_cmpstr(a->decoder_view.status.guard,==,"1/8");
    g_assert_cmpuint(a->knucker_sync_bytes,==,6);
    const char *lost="[knucker] lock=0 snr=555.36 fft=2K constellation=QPSK fec=1/2 gi=1/32 packets=75 delta=0 sync_discarded_bytes=6\n";
    record_log(a,lost,strlen(lost));
    g_assert_cmpuint(a->decoder_view.status.locks,==,0);
    g_assert_cmpstr(a->decoder_view.status.fec,==,"");
    g_assert_true(isnan(a->decoder_view.status.snr_db));
    a->running=FALSE;
    decoder_view_stop(&a->decoder_view);
    gtk_entry_set_text(GTK_ENTRY(a->knucker_program),original);
    g_free(original);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),source);
    g_assert_cmpint(a->standard,==,standard);
    g_assert_cmpint(a->sr,==,rate);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_KNUCKER);
    g_assert_cmpint(a->sr,==,1700000);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),source);
}
#endif

#ifdef HAVE_RTL_DVBT
static void exercise_rtl_dvbt_status(void) {
    App a={.source=SOURCE_RTL_DVBT,.running=TRUE,.standard=2};
    DecoderStatus *v=&a.decoder_view.status;
    const char *report="[rtl-dvbt] lock=1 cnr_db=41.37 ts_bytes=188 dvr_overflows=0 bps=6000000 cc=5";
    record_log(&a,report,strlen(report));
    const char *fields=" viterbi=1 fft=2k mod=qpsk fec=1/2 gi=1/32\n";
    record_log(&a,fields,strlen(fields));
    g_assert_cmpstr(v->modulation,==,"QPSK 2K");
    g_assert_cmpstr(v->fec,==,"1/2");
    g_assert_cmpstr(v->guard,==,"1/32");
    g_assert_true((v->lock_valid & v->locks & DECODER_FEC)!=0);

    const char *unlocked="[rtl-dvbt] lock=0 cnr_db=nan ts_bytes=188 dvr_overflows=0 bps=0 cc=5 viterbi=0 fft=- mod=- fec=- gi=-\n";
    record_log(&a,unlocked,strlen(unlocked));
    g_assert_cmpstr(v->modulation,==,"");
    g_assert_cmpstr(v->fec,==,"");
    g_assert_cmpstr(v->guard,==,"");
    g_assert_true((v->lock_valid & DECODER_FEC)!=0);
    g_assert_false((v->locks & DECODER_FEC)!=0);
}

static void exercise_rtl_dvbt(App *a) {
    int source=a->source, mode=a->standard, rate=a->sr;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_RTL_DVBT);
    g_assert_cmpint(a->standard,==,2);
    g_assert_false(gtk_widget_is_sensitive(a->standard_box));
    g_assert_false(gtk_widget_get_visible(a->rate_box));
    g_assert_true(gtk_widget_get_visible(a->sr_box));
    for (int i=0;i<3;i++) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),i);
        g_assert_cmpint(a->sr,==,(6+i)*1000000);
        g_assert_null(pipeline_problem(a));
    }
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->rtl_options[0]),"2k");
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->rtl_options[1]),"qpsk");
    char *pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"rtl_dvbt_rx"));
    g_assert_nonnull(strstr(pipeline,"'--tm' '2k'"));
    g_assert_nonnull(strstr(pipeline,"'--mod' 'qpsk'"));
    g_assert_null(strstr(pipeline,"sdr_to_stdout"));
    g_free(pipeline);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),source);
    g_assert_cmpint(a->standard,==,mode);
    g_assert_cmpint(a->sr,==,rate);
}
#endif

static gboolean exercise(gpointer data) {
    App *a = data;
    static int phase, ticks;
    g_assert_cmpint(++ticks, <, 100);
    if (phase == 0) {
        int original_mode = a->standard;
        select_standard(a->standard_box, STANDARD_FMATV);
        show_mode(NULL,a);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->mode_summary)), ==, "FM-ATV");
        g_assert_true(gtk_widget_get_mapped(a->video_frame));
        g_assert_false(gtk_widget_get_visible(a->fec_box));
        g_assert_false(gtk_widget_get_sensitive(a->power_button));
        g_assert_cmpint(a->stage_count, ==, 0);
        select_standard(a->standard_box, original_mode);
        gtk_widget_hide(a->mode_dialog);
        g_assert_cmpstr(gtk_frame_get_label(GTK_FRAME(a->video_frame)), !=, "FM-ATV · PAL");
        g_assert_true(gtk_widget_get_visible(a->video_frame));
        g_assert_true(gtk_widget_get_sensitive(a->power_button));
#ifdef HAVE_RTL_DVBT
        exercise_rtl_dvbt(a);
#endif
#ifdef HAVE_LOCAL_KNUCKER
        exercise_knucker(a);
#endif
#ifdef HAVE_MT_EXPRESS
        int previous_input=a->source, previous_standard=a->standard, previous_rate=a->sr;
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_MT_EXPRESS);
        g_assert_true(gtk_widget_get_sensitive(a->frequency_box));
        g_assert_true(gtk_widget_get_sensitive(a->frequency_button));
        int mt_pipe[2]; g_assert_cmpint(pipe(mt_pipe),==,0);
        a->running=TRUE; a->tune_fd=mt_pipe[1];
        g_assert_true(tune_frequency_text(a,"1291,025"));
        uint32_t khz;
        g_assert_cmpint(read(mt_pipe[0],&khz,sizeof(khz)),==,sizeof(khz));
        g_assert_cmpuint(khz,==,1291025);
        g_assert_cmpuint(a->decoder_view.mt_expected_khz,==,khz);
        tune_step(a,-1);
        g_assert_cmpint(read(mt_pipe[0],&khz,sizeof(khz)),==,sizeof(khz));
        g_assert_cmpuint(khz,==,1291024);
        g_assert_false(tune_frequency_text(a,"1291.0005"));
        g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->mt_scan)));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mt_scan),FALSE);
        g_assert_cmpint(read(mt_pipe[0],&khz,sizeof(khz)),==,sizeof(khz));
        g_assert_cmpuint(khz,==,MT_SCAN_OFF);
        g_assert_cmpint(mt_setting(a,"scan"),==,0);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mt_scan),TRUE);
        g_assert_cmpint(read(mt_pipe[0],&khz,sizeof(khz)),==,sizeof(khz));
        g_assert_cmpuint(khz,==,MT_SCAN_ON);
        monitor_tick(a);
        MtScanRow row={.magic=MT_SCAN_MAGIC,.center_khz=1291024};
        row.power[0]=510;
        row.power[MT_SCAN_POINTS-1]=MT_SCAN_MISSING;
        struct sockaddr_in dest={.sin_family=AF_INET,.sin_port=htons(a->iq_view.port),.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
        g_assert_cmpint(sendto(a->iq_view.fd,&row,sizeof(row),0,(struct sockaddr *)&dest,sizeof(dest)),==,sizeof(row));
        monitor_tick(a);
        g_assert_cmpint(a->iq_view.rows,==,1);
        g_assert_cmpfloat(a->iq_view.frame.power[0],==,0);
        g_assert_true(isnan(a->iq_view.frame.power[IQ_MONITOR_BINS-1]));
        close(mt_pipe[0]); close(mt_pipe[1]);
        a->running=FALSE; a->tune_fd=-1;
        a->decoder_view.mt_expected_khz=0;
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_mode),0);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_code),3);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->mt_rate),125000);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->mt_dx),TRUE);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_detector[0]),2);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->mt_detector[1]),1);
        g_assert_cmpstr(a->stages[0].args->pdata[12],==,"2");
        g_assert_cmpstr(a->stages[0].args->pdata[13],==,"1");
        g_assert_cmpstr(a->stages[0].args->pdata[11],==,"1");
        g_assert_cmpstr(a->stages[0].args->pdata[2],==,"125000");
        g_assert_cmpstr(a->stages[0].args->pdata[4],==,"4");
        g_assert_false(gtk_widget_get_sensitive(a->standard_box));
        g_assert_null(receiver_offset_problem(a));
        g_assert_true(g_str_has_suffix(a->stages[0].args->pdata[0],"/mt_express_rx"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),previous_input);
        g_assert_cmpint(a->standard,==,previous_standard);
        g_assert_cmpint(a->sr,==,previous_rate);
#endif
        exercise_t2_mode(a);
        exercise_s2_automatic(a);
        exercise_information(a);
        exercise_scatter_view(a);
        exercise_decoder_view(a);
        exercise_file_selection(a);
        GList *bar=gtk_container_get_children(GTK_CONTAINER(a->iq_view.filter_controls));
        g_assert_cmpint(g_list_index(bar,a->bonding_button),==,g_list_index(bar,a->information.buttons[1])+1);
        g_assert_cmpint(g_list_index(bar,a->usb_toggle),==,g_list_index(bar,a->bonding_button)+1);
        g_list_free(bar);
        exercise_record_controls(a);
        exercise_afedri(a);
        exercise_rtlsdr(a);
        exercise_lime(a);
        exercise_direct_frequency(a);
        exercise_model_limits(a);
        exercise_funcube(a);
        exercise_receiver_offset(a);
        exercise_live_gain_locale(a);
        assert_no_tabs(a->window);
        g_assert_true(gtk_widget_get_parent(a->frequency_display) == a->frequency_button);
        g_assert_true(gtk_widget_get_parent(a->frequency_button) == gtk_widget_get_parent(a->power_button));
        g_assert_true(gtk_widget_get_parent(a->gain_display) == gtk_widget_get_parent(a->power_button));
        g_assert_false(gtk_widget_is_ancestor(a->standard_box, a->window));
        g_assert_false(gtk_widget_is_ancestor(a->renderer_box, a->window));
        g_assert_true(gtk_widget_get_parent(a->mode_summary) == gtk_widget_get_parent(a->power_button));
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->mode_summary)), ==, "DVB-S · Symb/s 125000 · FEC 1/2");
        g_assert_true(gtk_widget_get_parent(a->scatter_box) == gtk_widget_get_parent(a->filter_box));
        const char *screenshot = g_getenv("LINRAD_GUI_SCREENSHOT");
        if (screenshot) {
            /* Broadway has no browser client in this test, so allocate the
             * offscreen window explicitly before asking GTK to paint it. */
            GtkRequisition minimum, natural;
            gtk_widget_get_preferred_size(a->window, &minimum, &natural);
            GtkAllocation allocation = {0, 0, 1600, 900};
            gtk_widget_size_allocate(a->window, &allocation);
            cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24,
                gtk_widget_get_allocated_width(a->window), gtk_widget_get_allocated_height(a->window));
            cairo_t *cr = cairo_create(surface);
            gtk_widget_draw(a->window, cr);
            g_assert_cmpint(cairo_surface_write_to_png(surface, screenshot), ==, CAIRO_STATUS_SUCCESS);
            cairo_destroy(cr); cairo_surface_destroy(surface);
        }
        exercise_menu_clicks(a);
        exercise_menu_shortcuts(a);
        show_config(NULL, a);
        g_assert_true(gtk_widget_get_visible(a->config_dialog));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->center_box), 437.125);
        config_response(GTK_DIALOG(a->config_dialog), GTK_RESPONSE_CLOSE, a);
        g_assert_false(gtk_widget_get_visible(a->config_dialog));
        g_assert_cmpfloat(g_key_file_get_double(a->config, "linrad", "frequency", NULL), ==, 437125000);
        monitor_tick(a);
        g_assert_cmpfloat(a->iq_view.center, ==, 437125000);
        g_assert_cmpfloat(a->iq_view.rate, ==, 1010526);
        exercise_screenshot(a, GDK_KEY_p, "-DVB-S-SR125000-437125kHz.png");
        show_mode(NULL, a);
        gtk_dialog_response(GTK_DIALOG(a->mode_dialog), GTK_RESPONSE_CLOSE);
        g_assert_false(gtk_widget_get_visible(a->mode_dialog));
        show_renderer(NULL, a);
        g_assert_true(gtk_widget_is_ancestor(a->video_view.area, a->window));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_EMBEDDED);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->udp_enabled), TRUE);
        gtk_entry_set_text(GTK_ENTRY(a->udp_host), "invalid address");
        g_assert_false(apply_renderer(a));
        gtk_entry_set_text(GTK_ENTRY(a->udp_host), "127.0.0.1");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->udp_port), 1235);
        g_assert_true(apply_renderer(a));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->udp_port), 1234);
        g_assert_true(apply_renderer(a));
        g_assert_true(g_key_file_get_boolean(a->config, "renderer", "udp_enabled", NULL));
        char *embedded = describe(a);
        g_assert_nonnull(strstr(embedded, "embedded video panel + UDP MPEG-TS -> 127.0.0.1:1234"));
        g_free(embedded);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_UDP);
        g_assert_true(apply_renderer(a));
        g_assert_true(gtk_widget_get_sensitive(a->udp_host));
        g_assert_false(gtk_widget_get_sensitive(a->udp_enabled));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->udp_enabled), FALSE);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_FFPLAY);
        g_assert_true(apply_renderer(a));
        g_assert_false(gtk_widget_get_sensitive(a->renderer_program));
        g_assert_true(gtk_widget_get_sensitive(a->scatter_box));
        g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->renderer_box)), ==, RENDER_FFPLAY);
        save_settings(a);
        char *renderer = g_key_file_get_string(a->config, "session", "renderer", NULL);
        g_assert_cmpstr(renderer, ==, "ffplay"); g_free(renderer);
        char *ffplay = describe(a);
        g_assert_nonnull(strstr(ffplay, "'pipe:0'")); g_free(ffplay);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_CUSTOM);
        gtk_entry_set_text(GTK_ENTRY(a->renderer_args), "'unfinished");
        g_assert_false(apply_renderer(a));
        gtk_entry_set_text(GTK_ENTRY(a->renderer_program), "test-player");
        gtk_entry_set_text(GTK_ENTRY(a->renderer_args), "--input={input}");
        g_assert_true(apply_renderer(a));
        char *custom = describe(a);
        g_assert_nonnull(strstr(custom, "'test-player' '--input=-'")); g_free(custom);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_FILE);
        gtk_entry_set_text(GTK_ENTRY(a->output_file), "recording with spaces.ts");
        renderer_response(GTK_DIALOG(a->renderer_dialog), GTK_RESPONSE_CLOSE, a);
        g_assert_false(gtk_widget_get_visible(a->renderer_dialog));
        g_assert_cmpint(a->stage_count, ==, 2);
        g_assert_true(gtk_widget_get_sensitive(a->scatter_box));
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->output_file)), ==, "recording with spaces.ts");
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_CVLC);
        /* Exercise telemetry reception and both Cairo displays with real bins. */
        g_assert_cmpint(a->iq_view.port, >, 0);
        int sender = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in destination = {.sin_family=AF_INET,
            .sin_port=htons(a->iq_view.port), .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
        IQMonitorFrame frame = {.magic=IQ_MONITOR_MAGIC, .rate=158730, .sequence=1};
        for (int i=0;i<IQ_MONITOR_BINS;++i) frame.power[i]=-145;
        frame.power[1200]=-80;
        g_assert_cmpint(sendto(sender,&frame,sizeof(frame),0,(struct sockaddr *)&destination,sizeof(destination)), ==, sizeof(frame));
        close(sender);
        a->iq_view.active=TRUE;
        iq_view_receive(&a->iq_view);
        g_assert_cmpint(a->iq_view.rows, ==, 1);
        g_assert_cmpfloat(a->iq_view.history[0][1200], ==, -80);
        g_assert_cmpuint(a->iq_view.meter.average_count,>,0);
        exercise_signal_meter(a);
        GtkAllocation allocation = {0,0,800,500};
        gtk_widget_size_allocate(a->iq_view.area, &allocation);
        cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,800,500);
        cairo_t *cr=cairo_create(surface);
        a->iq_view.bandwidth=40000; a->iq_view.enabled=TRUE;
        iq_view_draw(a->iq_view.area,cr,&a->iq_view);
        g_assert_cmpint(cairo_status(cr), ==, CAIRO_STATUS_SUCCESS);
        cairo_destroy(cr); cairo_surface_destroy(surface);
        a->iq_view.active=FALSE;
        g_assert_cmpint(a->sr, ==, 125000);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 1);
        const int gain_steps[]={12,20,28,36,44,52,54,56,58,60,62,64};
        g_key_file_set_integer(a->config,"hackrf","gain",gain_steps[0]);
        for (unsigned i=1;i<G_N_ELEMENTS(gain_steps);++i) {
            gain_step(a,1);
            g_assert_cmpint(g_key_file_get_integer(a->config,"hackrf","gain",NULL),==,gain_steps[i]);
        }
        gain_step(a,1);
        g_assert_cmpint(g_key_file_get_integer(a->config,"hackrf","gain",NULL),==,64);
        for (int i=G_N_ELEMENTS(gain_steps)-2;i>=0;--i) {
            gain_step(a,-1);
            g_assert_cmpint(g_key_file_get_integer(a->config,"hackrf","gain",NULL),==,gain_steps[i]);
        }
        gain_step(a,-1);
        g_assert_cmpint(g_key_file_get_integer(a->config,"hackrf","gain",NULL),==,12);
        g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->hackrf_amp_box)),==,"auto");
        const char *amp_modes[]={"on","off","auto"};
        for (unsigned i=0;i<G_N_ELEMENTS(amp_modes);++i) {
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->hackrf_amp_box),amp_modes[i]);
            char *saved=setting(a,"hackrf","rf_amp");
            g_assert_cmpstr(saved,==,amp_modes[i]); g_free(saved);
            char *pipeline=describe(a), *option=g_strdup_printf("'--hackrf-amp' '%s'",amp_modes[i]);
            g_assert_nonnull(strstr(pipeline,option)); g_free(option); g_free(pipeline);
        }
        g_assert_true(gtk_widget_get_sensitive(a->frequency_box));
        g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->format_box)), ==, 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 1252000);
        g_assert_cmpfloat(g_key_file_get_double(a->config, "hackrf", "frequency", NULL), ==, 1252000000);
        while (g_key_file_get_double(a->config,"hackrf","gain",NULL) != 44)
            gain_step(a,g_key_file_get_double(a->config,"hackrf","gain",NULL) < 44 ? 1 : -1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->rate_box), 12000000);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 2);
        g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->format_box)), ==, 0);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 3);
        g_assert_true(gtk_widget_get_visible(a->sdriq_rate_box));
        g_assert_false(gtk_widget_get_visible(a->rate_box));
        g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box)), ==, "111111");
        g_assert_cmpfloat(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->frequency_box)), ==, 28000);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->sdriq_rate_box), "196078");
        while (g_key_file_get_double(a->config,"sdriq","gain",NULL) != -10)
            gain_step(a,g_key_file_get_double(a->config,"sdriq","gain",NULL) < -10 ? 1 : -1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 28000.125);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->offset_box), 408000);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->step_box), 100);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)), ==, "436.000125 MHz");
        gtk_window_set_focus(GTK_WINDOW(a->window), a->power_button);
        GdkEventKey event = {.keyval = GDK_KEY_Right};
        g_assert_true(tuning_key(a->window, &event, a));
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)), ==, "436.000225 MHz");
        event.keyval = GDK_KEY_Left;
        g_assert_true(tuning_key(a->window, &event, a));
        gtk_window_set_focus(GTK_WINDOW(a->window), a->power_button);
        gboolean handled = FALSE;
        g_signal_emit_by_name(a->window, "key-press-event", &event, &handled);
        g_assert_true(handled);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)), ==, "436.000025 MHz");
        event.keyval = GDK_KEY_Right;
        g_signal_emit_by_name(a->window, "key-press-event", &event, &handled);
        g_assert_true(handled);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)), ==, "436.000125 MHz");
        event.state = GDK_CONTROL_MASK;
        g_assert_false(tuning_key(a->window, &event, a));
        event.state = 0;
        /* A live retune must send hardware IF, not the displayed RF frequency,
         * and must leave all running Stage objects intact. */
        int control_pipe[2]; g_assert_cmpint(pipe(control_pipe), ==, 0);
        a->tune_fd = control_pipe[1]; a->running = TRUE;
        GPtrArray *source_args = a->stages[0].args;
        tune_step(a, 1);
        g_assert_true(source_args == a->stages[0].args);
        char command[64] = {0};
        g_assert_cmpint(read(control_pipe[0], command, sizeof(command)-1), >, 0);
        g_assert_cmpstr(command, ==, "28000225\n");
        event.keyval = GDK_KEY_Down;
        g_signal_emit_by_name(a->window, "key-press-event", &event, &handled);
        g_assert_true(handled);
        memset(command, 0, sizeof(command));
        g_assert_cmpint(read(control_pipe[0], command, sizeof(command)-1), >, 0);
        g_assert_cmpstr(command, ==, "gain -20.0\n");
        g_assert_cmpfloat(g_key_file_get_double(a->config, "sdriq", "gain", NULL), ==, -20);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->gain_display)), ==, "Gain -20 dB");
        gain_step(a, -1); /* Limit: no command and no config change. */
        g_assert_cmpfloat(g_key_file_get_double(a->config, "sdriq", "gain", NULL), ==, -20);
        event.keyval = GDK_KEY_Up;
        g_signal_emit_by_name(a->window, "key-press-event", &event, &handled);
        g_assert_true(handled);
        memset(command, 0, sizeof(command));
        g_assert_cmpint(read(control_pipe[0], command, sizeof(command)-1), >, 0);
        g_assert_cmpstr(command, ==, "gain -10.0\n");
        g_assert_true(source_args == a->stages[0].args);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->filter_box), TRUE);
        memset(command, 0, sizeof(command));
        g_assert_cmpint(read(control_pipe[0], command, sizeof(command)-1), >, 0);
        g_assert_cmpstr(command, ==, "bandwidth 50000\n");
        event.keyval = GDK_KEY_bracketleft;
        g_assert_true(tuning_key(a->window, &event, a));
        memset(command, 0, sizeof(command));
        g_assert_cmpint(read(control_pipe[0], command, sizeof(command)-1), >, 0);
        g_assert_cmpstr(command, ==, "bandwidth 47500\n");
        g_assert_cmpint(g_key_file_get_integer(a->config, "sdriq", "sample_rate", NULL), ==, 196078);
        g_assert_true(source_args == a->stages[0].args);
        event.keyval = GDK_KEY_bracketright;
        g_assert_true(tuning_key(a->window, &event, a));
        memset(command, 0, sizeof(command));
        g_assert_cmpint(read(control_pipe[0], command, sizeof(command)-1), >, 0);
        g_assert_cmpstr(command, ==, "bandwidth 49875\n");
        event.keyval = GDK_KEY_w;
        g_assert_true(tuning_key(a->window, &event, a));
        g_assert_true(a->running);
        g_assert_true(source_args == a->stages[0].args);
        close(control_pipe[0]); close(control_pipe[1]);
        a->tune_fd = -1; a->running = FALSE;
        tune_step(a, -1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 30000);
        tune_step(a, 1);
        g_assert_cmpfloat(g_key_file_get_double(a->config, "sdriq", "frequency", NULL), ==, 30000000);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->frequency_box), 28000.125);
        g_assert_cmpint(g_key_file_get_integer(a->config, "sdriq", "sample_rate", NULL), ==, 196078);
        g_assert_cmpfloat(g_key_file_get_double(a->config, "sdriq", "frequency", NULL), ==, 28000125);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 1);
        g_assert_true(gtk_widget_get_visible(a->rate_box));
        g_assert_false(gtk_widget_get_visible(a->sdriq_rate_box));
        g_assert_cmpfloat(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->frequency_box)), ==, 1252000);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->gain_display)), ==, "LNA 32 / VGA 12 dB");
        g_assert_cmpint(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(a->rate_box)), ==, 12000000);
        select_standard(a->standard_box, 1);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box), G_N_ELEMENTS(sat_rates)-1);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->fec_box), 2);
        g_assert_cmpint(a->sr, ==, 5000000);
        char *pipeline = describe(a);
        g_assert_nonnull(strstr(pipeline, "0x80")); g_free(pipeline);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->constellation_box), 1);
        g_assert_cmpint(a->fec, ==, 2);
        pipeline = describe(a);
        g_assert_nonnull(strstr(pipeline, "0x4000")); g_free(pipeline);
        g_assert_false(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "0"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->constellation_box), 0);
        g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "0"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->constellation_box), 1);
        g_assert_cmpint(a->fec, ==, 1); /* 1/2 is unavailable for 8PSK. */
        g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "10"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 0);
        g_assert_false(gtk_widget_get_sensitive(a->frequency_box));
        g_assert_false(gtk_widget_get_sensitive(a->gi_box));
        select_standard(a->standard_box, 2);
        g_assert_cmpint(a->sr, ==, 150000);
        g_assert_false(gtk_widget_get_sensitive(a->constellation_box));
        g_assert_cmpint(a->fec, ==, 0); /* DVB-T cannot retain 9/10. */
        g_assert_cmpint(gtk_tree_model_iter_n_children(gtk_combo_box_get_model(GTK_COMBO_BOX(a->fec_box)),NULL), ==, 5);
        g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "8"));
        pipeline=describe(a);
        g_assert_nonnull(strstr(pipeline,"'--fec' '5/6'")); g_free(pipeline);
        g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "11"));
        pipeline=describe(a);
        g_assert_nonnull(strstr(pipeline,"'--fec' '7/8'")); g_free(pipeline);
        select_standard(a->standard_box, 0);
        g_assert_cmpint(a->fec, ==, 11); /* DVB-S can retain 7/8. */
        pipeline=describe(a);
        g_assert_nonnull(strstr(pipeline,"'--cr' '7/8'")); g_free(pipeline);
        g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "8"));
        pipeline=describe(a);
        g_assert_nonnull(strstr(pipeline,"'--cr' '5/6'")); g_free(pipeline);
        select_standard(a->standard_box, 1);
        g_assert_false(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "11"));
        select_standard(a->standard_box, 2);
        g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(a->fec_box), "0"));
        g_assert_true(gtk_widget_get_sensitive(a->gi_box));
        g_assert_cmpint(gtk_tree_model_iter_n_children(gtk_combo_box_get_model(GTK_COMBO_BOX(a->sr_box)),NULL), ==, 8);
        const int wide_bw[]={333000,500000,1000000,2000000};
        for (int index=4;index<=7;++index) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box),index);
            g_assert_cmpint(a->sr, ==, wide_bw[index-4]);
            pipeline=describe(a);
            char expected[32];
            g_snprintf(expected,sizeof(expected),"'--sr' '%d'",wide_bw[index-4]);
            g_assert_nonnull(strstr(pipeline,expected));
            g_free(pipeline);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 3);
        g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->sdriq_rate_box)), ==, "196078");
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->gain_display)), ==, "Gain -10 dB");
        g_assert_cmpfloat(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->offset_box)), ==, 408000);
        g_assert_cmpfloat(gtk_spin_button_get_value(GTK_SPIN_BUTTON(a->step_box)), ==, 100);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)), ==, "436.000125 MHz");
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box), 2);
        g_assert_cmpint(a->sr, ==, 40000);
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->mode_summary)), "DVB-T · BW 40000 Hz · FEC"));
        pipeline = describe(a);
        g_assert_nonnull(strstr(pipeline, "'--sr' '40000'"));
        g_assert_nonnull(strstr(pipeline, "'--sample-rate' '196078'")); g_free(pipeline);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_FILE);
        /* W must persist display adjustments as well as receiver settings. */
        exercise_screenshot(a, GDK_KEY_P, "-DVB-T-BW40000-436000kHz.png");
        gtk_button_clicked(GTK_BUTTON(a->iq_view.level_buttons[0]));
        gtk_button_clicked(GTK_BUTTON(a->iq_view.level_buttons[3]));
        double saved_floor=a->iq_view.floor, saved_span=a->iq_view.span;
        event.keyval = GDK_KEY_W;
        g_signal_emit_by_name(a->window, "key-press-event", &event, &handled);
        g_assert_true(handled);
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->status)), "Settings saved"));
        App restored = {.tune_fd = -1};
        restored.config = g_key_file_new();
        g_assert_true(g_key_file_load_from_file(restored.config, a->config_path, G_KEY_FILE_NONE, NULL));
        load_session(&restored);
        g_assert_cmpint(g_key_file_get_integer(restored.config, "afedri", "port", NULL), ==, 50006);
        g_assert_cmpint(g_key_file_get_integer(restored.config, "afedri", "sample_rate", NULL), ==, 200000);
        g_assert_cmpint(g_key_file_get_integer(restored.config, "rtlsdr", "sample_rate", NULL), ==, 250000);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "rtlsdr", "gain", NULL), ==, 49.6);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "rtlsdr", "frequency", NULL), ==, 437001000);
        g_assert_cmpint(g_key_file_get_integer(restored.config, "fcdpp", "sample_rate", NULL), ==, 192000);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "fcdpp", "gain", NULL), ==, 59);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "fcdpp", "frequency", NULL), ==, 437001000);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "dvbt", "tune_shift_hz", NULL), ==, 50000);
        g_assert_cmpint(restored.source, ==, 3);
        g_assert_cmpint(restored.standard, ==, 2);
        g_assert_cmpint(restored.sr, ==, 40000);
        g_assert_cmpint(restored.constellation, ==, 0);
        g_assert_cmpint(restored.renderer, ==, RENDER_FILE);
        char *saved_file = setting(&restored, "renderer", "output_file");
        g_assert_cmpstr(saved_file, ==, "recording with spaces.ts"); g_free(saved_file);
        g_assert_true(g_key_file_get_boolean(restored.config, "sdriq", "filter_enabled", NULL));
        g_assert_cmpint(g_key_file_get_integer(restored.config, "sdriq", "filter_bandwidth", NULL), ==, 49875);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "sdriq", "lo_offset", NULL), ==, 408000000);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "sdriq", "frequency", NULL), ==, 28000125);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "sdriq", "gain", NULL), ==, -10);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "display", "floor_dbfs_hz", NULL), ==, saved_floor);
        g_assert_cmpfloat(g_key_file_get_double(restored.config, "display", "range_db", NULL), ==, saved_span);
        GtkWidget *restored_spectrum=iq_view_create(&restored.iq_view,restored.config);
        g_object_ref_sink(restored_spectrum);
        g_assert_cmpfloat(restored.iq_view.floor, ==, saved_floor);
        g_assert_cmpfloat(restored.iq_view.span, ==, saved_span);
        close(restored.iq_view.fd);
        gtk_widget_destroy(restored_spectrum); g_object_unref(restored_spectrum);
        /* Missing or malformed display settings leave older INIs usable. */
        g_key_file_remove_group(restored.config,"display",NULL);
        g_assert_cmpfloat(iq_view_saved_level(restored.config,"floor_dbfs_hz",-160,-200,-10), ==, -160);
        g_key_file_set_string(restored.config,"display","range_db","nan");
        g_assert_cmpfloat(iq_view_saved_level(restored.config,"range_db",100,10,160), ==, 100);
        g_key_file_set_double(restored.config,"display","range_db",0);
        g_assert_cmpfloat(iq_view_saved_level(restored.config,"range_db",100,10,160), ==, 100);
        g_key_file_unref(restored.config);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_CVLC);
        char *original_path = a->config_path;
        a->config_path = g_build_filename(original_path, "cannot-write.ini", NULL);
        save_settings(a);
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->status)), "Save failed"));
        g_free(a->config_path); a->config_path = original_path;

        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), 0);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->sr_box), 1);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->fec_box), 1);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->gi_box), 2);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box), TRUE);
        g_assert_cmpint(a->sr, ==, 250000);
        g_assert_cmpint(a->fec, ==, 1);
        g_assert_cmpint(a->gi, ==, 2);
        g_assert_true(a->scatter);
        g_assert_true(gtk_widget_get_visible(a->scatter_view.frame));
        gtk_button_clicked(GTK_BUTTON(a->power_button));
        g_assert_true(a->running);
        g_assert_false(gtk_widget_get_sensitive(a->controls));
        g_assert_false(gtk_widget_get_sensitive(a->hardware));
        g_assert_false(gtk_widget_get_sensitive(a->renderer_panel));
        g_assert_true(gtk_widget_is_sensitive(a->scatter_box));
        GPid decoder_pid = a->stages[1].pid;
        exercise_usb(a);
        ScatterBackend *backend = a->scatter_backend;
        for (unsigned upper = 0; upper < 2; ++upper) {
            g_mutex_lock(&backend->mutex);
            guint64 generation = backend->generation;
            g_mutex_unlock(&backend->mutex);
            GdkEventKey reset = {.keyval=upper ? GDK_KEY_R : GDK_KEY_r};
            gboolean handled = FALSE;
            g_signal_emit_by_name(a->window, "key-press-event", &reset, &handled);
            g_assert_true(handled);
            g_assert_true(a->running);
            g_assert_true(a->scatter);
            g_assert_null(a->scatter_view.image);
            g_assert_false(gtk_widget_get_visible(a->renderer_dialog));
            g_assert_true(a->scatter_backend == backend);
            g_assert_cmpint(a->stages[1].pid, ==, decoder_pid);
            reset.state = GDK_CONTROL_MASK;
            g_assert_false(tuning_key(a->window, &reset, a));
            g_mutex_lock(&backend->mutex);
            g_assert_cmpuint(backend->generation, ==, generation + 1);
            g_assert_true(backend->enabled);
            g_mutex_unlock(&backend->mutex);
        }
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box), FALSE);
        g_assert_false(a->scatter);
        g_assert_false(gtk_widget_get_visible(a->scatter_view.frame));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box), TRUE);
        g_assert_true(a->scatter);
        g_assert_true(gtk_widget_get_visible(a->scatter_view.frame));
        g_assert_cmpint(a->stages[1].pid, ==, decoder_pid);
        g_assert_true(a->scatter_backend == backend);
        g_assert_true(gtk_widget_is_sensitive(a->filter_box));
        g_assert_true(gtk_widget_get_sensitive(a->power_button));
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->power_label)), ==, "Stop SDR · running");
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->power_button), "receiver-running"));
        ++phase;
    } else if (phase == 1) {
        g_assert_cmpint(a->exit_code, ==, 0);
        exercise_screenshot(a, GDK_KEY_P, "-DVB-T-BW250000-437125kHz.png");
        gtk_button_clicked(GTK_BUTTON(a->power_button));
        g_assert_false(gtk_widget_get_sensitive(a->power_button));
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->power_label)), ==, "Stopping SDR…");
        ++phase;
    } else if (phase == 2 && !a->running) {
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->power_label)), ==, "Start SDR");
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->power_button), "receiver-off"));
        g_assert_true(gtk_widget_get_sensitive(a->controls));
        g_assert_true(gtk_widget_is_sensitive(a->scatter_box));
        g_assert_true(gtk_widget_get_sensitive(a->power_button));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box), FALSE);
        g_assert_false(gtk_widget_get_visible(a->scatter_view.frame));
        g_assert_null(a->scatter_backend);
        select_standard(a->standard_box, 1);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box), RENDER_EMBEDDED);
        g_assert_true(apply_renderer(a));
        g_assert_cmpint(a->sr, ==, 250000);
        g_assert_false(gtk_widget_get_sensitive(a->gi_box));
        g_key_file_set_boolean(a->config,"status","control",TRUE);
        const char *error=NULL;
        g_assert_cmpstr(network_control(a,"start",&error), ==, "200 OK");
        g_assert_null(error);
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->power_button), "receiver-running"));
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->power_label)), ==, "Stop SDR · running");
        g_assert_true(a->running); ++phase;
    } else if (phase == 3) {
        g_assert_cmpint(a->exit_code, ==, 0);
        g_assert_nonnull(a->video_view.player);
        g_assert_false(a->scatter);
        char *file=g_build_filename(a->directory,"information.ts",NULL), *bytes=NULL;
        gsize size=0;
        g_assert_true(g_file_get_contents(file,&bytes,&size,NULL));
        ts_info_backend_feed(a->scatter_backend->information,(guint8 *)bytes,size);
        g_free(file);g_free(bytes);
        gint64 deadline=g_get_monotonic_time()+G_USEC_PER_SEC;
        TsInfoSnapshot catalog={0};
        do {
            ts_info_snapshot_clear(&catalog);
            ts_info_backend_snapshot(a->scatter_backend->information,&catalog);
            if (catalog.count==2) break;
            g_usleep(1000);
        } while (g_get_monotonic_time()<deadline);
        g_assert_cmpuint(catalog.count,==,2);
        ts_info_snapshot_clear(&catalog);
        const char *error=NULL;
        const char *keys[]={"red","green","yellow","blue"};
        const unsigned pages[]={123,145,167,189};
        g_assert_true(hdmi_monitor(a,1));
        g_assert_cmpstr(network_control(a,"tsscatterfix/on",&error),==,"200 OK");
        g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->scatter_box)));
        g_assert_true(gtk_widget_get_visible(a->scatter_view.hdmi_area));
        g_assert_cmpstr(network_control(a,"tsscatterfix/off",&error),==,"200 OK");
        g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->scatter_box)));
        g_assert_false(gtk_widget_get_visible(a->scatter_view.hdmi_area));
        gtk_button_clicked(GTK_BUTTON(a->scatter_box));
        g_assert_true(gtk_widget_get_visible(a->scatter_view.hdmi_area));
        gtk_revealer_set_transition_duration(GTK_REVEALER(a->hdmi_menu),0);
        const char *menu_commands[]={"osd/left","osd/right"};
        for (unsigned i=0;i<G_N_ELEMENTS(menu_commands);i++) {
            g_assert_cmpstr(network_control(a,menu_commands[i],&error),==,"200 OK");
            GtkWidget *overlay=a->video_view.hdmi_overlay;
            GtkAllocation screen={0,0,1280,720};
            gtk_widget_size_allocate(overlay,&screen);
            GtkWidget *panel=gtk_bin_get_child(GTK_BIN(a->hdmi_menu));
            GList *rows=gtk_container_get_children(GTK_CONTAINER(panel));
            GtkWidget *title=rows->data;
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(title)),==,"Linrad DVB");
            GtkWidget *build_id=rows->next->data;
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(build_id)),==,"Build ID: " LINRAD_BUILD_ID);
            g_assert_cmpint(pango_layout_get_line_count(gtk_label_get_layout(GTK_LABEL(build_id))),==,1);
            g_assert_true(rows->next->next->data==a->hdmi_menu_label);
            g_list_free(rows);
            GtkBorder border;
            gtk_style_context_get_border(gtk_widget_get_style_context(build_id),GTK_STATE_FLAG_NORMAL,&border);
            g_assert_cmpint(border.bottom,==,1);
            int x,y;
            g_assert_true(gtk_widget_translate_coordinates(panel,overlay,0,0,&x,&y));
            int width=gtk_widget_get_allocated_width(panel);
            g_assert_cmpint(width,>,0);
            g_assert_cmpint(width,<,screen.width);
            g_assert_cmpint(y,==,0);
            g_assert_cmpint(x,==,i ? screen.width-width : 0);
            g_assert_cmpint(gtk_widget_get_allocated_height(panel),==,screen.height);
        }
        g_assert_cmpstr(network_control(a,"osd/off",&error),==,"200 OK");
        g_assert_cmpstr(network_control(a,"eit/on",&error),==,"200 OK");
        g_assert_true(gtk_widget_get_visible(a->information.hdmi_eit));
        g_assert_true(gtk_widget_get_toplevel(a->information.hdmi_eit)==a->video_view.hdmi_window);
        g_assert_true(gtk_widget_get_visible(a->information.dialogs[0]));
        gtk_button_clicked(GTK_BUTTON(a->information.buttons[0]));
        g_assert_false(gtk_widget_get_visible(a->information.dialogs[0]));
        g_assert_false(gtk_widget_get_visible(a->information.hdmi_eit));
        gtk_button_clicked(GTK_BUTTON(a->information.buttons[0]));
        g_assert_true(gtk_widget_get_visible(a->information.hdmi_eit));
        g_assert_cmpstr(network_control(a,"eit/toggle",&error),==,"200 OK");
        g_assert_false(gtk_widget_get_visible(a->information.dialogs[0]));
        g_assert_false(gtk_widget_get_visible(a->information.hdmi_eit));
        g_assert_cmpstr(network_control(a,"eit/toggle",&error),==,"200 OK");
        g_assert_true(gtk_widget_get_visible(a->information.dialogs[0]));
        g_assert_true(gtk_widget_get_visible(a->information.hdmi_eit));
        gtk_dialog_response(GTK_DIALOG(a->information.dialogs[0]),GTK_RESPONSE_CLOSE);
        g_assert_false(gtk_widget_get_visible(a->information.hdmi_eit));
        gtk_button_clicked(GTK_BUTTON(a->information.buttons[1]));
        g_assert_true(gtk_widget_get_visible(a->information.dialogs[1]));
        g_assert_true(gtk_widget_get_visible(a->information.hdmi_page));
        gtk_dialog_response(GTK_DIALOG(a->information.dialogs[1]),GTK_RESPONSE_CLOSE);
        g_assert_false(gtk_widget_get_visible(a->information.hdmi_page));
        for (unsigned i=0;i<G_N_ELEMENTS(keys);++i) {
            g_assert_cmpstr(network_control(a,"teletext/100",&error),==,"200 OK");
            deadline=g_get_monotonic_time()+G_USEC_PER_SEC;
            do {
                a->information.next_tick=0;
                ts_info_view_tick(&a->information,a->scatter_backend->information);
                if (a->information.snapshot.page) break;
                g_usleep(1000);
            } while (g_get_monotonic_time()<deadline);
            g_assert_nonnull(a->information.snapshot.page);
            g_assert_true(gtk_widget_get_visible(a->information.hdmi_page));
            g_assert_false(gtk_widget_get_visible(a->information.dialogs[1]));
            g_assert_true(gtk_widget_get_toplevel(a->information.hdmi_page)==a->video_view.hdmi_window);
            if (i==0) {
                GtkAllocation screen={0,0,1280,720};
                gtk_widget_size_allocate(a->information.hdmi_page,&screen);
                cairo_surface_t *image=cairo_image_surface_create(CAIRO_FORMAT_RGB24,1280,720);
                cairo_t *cr=cairo_create(image);
                gtk_widget_draw(a->information.hdmi_page,cr);
                cairo_destroy(cr);
                cairo_surface_flush(image);
                const guint8 *pixels=cairo_image_surface_get_data(image);
                int stride=cairo_image_surface_get_stride(image);
                unsigned ink[4]={0};
                for (int y=0;y<720;y++) {
                    const guint32 *row=(const guint32 *)(pixels+y*stride);
                    for (int x=0;x<1280;x++) {
                        if (y<36 || y>=684) g_assert_cmpuint(row[x]&0xffffff,==,0);
                        if (y>=645 && y<684 && x>=240 && x<1040 && (row[x]&0xffffff)) ++ink[(x-240)/200];
                    }
                }
                for (unsigned n=0;n<4;n++) g_assert_cmpuint(ink[n],>,0);
                cairo_surface_destroy(image);
            }
            char *encoded=network_status(a);
            json_object *state=json_tokener_parse(encoded);
            json_object *links=json_object_object_get(state,"teletext_color_links");
            g_assert_cmpuint(json_object_get_int(json_object_object_get(links,keys[i])),==,pages[i]);
            json_object_put(state);g_free(encoded);
            char *command=g_strconcat("teletext/color/",keys[i],NULL);
            g_assert_cmpstr(network_control(a,command,&error),==,"200 OK");
            g_free(command);
            g_assert_cmpuint(a->information.snapshot.page_number,==,pages[i]);
        }
        g_assert_cmpstr(network_control(a,"program/2",&error),==,"200 OK");
        g_assert_cmpstr(network_control(a,"osd/right",&error),==,"200 OK");
        const char *program_text=gtk_label_get_text(GTK_LABEL(a->hdmi_programs));
        g_assert_true(g_str_has_prefix(program_text,"Programs\n▶ 2  "));
        g_assert_nonnull(strstr(program_text,"\n1  "));
        g_assert_true(hdmi_monitor(a,0));
        g_assert_null(a->information.hdmi_page);
        g_assert_cmpstr(network_control(a,"program/3",&error),==,"409 Conflict");
        char *encoded=network_status(a);
        json_object *state=json_tokener_parse(encoded);
        g_free(encoded);
        g_assert_cmpint(json_object_get_int(json_object_object_get(state,"selected_program")),==,2);
        json_object *programs=json_object_object_get(state,"programs");
        g_assert_cmpuint(json_object_array_length(programs),==,2);
        g_assert_cmpint(json_object_get_int(json_object_object_get(json_object_array_get_idx(programs,1),"id")),==,2);
        json_object_put(state);
        libvlc_media_player_t *player = a->video_view.player;
        GPid decoder_pid = a->stages[1].pid;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->scatter_box), TRUE);
        g_assert_true(a->scatter);
        g_assert_true(gtk_widget_get_visible(a->scatter_view.frame));
        g_assert_true(a->video_view.player == player);
        g_assert_cmpint(a->stages[1].pid, ==, decoder_pid);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->usb_toggle),TRUE);
        g_assert_true(usb_receiver_running(a->usb_receiver));
        gtk_window_set_focus(GTK_WINDOW(a->window), a->power_button);
        GdkEventKey quit = {.type=GDK_KEY_PRESS, .keyval=GDK_KEY_q};
        g_assert_true(tuning_key(a->window, &quit, a));
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void exercise_bonding(void) {
    App a={.source=SOURCE_FILE,.standard=3,.sr=8000000,.tune_fd=-1};
    a.config=g_key_file_new();a.directory=g_get_current_dir();
    GError *load_error=NULL;
    g_key_file_load_from_file(a.config,"linrad-dvb.example.ini",G_KEY_FILE_KEEP_COMMENTS,&load_error);
    g_assert_no_error(load_error);source_defaults(&a);
    apply_receiver_theme();
    bonding_create_button(&a);a.bonding_box=gtk_check_button_new();
    scatter_refresh(&a);
    gtk_widget_show_all(a.bonding_button);
    g_assert_false(gtk_widget_get_visible(a.bonding_button));
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a.bonding_button)),==,"Bonding\n○ Off");
    g_object_ref_sink(a.bonding_button);g_object_ref_sink(a.bonding_box);
    g_signal_connect(a.bonding_box,"toggled",G_CALLBACK(bonding_changed),&a);
    GError *error=NULL;char *dir=g_dir_make_tmp("bond-gui-XXXXXX",&error);g_assert_no_error(error);
    char *iq=g_build_filename(dir,"bond.cf32",NULL),*meta=g_strconcat(iq,".json",NULL);
    char data[8000]={0};g_assert_true(g_file_set_contents(iq,data,sizeof(data),NULL));
    g_assert_true(g_file_set_contents(meta,
        "{\"format\":\"fc32\",\"sample_rate\":250000,\"standard\":\"DVB-T bonding\",\"modulation\":\"QPSK\","
        "\"config\":{\"bandwidth\":40000,\"guard\":32,\"fec\":3,\"frequency\":144550000}}",-1,NULL));
    g_assert_true(select_iq_file(&a,iq,&error));g_assert_no_error(error);
    g_assert_cmpint(a.standard,==,2);g_assert_cmpint(a.sr,==,40000);g_assert_true(bonding_enabled(&a));
    scatter_refresh(&a);
    g_assert_true(gtk_widget_get_visible(a.bonding_button));
    GtkRequisition off_size,on_size;gtk_widget_get_preferred_size(a.bonding_button,NULL,&off_size);
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a.bonding_box)));
    g_assert_null(receiver_offset_problem(&a));
    build_pipeline(&a);gboolean wrapper=FALSE,offset=FALSE;
    for (unsigned i=0;i<a.stages[1].args->len-1;++i) {
        char *value=g_ptr_array_index(a.stages[1].args,i);
        if (!strcmp(value,"--decoder-worker=bonding")) wrapper=TRUE;
        if (!strcmp(value,"--anchor-offset")) {
            g_assert_cmpstr(g_ptr_array_index(a.stages[1].args,i+1),==,"0");offset=TRUE;
        }
        g_assert_cmpstr(value,!=,"--no-auto");
    }
    g_assert_true(wrapper);g_assert_true(offset);
    /* The old opt-in false no longer suppresses default automatic discovery. */
    g_key_file_set_boolean(a.config,"dvbt","bonding",FALSE);g_assert_true(bonding_enabled(&a));
    g_key_file_set_boolean(a.config,"dvbt","disable_bonding",TRUE);
    g_assert_false(bonding_enabled(&a));
    g_assert_true(select_iq_file(&a,iq,&error));g_assert_no_error(error);
    g_assert_false(bonding_enabled(&a)); /* Metadata must preserve explicit opt-out. */
    build_pipeline(&a);gboolean opt_out=FALSE;
    for (unsigned i=0;i<a.stages[1].args->len-1;++i)
        if (!strcmp(g_ptr_array_index(a.stages[1].args,i),"--no-auto")) opt_out=TRUE;
    g_assert_true(opt_out);

    a.bond_control=g_build_filename(dir,"enable",NULL);a.running=TRUE;
    bonding_refresh(&a);g_assert_false(gtk_widget_get_sensitive(a.bonding_button));
    const char *line="[bond] detected offset=+50000 partner_hz=144575000\n";
    record_log(&a,line,strlen(line));g_assert_true(a.bond_detected);
    g_assert_true(gtk_widget_get_sensitive(a.bonding_button));g_assert_cmpfloat(a.bond_peer_offset,==,50000);
    gtk_widget_get_preferred_size(a.bonding_button,NULL,&on_size);
    g_assert_cmpint(off_size.width,==,on_size.width);g_assert_cmpint(off_size.height,==,on_size.height);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a.bonding_button)),==,"Bonding\n● Detected");
    GtkStyleContext *lamp=gtk_widget_get_style_context(a.bonding_button);
    g_assert_true(gtk_style_context_has_class(lamp,"bonding-manual"));
    g_assert_false(gtk_style_context_has_class(lamp,"bonding-lit"));
    bonding_clicked(GTK_BUTTON(a.bonding_button),&a);g_assert_true(g_file_test(a.bond_control,G_FILE_TEST_EXISTS));
    int filter_control[2];g_assert_cmpint(pipe(filter_control),==,0);a.tune_fd=filter_control[1];
    g_key_file_set_boolean(a.config,"file","filter_enabled",TRUE);
    g_key_file_set_integer(a.config,"file","filter_bandwidth",40000);
    line="[bond] active\n";record_log(&a,line,strlen(line));
    char filter_command[64]={0};g_assert_cmpint(read(filter_control[0],filter_command,sizeof(filter_command)-1),>,0);
    g_assert_cmpstr(filter_command,==,"bandwidth 140000\n");
    g_assert_cmpint(g_key_file_get_integer(a.config,"file","filter_bandwidth",NULL),==,140000);
    close(filter_control[0]);close(filter_control[1]);a.tune_fd=-1;
    gtk_widget_get_preferred_size(a.bonding_button,NULL,&on_size);
    g_assert_cmpint(off_size.width,==,on_size.width);g_assert_cmpint(off_size.height,==,on_size.height);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a.bonding_button)),==,"Bonding\n● Merging");
    g_assert_true(gtk_style_context_has_class(lamp,"bonding-manual"));
    g_assert_false(gtk_style_context_has_class(lamp,"bonding-lit"));
    line="[bond] pair confirmed\n";record_log(&a,line,strlen(line));
    gtk_widget_get_preferred_size(a.bonding_button,NULL,&on_size);
    g_assert_cmpint(off_size.width,==,on_size.width);g_assert_cmpint(off_size.height,==,on_size.height);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a.bonding_button)),==,"Bonding\n● Paired");
    g_assert_true(a.bond_active);g_assert_true(a.bond_pair);g_assert_false(gtk_widget_get_sensitive(a.bonding_button));
    g_assert_true(gtk_style_context_has_class(lamp,"bonding-manual"));
    g_assert_false(gtk_style_context_has_class(lamp,"bonding-lit"));
    g_key_file_set_boolean(a.config,"dvbt","disable_bonding",FALSE);
    bonding_refresh(&a);
    g_assert_false(gtk_style_context_has_class(lamp,"bonding-manual"));
    g_assert_true(gtk_style_context_has_class(lamp,"bonding-lit"));
    GtkWidget *label=gtk_bin_get_child(GTK_BIN(a.bonding_button));GdkRGBA color;
    gtk_style_context_get_color(gtk_widget_get_style_context(label),gtk_widget_get_state_flags(label),&color);
    g_assert_cmpfloat_with_epsilon(color.red,1,.01);
    g_assert_cmpfloat_with_epsilon(color.green,1,.01);
    g_assert_cmpfloat_with_epsilon(color.blue,1,.01);
    char *tip=gtk_widget_get_tooltip_text(a.bonding_button);
    g_assert_nonnull(strstr(tip,"both channel announcements verified"));
    g_assert_nonnull(strstr(tip,"8 seconds"));g_free(tip);
    a.running=FALSE;a.bond_detected=a.bond_active=a.bond_pair=FALSE;bonding_refresh(&a);
    g_assert_false(gtk_widget_get_sensitive(a.bonding_button));
    g_assert_false(gtk_style_context_has_class(lamp,"bonding-lit"));
    g_unlink(a.bond_control);g_free(a.bond_control);g_unlink(meta);g_unlink(iq);g_rmdir(dir);
    g_free(meta);g_free(iq);g_free(dir);clear_stages(&a);g_free(a.directory);g_key_file_unref(a.config);
    g_object_unref(a.bonding_button);g_object_unref(a.bonding_box);
    puts("Bonding metadata, relative tuning, detection lamp and activation passed");
}

static gboolean exercise_presets(gpointer data) {
    App *a=data;static int phase,ticks;static char *original_ini,*preset_one;
    g_assert_cmpint(++ticks,<,100);
    if (!phase) {
        g_assert_true(g_file_get_contents(a->config_path,&original_ini,NULL,NULL));
        g_assert_cmpint(a->active_preset,==,0);
        g_assert_true(hdmi_monitor(a,1));
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->hdmi_power),"receiver-off"));
        for (int i=0;i<10;++i) {
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->hdmi_preset_rows[i])),==,
                gtk_button_get_label(GTK_BUTTON(a->preset_buttons[i])));
            g_assert_false(gtk_widget_get_state_flags(a->hdmi_preset_rows[i]) & GTK_STATE_FLAG_SELECTED);
            g_assert_false(gtk_widget_get_sensitive(a->preset_buttons[i]));
            GtkWidget *grid=gtk_widget_get_parent(a->preset_buttons[i]);int column,row;
            gtk_container_child_get(GTK_CONTAINER(grid),a->preset_buttons[i],"left-attach",&column,"top-attach",&row,NULL);
            g_assert_cmpint(column,==,i%2);g_assert_cmpint(row,==,i/2);
        }
        show_presets(NULL,a);
        GtkWidget *grid=gtk_widget_get_parent(a->preset_labels[0]);
        gtk_entry_set_text(GTK_ENTRY(a->preset_labels[0]),"PI6EHV");
        a->renderer=0;gtk_combo_box_set_active(GTK_COMBO_BOX(a->renderer_box),0);
        GtkWidget *save=gtk_grid_get_child_at(GTK_GRID(grid),2,1);
        gtk_button_clicked(GTK_BUTTON(save));
        g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a->preset_buttons[0])),==,"PI6EHV");
        g_assert_cmpint(a->active_preset,==,0); /* Saving alone does not select. */
        preset_one=preset_snapshot(a);
        select_standard(a->standard_box,1);
        g_key_file_set_double(a->config,"b210","gain",53);
        g_key_file_set_string(a->config,"b210","args","type=b200");
        a->iq_view.floor=-142;a->iq_view.meter.span=70;
        gtk_entry_set_text(GTK_ENTRY(a->preset_labels[1]),"Satellite");
        gtk_button_clicked(GTK_BUTTON(gtk_grid_get_child_at(GTK_GRID(grid),2,2)));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),2);
        select_standard(a->standard_box,4);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->dab_channel_box),0);
        gtk_entry_set_text(GTK_ENTRY(a->preset_labels[9]),"DAB 5A");
        gtk_button_clicked(GTK_BUTTON(gtk_grid_get_child_at(GTK_GRID(grid),2,10)));
        gtk_dialog_response(GTK_DIALOG(a->presets_dialog),GTK_RESPONSE_CLOSE);
        gtk_button_clicked(GTK_BUTTON(a->preset_buttons[9]));
        g_assert_cmpint(a->source,==,2);g_assert_cmpint(a->standard,==,4);
        g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->dab_channel_box)),==,0);
        g_assert_cmpint(a->active_preset,==,10);
        for (int i=0;i<10;++i)
            g_assert_cmpint(!!(gtk_widget_get_state_flags(a->hdmi_preset_rows[i]) & GTK_STATE_FLAG_SELECTED),==,i==9);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->hdmi_preset_rows[9])),==,"DAB 5A");
        char *disk=NULL;g_assert_true(g_file_get_contents(a->config_path,&disk,NULL,NULL));
        g_assert_cmpstr(disk,==,original_ini);g_free(disk);
        gtk_button_clicked(GTK_BUTTON(a->preset_buttons[0]));
        g_assert_false(a->running);g_assert_cmpint(a->active_preset,==,1);
        char *snapshot=preset_snapshot(a);g_assert_true(preset_equal(snapshot,preset_one));g_free(snapshot);
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->preset_buttons[0]),"preset-active"));
        /* Mode, hardware and display controls must all follow the snapshot. */
        gtk_button_clicked(GTK_BUTTON(a->preset_buttons[1]));
        g_assert_cmpint(a->standard,==,1);
        g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(a->standard_box)),==,"DVB-S2");
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(a->hardware_entries[2][0])),==,"type=b200");
        g_assert_cmpfloat(a->iq_view.floor,==,-142);g_assert_cmpfloat(a->iq_view.meter.span,==,70);
        gtk_button_clicked(GTK_BUTTON(a->preset_buttons[0]));
        gtk_button_clicked(GTK_BUTTON(a->power_button));g_assert_true(a->running);
        if (a->source==SOURCE_AFEDRI) {
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->hdmi_power)),==,"Connecting to Afedri…");
            a->afedri_receiving=TRUE;
            power_refresh(a);
        }
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->hdmi_power),"receiver-running"));
        presets_refresh(a);g_assert_cmpint(a->active_preset,==,1);
        gtk_button_clicked(GTK_BUTTON(a->preset_buttons[1]));
        g_assert_true(a->stopping);g_assert_cmpint(a->pending_preset,==,2);
        g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->hdmi_power),"receiver-stopping"));
        g_assert_cmpint(a->standard,==,0); /* Old settings retained until stopped. */
        phase=1;return G_SOURCE_CONTINUE;
    }
    if (a->running || a->stopping) return G_SOURCE_CONTINUE;
    g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->hdmi_power),"receiver-off"));
    g_assert_cmpint(a->pending_preset,==,0);g_assert_cmpint(a->active_preset,==,2);
    g_assert_cmpint(a->standard,==,1);
    select_standard(a->standard_box,0);
    presets_refresh(a);g_assert_cmpint(a->active_preset,==,0);
    g_assert_false(gtk_style_context_has_class(gtk_widget_get_style_context(a->preset_buttons[1]),"preset-active"));
    g_assert_false(gtk_widget_get_state_flags(a->hdmi_preset_rows[1]) & GTK_STATE_FLAG_SELECTED);
    /* Going back manually must not reactivate a preset. */
    select_standard(a->standard_box,1);
    presets_refresh(a);g_assert_cmpint(a->active_preset,==,0);
    char *path=g_strconcat(a->config_path,".presets.ini",NULL);GKeyFile *stored=g_key_file_new();
    g_assert_true(g_key_file_load_from_file(stored,path,G_KEY_FILE_NONE,NULL));
    char *label=g_key_file_get_string(stored,"preset1","label",NULL);
    g_assert_cmpstr(label,==,"PI6EHV");g_free(label);
    g_assert_true(g_key_file_has_key(stored,"preset2","settings",NULL));
    g_assert_true(g_key_file_has_key(stored,"preset10","settings",NULL));
    g_key_file_unref(stored);g_free(path);
    char *disk=NULL;g_assert_true(g_file_get_contents(a->config_path,&disk,NULL,NULL));
    g_assert_cmpstr(disk,==,original_ini);g_free(disk);g_free(original_ini);g_free(preset_one);
    a->exit_code=0;gtk_main_quit();puts("Preset layout, persistence, recall, stop and manual-change checks passed");
    return G_SOURCE_REMOVE;
}

static gboolean exercise_moon(gpointer data) {
    App *a=data;
    gtk_button_clicked(GTK_BUTTON(a->moon_item));
    g_assert_true(gtk_widget_get_visible(a->moon_dialog));
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->moon_enable)));
    g_key_file_set_string(a->config,"logging","my_locator","JO32ET");
    GtkRequisition initial, after;
    gtk_widget_get_preferred_size(a->moon_dialog,NULL,&initial);
    g_key_file_set_double(a->config,sources[a->source],"frequency",1299000000);
    const char *parts[]={"J","JN","JN4","JN47","JN47C","JN47CG"};
    for (unsigned i=0;i<G_N_ELEMENTS(parts);i++) {
        gtk_entry_set_text(GTK_ENTRY(a->moon_dx),parts[i]);
        if (i==0) {
            g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->moon_rows[0].distance)),"km"));
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_rows[1].distance)),==,"—");
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_shift)),==,"—");
        }
        gtk_widget_get_preferred_size(a->moon_dialog,NULL,&after);
        g_assert_cmpint(after.width,==,initial.width);
        g_assert_cmpint(after.height,==,initial.height);
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->moon_enable),TRUE);
    g_assert_true(moon_enabled(a));
    g_assert_null(moon_problem(a));
    a->running=TRUE;
    g_strlcpy(a->moon_rx,"JO32ET",sizeof(a->moon_rx));
    const char report[]="[moon] sample_utc=1802880540.000000 doppler=+2300.608 offset=+2300.608\n";
    record_log(a,report,sizeof(report)-1);
    moon_view_refresh(a);
    const char *label=gtk_label_get_text(GTK_LABEL(a->moon_time));
    g_assert_nonnull(strstr(label,"2027-02-17 16:09:00 UTC"));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_rows[0].locator)),==,"JO32ET");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_rows[1].locator)),==,"JN47CG");
    /* DE440s geometric station ranges (km), rounded display and model tolerance. */
    g_assert_cmpfloat_with_epsilon(g_ascii_strtod(gtk_label_get_text(GTK_LABEL(a->moon_rows[0].distance)),NULL),359631.88,20);
    g_assert_cmpfloat_with_epsilon(g_ascii_strtod(gtk_label_get_text(GTK_LABEL(a->moon_rows[1].distance)),NULL),359533.92,20);
    double legs=0;
    for (unsigned i=0;i<2;i++)
        legs+=g_ascii_strtod(gtk_label_get_text(GTK_LABEL(a->moon_rows[i].doppler)),NULL);
    g_assert_cmpfloat_with_epsilon(legs,2300.6,.16);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_shift)),==,"+2300.6 Hz");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_mixer)),==,"-2300.6 Hz");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_echo)),==,"1299.002300608 MHz");
    g_assert_false(gtk_widget_get_sensitive(a->moon_enable));
    a->running=FALSE; moon_view_refresh(a);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->moon_enable),FALSE);
    g_assert_false(moon_enabled(a));
    int original_source=a->source;
    a->source=SOURCE_FILE; a->running=TRUE; a->moon_sample_utc=0;
    g_key_file_set_double(a->config,"file","frequency",432100000);
    g_key_file_set_double(a->config,shift_section(a),"tune_shift_hz",1000);
    moon_view_refresh(a);
    label=gtk_label_get_text(GTK_LABEL(a->moon_time));
    g_assert_nonnull(strstr(label,"current UTC (display only)"));
    for (unsigned i=0;i<2;i++) g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->moon_rows[i].azimuth)),"°"));
    double doppler=0,echo=0;
    g_assert_cmpint(sscanf(gtk_label_get_text(GTK_LABEL(a->moon_shift)),"%lf",&doppler),==,1);
    g_assert_cmpint(sscanf(gtk_label_get_text(GTK_LABEL(a->moon_echo)),"%lf",&echo),==,1);
    g_assert_cmpfloat_with_epsilon(echo*1e6,432101000+doppler,.051);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->moon_mixer)),==,"—");
    a->moon_sample_utc=1802880540;
    moon_view_refresh(a);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->moon_time)),"2027-02-17 16:09:00 UTC · IQ sample time"));
    a->source=original_source; a->running=FALSE;
    gtk_dialog_response(GTK_DIALOG(a->moon_dialog),GTK_RESPONSE_CLOSE);
    gtk_main_quit(); return G_SOURCE_REMOVE;
}

static gboolean exercise_network_info(gpointer data) {
    App *a = data;
    const char *error = NULL;
    GtkWidget *options = gtk_widget_get_parent(a->status_endpoint_item);
    GList *items = gtk_container_get_children(GTK_CONTAINER(options));
    GtkButton *menu_item = NULL;
    for (GList *item = items; item; item = item->next) {
        char *label = NULL;
        g_object_get(item->data, "text", &label, NULL);
        if (!g_strcmp0(label, "Network information…")) menu_item = GTK_BUTTON(item->data);
        g_free(label);
    }
    g_list_free(items);
    g_assert_nonnull(menu_item);
    gtk_button_clicked(menu_item);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->network_label)), ==, "Status endpoint is disabled");
    g_assert_true(hdmi_monitor(a, 1));
    g_assert_true(gtk_widget_get_visible(a->network_overlay));
    gtk_button_clicked(menu_item);
    g_assert_null(a->network_dialog);
    g_assert_false(gtk_widget_get_visible(a->network_overlay));

    a->status_http = status_http_start("127.0.0.1", 0, network_status, network_constellation, network_pzn_logo,
                                       network_control, configured_tci_port, &a->messages, a, NULL);
    g_assert_nonnull(a->status_http);
    g_key_file_set_boolean(a->config, "status", "control", TRUE);
    g_assert_cmpstr(network_control(a, "network-info/on", &error), ==, "200 OK");
    GtkWidget *dialog = a->network_dialog;
    g_assert_cmpstr(network_control(a, "network-info/on", &error), ==, "200 OK");
    g_assert_true(a->network_dialog == dialog);
    char *expected = g_strdup_printf("127.0.0.1:%u (this computer only)", status_http_port(a->status_http));
    const char *popup = gtk_label_get_text(GTK_LABEL(a->network_label));
    g_assert_nonnull(strstr(popup, expected));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->network_overlay)), ==, popup);
    g_free(expected);
    g_assert_true(hdmi_monitor(a, 0));
    g_assert_true(hdmi_monitor(a, 1));
    g_assert_true(gtk_widget_get_visible(a->network_overlay));
    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CLOSE);
    g_assert_null(a->network_dialog);
    g_assert_false(gtk_widget_get_visible(a->network_overlay));
    g_assert_cmpstr(network_control(a, "network-info/on", &error), ==, "200 OK");
    g_assert_cmpstr(network_control(a, "network-info/off", &error), ==, "200 OK");
    g_assert_cmpstr(network_control(a, "network-info/off", &error), ==, "200 OK");
    g_assert_null(a->network_dialog);
    g_assert_false(gtk_widget_get_visible(a->network_overlay));
    status_http_stop(a->status_http);
    a->status_http = NULL;
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static gboolean exercise_fmatv_detector(gpointer data) {
    App *a=data;
    GtkComboBox *box=GTK_COMBO_BOX(a->fmatv_detector_box);
    select_standard(a->standard_box,STANDARD_FMATV);
    show_mode(NULL,a);
    g_assert_true(gtk_widget_get_mapped(a->fmatv_detector_box));
    g_assert_cmpint(gtk_combo_box_get_active(box),==,0);
    gtk_combo_box_set_active(box,1);
    g_assert_cmpint(a->fmatv_detector,==,1);

    int fd=g_file_open_tmp("linrad-test-detector-XXXXXX",&a->fmatv_control,NULL);
    g_assert_cmpint(fd,>=,0); close(fd);
    a->running=TRUE;
    gtk_widget_set_sensitive(a->controls,FALSE);
    g_assert_true(gtk_widget_is_sensitive(a->fmatv_detector_box));
    g_assert_cmpint(gtk_tree_model_iter_n_children(gtk_combo_box_get_model(box),NULL),==,3);
    gtk_combo_box_set_active(box,0);
    char *settings=NULL;
    g_assert_true(g_file_get_contents(a->fmatv_control,&settings,NULL,NULL));
    g_assert_true(g_str_has_suffix(settings," 0 0")); g_free(settings);
    GtkComboBox *audio=GTK_COMBO_BOX(a->fmatv_audio_box);
    g_assert_true(gtk_widget_is_sensitive(GTK_WIDGET(audio)));
    g_assert_cmpint(gtk_tree_model_iter_n_children(gtk_combo_box_get_model(audio),NULL),==,5);
    gtk_combo_box_set_active(audio,FM_SOUND_PAIR1);
    g_assert_cmpint(a->fmatv_audio,==,FM_SOUND_PAIR1);
    gtk_combo_box_set_active(audio,FM_SOUND_PAIR2);
    g_assert_cmpint(a->fmatv_audio,==,FM_SOUND_PAIR2);
    gtk_combo_box_set_active(audio,FM_SOUND_NICAM);
    collect_settings(a,FALSE);
    App restored={.config=g_key_file_new()};
    char *snapshot=g_key_file_to_data(a->config,NULL,NULL);
    g_assert_true(g_key_file_load_from_data(restored.config,snapshot,-1,G_KEY_FILE_NONE,NULL));
    g_free(snapshot);
    load_session(&restored);
    g_assert_cmpint(restored.fmatv_audio,==,FM_SOUND_NICAM);
    g_key_file_set_integer(restored.config,"fmatv","audio_source",99);
    load_session(&restored);
    g_assert_cmpint(restored.fmatv_audio,==,FM_SOUND_6);
    g_key_file_unref(restored.config);
    g_assert_true(g_file_get_contents(a->fmatv_control,&settings,NULL,NULL));
    g_assert_true(g_str_has_suffix(settings," 0 1")); g_free(settings);
    g_key_file_set_boolean(a->config,"status","control",TRUE);
    const char *error=NULL;
    g_assert_cmpstr(network_control(a,"fmatv/fmdetector/fm2",&error),==,"200 OK");
    g_assert_cmpint(gtk_combo_box_get_active(box),==,2);
    g_assert_true(g_file_get_contents(a->fmatv_control,&settings,NULL,NULL));
    g_assert_true(g_str_has_suffix(settings," 2 1")); g_free(settings);
    g_unlink(a->fmatv_control); g_clear_pointer(&a->fmatv_control,g_free);
    a->running=FALSE;
    gtk_widget_set_sensitive(a->controls,TRUE);
    select_standard(a->standard_box,2);
    g_assert_false(gtk_widget_get_mapped(a->fmatv_detector_box));
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

/* The config supplies a PAL colour IQ recording at least one second long. */
static gboolean exercise_fmatv(gpointer data) {
    App *a=data;
    static int ticks, phase;
    static GtkAllocation service_size, video_size;
    GtkWidget *analog_page=gtk_stack_get_child_by_name(GTK_STACK(a->analog_service.stack),"fmatv");
    g_assert_cmpint(++ticks,<,150);
    if (!phase) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box), SOURCE_FILE);
        select_standard(a->standard_box, 0);
        g_assert_cmpstr(gtk_stack_get_visible_child_name(GTK_STACK(a->analog_service.stack)),==,"digital");
        /* The original FM-ATV layout used the digital service page with no output button. */
        gtk_widget_hide(a->video_view.output_button);
        gtk_widget_hide(analog_page);
        phase=-1;
        return G_SOURCE_CONTINUE;
    } else if (phase==-1) {
        gtk_widget_get_allocation(a->decoder_view.service_frame,&service_size);
        gtk_widget_get_allocation(a->video_view.area,&video_size);
        gtk_widget_show(analog_page);
        g_key_file_set_string(a->config,"logging","my_callsign","PA0TEST");
        g_key_file_set_string(a->config,"logging","my_locator","JO21QK");
        select_standard(a->standard_box, STANDARD_FMATV);
        g_assert_cmpstr(gtk_stack_get_visible_child_name(GTK_STACK(a->analog_service.stack)),==,"fmatv");
        decoder_tick(a);
        g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(a->analog_service.lamps[0])),"#888888"));
        g_assert_true(gtk_widget_get_sensitive(a->power_button));
        g_assert_true(hdmi_monitor(a,1));
        const char *error=NULL;
        g_key_file_set_boolean(a->config,"status","control",TRUE);
        g_assert_cmpstr(network_control(a,"fmatv/fmdetector/fm1",&error),==,"200 OK");
        filter_apply(a,8000000,TRUE);
        gtk_button_clicked(GTK_BUTTON(a->power_button));
        g_assert_true(a->running);
        phase=-2;
    } else if (phase==-2) {
        g_mutex_lock(&a->video_view.mutex);
        gboolean mono=a->video_view.analog_fields && a->video_view.analog_info.enabled==FMATV_SYNC &&
            a->video_view.analog_info.fm_mode==1;
        g_mutex_unlock(&a->video_view.mutex);
        if (!mono) return G_SOURCE_CONTINUE;
        g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->fmatv_detector_box)),==,1);
        g_assert_true(gtk_widget_is_sensitive(a->fmatv_detector_box));
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->fmatv_detector_box),2);
        filter_apply(a,10500000,TRUE);
        phase=-3;
    } else if (phase==-3) {
        g_mutex_lock(&a->video_view.mutex);
        gboolean applied=a->video_view.analog_info.fm_mode==2 &&
            (a->video_view.analog_info.enabled & FMATV_BURST);
        g_mutex_unlock(&a->video_view.mutex);
        if (!applied) return G_SOURCE_CONTINUE;
        decoder_tick(a);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->analog_service.detector)),==,"FM2");
        const char *error=NULL;
        g_assert_cmpstr(network_control(a,"fmatv/fmdetector/fm0",&error),==,"200 OK");
        phase=1;
    } else if (phase==1 && a->video_view.hdmi_state==HDMI_VIDEO) {
        VideoView *v=&a->video_view;
        g_mutex_lock(&v->mutex);
        gboolean locked=(v->analog_info.detected & (FMATV_SYNC|FMATV_BURST))==(FMATV_SYNC|FMATV_BURST);
        gboolean colour=FALSE;
        for (unsigned i=0; i<v->width*v->height; i+=19) {
            const guint32 rgb=((guint32 *)v->frame)[i];
            if (abs((int)(rgb&255)-(int)((rgb>>16)&255))>40) { colour=TRUE; break; }
        }
        g_mutex_unlock(&v->mutex);
        if (!locked || !colour) return G_SOURCE_CONTINUE;
        decoder_tick(a);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->analog_service.detector)),==,"FM0");
        g_assert_cmpint(gtk_widget_get_allocated_width(a->decoder_view.service_frame),==,service_size.width);
        g_assert_cmpint(gtk_widget_get_allocated_height(a->decoder_view.service_frame),==,service_size.height);
        g_assert_cmpint(gtk_widget_get_allocated_width(v->area),==,video_size.width);
        g_assert_cmpint(gtk_widget_get_allocated_height(v->area),==,video_size.height);
        g_assert_true(gtk_widget_get_mapped(v->area));
        g_assert_true(gtk_widget_get_mapped(v->hdmi_area));
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->analog_service.caption))," UTC  PA0TEST  JO21QK"));
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->analog_service.lamps[2])),"0/6"));
        g_assert_cmpfloat(v->aspect,==,4./3);
        g_assert_false(gtk_widget_get_visible(a->scatter_box));
        g_assert_true(gtk_widget_get_mapped(a->framestack_box));
        gtk_button_clicked(GTK_BUTTON(a->framestack_box));
        g_assert_true(v->framestack_enabled);
        decoder_tick(a);
        g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(a->analog_service.lamps[0])),"#36d866"));
        g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(a->analog_service.lamps[2])),"#4098ef"));
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->analog_service.values[1])),"Hz"));
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->analog_service.values[2])),"Hz"));
        phase=2;
    } else if (phase==2) {
        VideoView *v=&a->video_view;
        g_mutex_lock(&v->mutex);
        gboolean received=!v->framestack_reset && v->stack_fields==6;
        g_mutex_unlock(&v->mutex);
        if (!received) return G_SOURCE_CONTINUE;
        decoder_tick(a);
        g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(a->analog_service.lamps[2])),"#36d866"));
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->analog_service.lamps[2])),"6/6"));
        g_assert_cmpint(atoi(gtk_label_get_text(GTK_LABEL(a->analog_service.values[3]))),>=,6);
        g_key_file_set_boolean(a->config,"status","control",TRUE);
        const char *error=NULL;
        g_assert_cmpstr(network_control(a,"fmatv/framestack/on",&error),==,"200 OK");
        g_mutex_lock(&v->mutex);
        g_assert_false(v->framestack_reset);
        g_mutex_unlock(&v->mutex);
        g_assert_cmpstr(network_control(a,"fmatv/framestack/off",&error),==,"200 OK");
        g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->framestack_box)));
        g_assert_true(a->running);
        g_assert_cmpint(v->hdmi_state,==,HDMI_VIDEO);
        gtk_button_clicked(GTK_BUTTON(a->power_button));
        phase=3;
    } else if (phase==3 && !a->running) {
        g_assert_false(a->video_view.ready);
        hdmi_monitor(a,0);
        gtk_main_quit();
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

/* The input config supplies an AM SECAM D/K recording with 6.5 MHz sound. */
static gboolean exercise_amatv(gpointer data) {
    App *a=data;
    static int phase,ticks;
    g_assert_cmpint(++ticks,<,160);
    if (!phase) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_FILE);
        select_standard(a->standard_box,STANDARD_AMATV);
        filter_apply(a,1000000,FALSE);
        filter_step(a,-1);
        g_assert_false(g_key_file_get_boolean(a->config,"file","filter_enabled",NULL));
        g_assert_cmpint(g_key_file_get_integer(a->config,"file","filter_bandwidth",NULL),==,950000);
        gtk_button_clicked(GTK_BUTTON(a->filter_box));
        g_assert_true(g_key_file_get_boolean(a->config,"file","filter_enabled",NULL));
        gtk_button_clicked(GTK_BUTTON(a->filter_box));
        g_assert_false(g_key_file_get_boolean(a->config,"file","filter_enabled",NULL));
        show_mode(NULL,a);
        g_assert_true(gtk_widget_get_mapped(a->amatv_sound_box));
        g_assert_false(gtk_widget_get_mapped(a->fmatv_detector_box));
        g_assert_cmpint(amatv_sound_hz(a),==,5500000);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->amatv_sound_box),1);
        g_assert_cmpint(amatv_sound_hz(a),==,6000000);
        gtk_button_clicked(GTK_BUTTON(a->power_button));
        g_assert_true(a->running);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->amatv_detector_box),AM_HYBRID);
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->amatv_norm_box),1);
        g_assert_cmpint(amatv_sound_hz(a),==,6500000);
        gtk_button_clicked(GTK_BUTTON(a->framestack_box));
        g_assert_true(a->video_view.framestack_enabled);
        phase=1;
    } else if (phase==1) {
        VideoView *v=&a->video_view;
        g_mutex_lock(&v->mutex);
        gboolean ready=v->stack_fields==6 && (v->analog_info.enabled&AMATV_HYBRID) && (v->analog_info.detected&(7|AMATV_CARRIER))==(7|AMATV_CARRIER);
        g_mutex_unlock(&v->mutex);
        if (!ready) return G_SOURCE_CONTINUE;
        decoder_tick(a);
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->analog_service.lamps[2])),"6/6"));
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->analog_service.lamps[3])),"6.5 MHz"));
        gtk_button_clicked(GTK_BUTTON(a->power_button));
        phase=2;
    } else if (!a->running) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(a->amatv_norm_box),0);
        g_assert_cmpint(amatv_sound_hz(a),==,6000000);
        gtk_main_quit();
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

/* A paced IQ file with real WVT8/Opus or WVT8/Codec2 records exercises the
 * render path, including the TS demux inside the embedded VLC instance. */
static gboolean exercise_avm_playback(gpointer data) {
    App *a=data;
    static gboolean started, rendered, spectrum_received, symbols_received;
    static gint64 deadline;
    if (!started) {
        started=TRUE;
        g_assert_cmpint(a->standard,==,STANDARD_AVM);
        g_assert_true(gtk_widget_get_visible(a->video_frame));
        start_pipeline(a);
        g_assert_true(a->running);
        deadline=g_get_monotonic_time()+20*G_USEC_PER_SEC;
    }
    VideoView *v=&a->video_view;
    g_mutex_lock(&v->mutex);
    gboolean picture=v->ready && v->frame_time>0;
    g_mutex_unlock(&v->mutex);
    if (a->iq_view.avm.rows>=2 && a->iq_view.avm.received && gtk_widget_get_mapped(a->iq_view.avm.area)) spectrum_received=TRUE;
    if (a->decoder_view.points.count && gtk_widget_get_mapped(a->decoder_view.area)) symbols_received=TRUE;
    if (picture && v->player && libvlc_audio_get_track(v->player)>0) rendered=TRUE;
    if (!a->running || g_get_monotonic_time()>deadline) {
        g_assert_true(rendered);
        g_assert_true(symbols_received);
        g_assert_cmpint(spectrum_received,==,avm_tuning_waterfall(a));
        g_assert_false(a->running);
        gtk_main_quit();
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean exercise_avm(gpointer data) {
    App *a=data;
    select_standard(a->standard_box,STANDARD_AVM);
    show_mode(NULL,a);
    GtkWidget *submode=a->avm_submode_box;
    g_assert_true(gtk_widget_get_mapped(submode));
    gtk_container_check_resize(GTK_CONTAINER(a->mode_dialog));
    GtkWidget *fields[]={a->standard_box,submode,a->receiver_offset_box};
    GtkWidget *labels[]={gtk_grid_get_child_at(GTK_GRID(a->controls),0,0),a->avm_submode_label,a->shift_label};
    GtkAllocation first_field,first_label,previous;
    gtk_widget_get_allocation(fields[0],&first_field);
    gtk_widget_get_allocation(labels[0],&first_label);
    previous=first_field;
    for (unsigned i=1;i<G_N_ELEMENTS(fields);++i) {
        GtkAllocation field,label;
        gtk_widget_get_allocation(fields[i],&field);
        gtk_widget_get_allocation(labels[i],&label);
        g_assert_cmpint(field.x,==,first_field.x);
        g_assert_cmpint(label.x,==,first_label.x);
        g_assert_cmpint(field.y,>=,previous.y+previous.height);
        previous=field;
    }
    AvmSpectrum *waterfall=&a->iq_view.avm;
    gtk_combo_box_set_active(GTK_COMBO_BOX(submode),0);
    g_assert_true(gtk_widget_get_mapped(waterfall->area));
    g_assert_cmpint(waterfall->brightness,==,iq_view_saved_level(a->config,"avm_brightness_db",-12,-24,24));
    avm_waterfall_set_level(waterfall,-24);
    g_assert_false(gtk_widget_get_sensitive(waterfall->darker));
    gtk_button_clicked(GTK_BUTTON(waterfall->brighter));
    g_assert_cmpint(waterfall->brightness,==,-21);
    gtk_button_clicked(GTK_BUTTON(waterfall->darker));
    g_assert_cmpint(waterfall->brightness,==,-24);
    collect_settings(a,FALSE);
    g_assert_cmpint(g_key_file_get_integer(a->config,"display","avm_brightness_db",NULL),==,-24);
    g_assert_cmpstr(gtk_stack_get_visible_child_name(GTK_STACK(a->analog_service.stack)),==,"avm");
    for (unsigned i=0;i<G_N_ELEMENTS(avm_profiles);++i) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(submode),i);
        char *label=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(submode));
        char *prefix=g_strconcat(avm_profiles[i],i<6 ? "-QPSK  ·" : "  ·",NULL);
        g_assert_true(g_str_has_prefix(label,prefix));
        g_free(prefix);
        g_free(label);
        monitor_tick(a);
        g_assert_true(gtk_widget_get_mapped(a->decoder_view.area));
        const int spans[]={80000,160000,320000,0,0,0,80000,160000,320000};
        g_assert_cmpint(a->decoder_view.avm_8psk,==,i>=6);
        g_assert_cmpint(gtk_widget_get_mapped(waterfall->area),==,spans[i]>0);
        g_assert_cmpfloat(2*waterfall->width,==,spans[i]);
        g_assert_cmpint(a->sr,==,avm_bandwidth[i]);
        g_assert_null(pipeline_problem(a));
        g_assert_cmpint(a->stage_count,==,2);
        g_assert_cmpstr(a->stages[1].args->pdata[3],==,avm_profiles[i]);
    }
    g_assert_true(gtk_widget_get_mapped(a->receiver_offset_box));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),-12);
    g_assert_cmpfloat(receiver_offset(a),==,-12000);
    char *command=describe(a);
    g_assert_nonnull(strstr(command,"'--filter-center' '-12000'"));
    g_assert_nonnull(strstr(command,"'--offset-hz' '-12000'"));
    g_free(command);
    GtkWidget *panel=gtk_stack_get_visible_child(GTK_STACK(a->analog_service.stack));
    GtkRequisition empty_min,empty_nat;
    gtk_widget_get_preferred_size(panel,&empty_min,&empty_nat);
    gtk_container_check_resize(GTK_CONTAINER(a->window));
    AvmService *service=&a->avm_service;
    GtkWidget *tracked[]={a->window,a->decoder_view.service_frame,a->video_frame,
                          service->lamps[0],service->lamps[1]};
    for (unsigned i=0;i<2;++i)
        g_assert_cmpfloat(gtk_label_get_xalign(GTK_LABEL(service->lamps[i])),==,0);
    GtkAllocation before[G_N_ELEMENTS(tracked)];
    for (unsigned i=0;i<G_N_ELEMENTS(tracked);++i)
        gtk_widget_get_allocation(tracked[i],&before[i]);
    const char *report="[avm] station=PE1ITR (CRC OK)\n[avm] message=test\n"
        "Fragment seq=33: OK  CFO=-2.5Hz  BER=0.0010  EVM=1.2%  DeepFade=0.00%  Time=0.04s\n";
    record_log(a,report,strlen(report));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_STATION])),==,"PE1ITR (CRC OK)");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_MESSAGE])),==,"test");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_SEQ])),==,"33");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_STATUS])),==,"OK");
    char expected_mer[32];
    g_snprintf(expected_mer,sizeof(expected_mer),"%.1f dB",38.4);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_MER])),==,expected_mer);
    avm_service_tick(service,TRUE);
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(service->lamps[1])),"#39b54a"));

    avm_service_line(service,"[avm] message=A long received message that would otherwise wrap across several lines in Service info");
    avm_service_line(service,"[avm] fragments=9999999 bytes=123456789012");
    for (unsigned state=0;state<2;++state) {
        if (state) {
            avm_service_reset(service);
            avm_service_tick(service,TRUE);
            g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(service->lamps[1])),"#888888"));
        }
        GtkRequisition min,nat;
        gtk_widget_get_preferred_size(panel,&min,&nat);
        g_assert_cmpint(min.width,==,empty_min.width);
        g_assert_cmpint(nat.width,==,empty_nat.width);
        g_assert_cmpint(min.height,==,empty_min.height);
        g_assert_cmpint(nat.height,==,empty_nat.height);
        gtk_container_check_resize(GTK_CONTAINER(a->window));
        for (unsigned i=0;i<G_N_ELEMENTS(tracked);++i) {
            GtkAllocation current;
            gtk_widget_get_allocation(tracked[i],&current);
            g_assert_cmpint(current.x,==,before[i].x);
            g_assert_cmpint(current.y,==,before[i].y);
            g_assert_cmpint(current.width,==,before[i].width);
            g_assert_cmpint(current.height,==,before[i].height);
        }
    }
    avm_service_line(service,"Fragment seq=34: CRC MISMATCH  CFO=+3.0Hz  BER=nan  EVM=0.0%  DeepFade=0.00%");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_STATUS])),==,"Mismatch");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_MER])),==,"—");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_BER])),==,"—");
    avm_service_line(service,"Fragment: INCOMPLETE (stream ended before enough samples arrived)");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(service->values[AVM_SEQ])),==,"—");
    select_standard(a->standard_box,0);
    g_assert_false(gtk_widget_get_visible(a->avm_submode_box));
    g_assert_false(gtk_widget_get_visible(a->iq_view.avm.frame));
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static gboolean exercise_diginicam(gpointer data) {
    App *a=data;
    select_standard(a->standard_box,STANDARD_DIGINICAM);
    show_mode(NULL,a);
    GtkWidget *submode=gtk_grid_get_child_at(GTK_GRID(a->pzn_controls),1,0);
    g_assert_true(gtk_widget_get_mapped(submode));
    g_assert_false(gtk_widget_get_visible(a->video_frame));
    g_assert_cmpstr(gtk_stack_get_visible_child_name(GTK_STACK(a->analog_service.stack)),==,"diginicam");
    g_assert_true(gtk_widget_get_visible(a->receiver_offset_box));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->receiver_offset_box),-50);
    g_assert_cmpfloat(receiver_offset(a),==,-50000);
    GtkComboBox *box=GTK_COMBO_BOX(submode);
    g_assert_cmpint(gtk_tree_model_iter_n_children(gtk_combo_box_get_model(box),NULL),==,PZN_MODES);
    for (int i=0;i<PZN_MODES;i++) {
        gtk_combo_box_set_active(box,i);
        g_assert_cmpint(a->stage_count,==,2);
        char *command=describe(a);
        g_assert_nonnull(strstr(command,"--decoder-worker=diginicam"));
        g_assert_nonnull(strstr(command,pzn_labels[i]));
        g_assert_nonnull(strstr(command,"'--filter-center' '-50000'"));
        g_assert_cmpstr(g_ptr_array_index(a->stages[1].args,5),==,"-50000");
        g_free(command);
    }
    gtk_combo_box_set_active(box,0);
    a->running=TRUE;
    const char report[]="[diginicam] mode=4 sync=4 good=96 bad_crc=2 sequence=7 aux=41D2 mer_db=18.7 id=AB<&123 \n";
    record_log(a,report,sizeof(report)-1);
    decoder_tick(a);
    g_assert_cmpint(gtk_widget_get_valign(a->pzn_service),==,GTK_ALIGN_START);
    g_assert_true(gtk_grid_get_child_at(GTK_GRID(a->pzn_service),0,0)==a->pzn_lamps[0]);
    const char *values[]={"Auto","PzN 112 DX","AB<&123","7","0x41D2","96","2","18.7 dB"};
    for (unsigned i=0;i<G_N_ELEMENTS(values);i++)
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->pzn_values[i])),==,values[i]);
    const char metadata[]="[pzn-info] 1 1 VGVzdA==\n[pzn-info] 2 1 VHdlZQ==\n"
                          "[pzn-info] 1 2 ZVPxAP/i\n[pzn-info] 1 3 AAI=\n";
    record_log(a,metadata,sizeof(metadata)-1);
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->pzn_description)),"Test"));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->pzn_description)),"UTC-00:30"));
    g_assert_false(gtk_widget_get_visible(a->pzn_logo));
    GdkPixbuf *pix=gdk_pixbuf_new(GDK_COLORSPACE_RGB,FALSE,8,320,180);
    gdk_pixbuf_fill(pix,0x346789ff);
    char *jpeg=NULL;
    gsize size=0;
    g_assert_true(gdk_pixbuf_save_to_buffer(pix,&jpeg,&size,"jpeg",NULL,NULL));
    g_object_unref(pix);
    int parts=(size+199)/200;
    for (int j=parts-1;j>=0;--j) {
        guint8 packet[203]={23,parts,j};
        size_t len=MIN(200,size-j*200);
        memcpy(packet+3,jpeg+j*200,len);
        char *encoded=g_base64_encode(packet,len+3);
        char *line=g_strdup_printf("[pzn-info] 1 4 %s\n",encoded);
        record_log(a,line,strlen(line));
        record_log(a,line,strlen(line));
        g_free(line);
        g_free(encoded);
        g_assert_cmpint(a->pzn_info.received,==,parts-j);
        g_assert_cmpint(gtk_widget_get_visible(a->pzn_logo),==,j==0);
    }
    gtk_container_check_resize(GTK_CONTAINER(a->window));
    GtkWidget *vu=a->decoder_view.audio_meter, *plot=a->iq_view.area;
    gint vu_x,logo_x,logo_y,meter_x,meter_y,service_y,constellation_y;
    g_assert_true(gtk_widget_translate_coordinates(vu,plot,0,0,&vu_x,NULL));
    g_assert_cmpint(vu_x+gtk_widget_get_allocated_width(vu),==,
                    gtk_widget_get_allocated_width(plot)-IQ_PLOT_RIGHT_MARGIN);
    g_assert_true(gtk_widget_translate_coordinates(a->pzn_logo,plot,0,0,&logo_x,&logo_y));
    GtkWidget *meter=a->iq_view.meter.area;
    g_assert_true(gtk_widget_translate_coordinates(meter,plot,0,0,&meter_x,&meter_y));
    GtkWidget *constellation=gtk_widget_get_parent(a->decoder_view.area);
    g_assert_true(gtk_widget_translate_coordinates(constellation,plot,0,0,NULL,&constellation_y));
    g_assert_true(gtk_widget_translate_coordinates(a->decoder_view.service_frame,plot,0,0,NULL,&service_y));
    g_assert_cmpint(logo_y,==,constellation_y);
    g_assert_cmpint(logo_y,==,service_y);
    g_assert_cmpint(logo_y,==,meter_y);
    g_assert_cmpint(logo_x,>=,meter_x+gtk_widget_get_allocated_width(meter));
    g_assert_cmpint(logo_x+PZN_LOGO_WIDTH,<=,vu_x);
    g_assert_cmpint(gtk_widget_get_allocated_width(a->pzn_logo),==,PZN_LOGO_WIDTH);
    g_assert_cmpint(gtk_widget_get_allocated_height(a->pzn_logo),==,PZN_LOGO_HEIGHT);
    GBytes *received=network_pzn_logo(a);
    g_assert_nonnull(received);
    g_assert_cmpmem(g_bytes_get_data(received,NULL),g_bytes_get_size(received),jpeg,size);
    g_free(jpeg);
    const char reset[]="[pzn-info] 1 0 \n";
    record_log(a,reset,sizeof(reset)-1);
    g_assert_false(gtk_widget_get_visible(a->pzn_logo));
    g_assert_null(network_pzn_logo(a));
    g_assert_null(a->pzn_info.rt);
    a->pzn_time-=3*G_USEC_PER_SEC;
    decoder_tick(a);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->pzn_values[2])),==,"—");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->pzn_values[7])),==,"—");
    const char sync_only[]="[diginicam] mode=0 sync=5 good=96 bad_crc=4 sequence=0 aux=0000 mer_db=13.2 id=\n";
    record_log(a,sync_only,sizeof(sync_only)-1);
    decoder_tick(a);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->pzn_values[7])),==,"13.2 dB");
    const char lost[]="[diginicam] mode=0 sync=0 good=96 bad_crc=4 sequence=0 aux=0000 mer_db=n/a id=\n";
    record_log(a,lost,sizeof(lost)-1);
    decoder_tick(a);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->pzn_values[7])),==,"—");
    a->running=FALSE;
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static gboolean exercise_wbfm_meter_height(gpointer data) {
    App *a=data;
    static int phase, initial_mode, compact_height;
    int meter_height=gtk_widget_get_allocated_height(a->iq_view.meter.area);
    if (!phase) {
        g_assert_false(gtk_widget_get_visible(a->decoder_view.audio_meter));
        initial_mode=a->standard;
        compact_height=meter_height;
        select_standard(a->standard_box,STANDARD_WBFM);
        phase++;
        return G_SOURCE_CONTINUE;
    }
    if (phase<=2) {
        g_assert_true(gtk_widget_get_mapped(a->decoder_view.audio_meter));
        g_assert_cmpint(meter_height,>,compact_height);
        g_assert_cmpint(meter_height,==,gtk_widget_get_allocated_height(a->decoder_view.service_frame));
        show_mode(NULL,a);
        GtkComboBox *detector=GTK_COMBO_BOX(a->wbfm_detector_box);
        g_assert_true(gtk_widget_get_mapped(GTK_WIDGET(detector)));
        gtk_widget_set_sensitive(a->controls,FALSE);
        g_assert_true(gtk_widget_is_sensitive(GTK_WIDGET(detector)));
        g_assert_cmpint(gtk_tree_model_iter_n_children(gtk_combo_box_get_model(detector),NULL),==,2);
        gtk_combo_box_set_active(detector,phase==1);
        g_assert_cmpint(wbfm_fft_detector(a),==,phase==1);
        gtk_widget_set_sensitive(a->controls,TRUE);
        select_standard(a->standard_box,phase==1 ? STANDARD_WBFM_OIRT : initial_mode);
        phase++;
        return G_SOURCE_CONTINUE;
    }
    g_assert_cmpint(meter_height,==,compact_height);
    g_assert_false(gtk_widget_get_visible(a->decoder_view.audio_meter));
    select_standard(a->standard_box,STANDARD_NICAM);
    g_assert_true(gtk_widget_get_visible(a->decoder_view.audio_meter));
    select_standard(a->standard_box,STANDARD_DIGINICAM);
    g_assert_true(gtk_widget_get_visible(a->decoder_view.audio_meter));
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static gboolean exercise_splatter_button(gpointer data) {
    App *a=data;
    g_assert_false(gtk_widget_get_visible(a->wbfm_splatter_button));
    a->standard=STANDARD_WBFM;
    const char *source=sources[a->source];
    g_key_file_set_double(a->config,source,"sample_rate",240000);
    scatter_refresh(a);
    g_assert_true(gtk_widget_get_visible(a->wbfm_splatter_button));
    g_assert_false(gtk_widget_is_sensitive(a->wbfm_splatter_button));
    g_key_file_set_double(a->config,source,"sample_rate",600000);
    scatter_refresh(a);
    GList *bar=gtk_container_get_children(GTK_CONTAINER(a->iq_view.filter_controls));
    g_assert_true(bar->data==a->filter_box && bar->next->data==a->wbfm_splatter_button);
    g_list_free(bar);
    g_assert_true(gtk_widget_is_sensitive(a->wbfm_splatter_button));
    int fd=g_file_open_tmp("linrad-test-toggle-XXXXXX",&a->wbfm_splatter_control,NULL);
    g_assert_cmpint(fd,>=,0); close(fd);
    for (int i=0;i<2;i++) {
        gtk_button_clicked(GTK_BUTTON(a->wbfm_splatter_button));
        char *value=NULL;
        g_assert_true(g_file_get_contents(a->wbfm_splatter_control,&value,NULL,NULL));
        g_assert_cmpstr(value,==,i ? "0" : "1"); g_free(value);
        g_assert_cmpint(g_key_file_get_boolean(a->config,"wbfm","splatter_killer",NULL),==,!i);
    }
    g_unlink(a->wbfm_splatter_control); g_clear_pointer(&a->wbfm_splatter_control,g_free);
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static gboolean exercise_pluto_buffer(gpointer data) {
    App *a=data;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),SOURCE_PLUTO);
    GtkWidget *grid=gtk_stack_get_child_by_name(GTK_STACK(a->hardware_stack),"pluto");
    GtkComboBox *box=GTK_COMBO_BOX(gtk_grid_get_child_at(GTK_GRID(grid),1,1));
    int configured=g_key_file_get_integer(a->config,"pluto","iio_buffer_samples",NULL);
    g_assert_cmpint(atoi(gtk_combo_box_get_active_id(box)),==,configured ? configured : 65536);
    g_assert_true(gtk_combo_box_set_active_id(box,"262144"));
    g_assert_cmpint(g_key_file_get_integer(a->config,"pluto","iio_buffer_samples",NULL),==,262144);
    char *pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"'--pluto-buffer-samples' '262144'"));
    g_free(pipeline);
    save_settings(a);
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

#include "contest_workflow.h"

static void exercise_waterfall_auto_floor(void) {
    IQView *view=g_new0(IQView,1);
    GKeyFile *config=g_key_file_new();
    GtkWidget *overlay=iq_view_create(view,config);
    g_object_ref_sink(overlay);
    g_assert_false(gtk_widget_get_sensitive(view->auto_floor));
    view->rows=1;
    view->span=80;
    for (int i=0;i<IQ_MONITOR_BINS;++i)
        view->frame.power[i]=i%4==0 ? -45 : -120;
    iq_view_receive(view);
    g_assert_true(gtk_widget_get_sensitive(view->auto_floor));
    gtk_button_clicked(GTK_BUTTON(view->auto_floor));
    g_assert_cmpfloat(view->floor, ==, -132);
    g_assert_cmpfloat(view->span, ==, 80);
    gtk_button_clicked(GTK_BUTTON(view->level_buttons[0]));
    iq_view_receive(view);
    g_assert_cmpfloat(view->floor, ==, -127);
    gtk_widget_destroy(overlay);
    g_object_unref(overlay);
    if (view->fd>=0) close(view->fd);
    g_key_file_unref(config);
    g_free(view);
}

int main(int argc, char **argv) {
    if (argc==2 && !strcmp(argv[1],"--test-waterfall")) {gtk_init(&argc,&argv);exercise_waterfall_auto_floor();return 0;}
    if (argc==3 && !strcmp(argv[1],"--test-contest")) {gtk_init(&argc,&argv);exercise_contest_workflow(argv[2]);return 0;}
    if (argc>1 && !strcmp(argv[1],"--test-bonding")) {gtk_init(&argc,&argv);exercise_bonding();return 0;}
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=bonding")) return dvbt_bonding_main(argc-1,argv+1);
    if (argc>1 && !strcmp(argv[1],"--test-sdr-status")) {
        exercise_sdr_status();
#ifdef HAVE_RTL_DVBT
        exercise_rtl_dvbt_status();
#endif
        return 0;
    }
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=dvbt2")) return dvbt2_backend_main(argc-1,argv+1);
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=leansdr")) return leansdr_backend_main(argc-1,argv+1);
    if (argc > 1 && !strcmp(argv[1], "--decoder-worker=dvbt"))
        return dvbt_backend_main(argc-1, argv+1);
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=fmatv")) return fmatv_worker(argc-1,argv+1);
    if (argc>1 && !strcmp(argv[1],"--decoder-worker=amatv")) return amatv_worker(argc-1,argv+1);
    gboolean amatv_test=argc==3 && !strcmp(argv[1],"--test-amatv");
    gboolean detector_test=argc==3 && !strcmp(argv[1],"--test-fmatv-detector");
    gboolean splatter_test=argc==3 && !strcmp(argv[1],"--test-splatter");
    gboolean playback_test=argc==3 && !strcmp(argv[1],"--test-avm-playback");
    gboolean avm_test=argc==3 && !strcmp(argv[1],"--test-avm");
    gboolean pzn_test=argc==3 && !strcmp(argv[1],"--test-diginicam");
    gboolean meter_test=argc==3 && !strcmp(argv[1],"--test-wbfm-meter");
    gboolean fmatv_test=argc==3 && !strcmp(argv[1],"--test-fmatv");
    gboolean preset_test=argc==3 && !strcmp(argv[1],"--test-presets");
    gboolean moon_test=argc==3 && !strcmp(argv[1],"--test-moon");
    gboolean network_test=argc==3 && !strcmp(argv[1],"--test-network-info");
    gboolean pluto_test=argc==3 && !strcmp(argv[1],"--test-pluto-buffer");
    if (playback_test || avm_test || pzn_test || pluto_test || amatv_test || detector_test || splatter_test || meter_test || fmatv_test || preset_test || moon_test || network_test) {--argc;++argv;}
    g_assert_cmpint(argc, ==, 2);
    App a = {.sr = 125000, .tune_fd = -1};
    a.config = g_key_file_new();
    a.config_path = g_canonicalize_filename(argv[1], NULL);
    a.directory = g_path_get_dirname(a.config_path);
    g_assert_true(g_key_file_load_from_file(a.config, a.config_path, G_KEY_FILE_KEEP_COMMENTS, NULL));
    if (playback_test) { source_defaults(&a); load_session(&a); a.renderer=RENDER_EMBEDDED; }
    if (avm_test) a.renderer=RENDER_EMBEDDED;
    signal(SIGPIPE, SIG_IGN);
    g_timeout_add(fmatv_test || amatv_test ? 50 : 150, playback_test ? exercise_avm_playback : avm_test ? exercise_avm : pzn_test ? exercise_diginicam : pluto_test ? exercise_pluto_buffer : amatv_test ? exercise_amatv : detector_test ? exercise_fmatv_detector : splatter_test ? exercise_splatter_button : meter_test ? exercise_wbfm_meter_height : fmatv_test ? exercise_fmatv : network_test ? exercise_network_info : moon_test ? exercise_moon : preset_test ? exercise_presets : exercise, &a);
    gui(&a,FALSE);
    g_assert_false(a.running);
    g_assert_cmpint(a.exit_code, ==, 0);
    clear_stages(&a); g_key_file_unref(a.config); g_free(a.directory); g_free(a.config_path);
    return 0;
}
