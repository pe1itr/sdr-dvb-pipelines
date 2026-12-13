/* DAB controls, snapshot attribution and station selection; no radio hardware. */
#define main application_main
#include "../src/linrad_dvb.c"
#undef main
#include "../components/dab/country.h"

static void check_network_snapshot(App *a) {
    char *encoded=network_status(a);
    json_object *root=json_tokener_parse(encoded), *dab=NULL, *fresh=NULL;
    g_assert_true(json_object_object_get_ex(root,"dab",&dab));
    g_assert_nonnull(dab);
    g_assert_true(json_object_object_get_ex(root,"telemetry_fresh",&fresh));
    g_assert_false(json_object_get_boolean(fresh)); /* Receiver is still stopped. */
    json_object_put(root);g_free(encoded);
    gboolean running=a->running;a->running=TRUE;
    gint64 stamp=a->dab.snapshot_time;a->dab.snapshot_time=g_get_monotonic_time()-3*G_USEC_PER_SEC;
    encoded=network_status(a);root=json_tokener_parse(encoded);
    json_object_object_get_ex(root,"telemetry_fresh",&fresh);g_assert_false(json_object_get_boolean(fresh));
    json_object_put(root);g_free(encoded);a->dab.snapshot_time=stamp;a->running=running;
    status(a,"Test error: \"device\" unavailable · ontvanger");a->exit_code=1;
    encoded=network_status(a);root=json_tokener_parse(encoded);g_assert_nonnull(root);
    json_object *state=NULL,*log=NULL;
    json_object_object_get_ex(root,"state",&state);g_assert_cmpstr(json_object_get_string(state),==,"error");
    json_object_object_get_ex(root,"recent_log",&log);
    g_assert_nonnull(strstr(json_object_get_string(log),"device"));
    json_object_put(root);g_free(encoded);a->exit_code=0;
    char *large=g_strnfill(70000,'x');status_log_append(a,large);g_free(large);
    g_assert_cmpuint(a->status_log->len,<=,65536);
}

static GtkWidget *tii_cell_at(App *a,int column,int row) {
    GtkWidget *cell=gtk_grid_get_child_at(GTK_GRID(a->dab.tii_rows),column,row);
    g_assert_nonnull(cell);return cell;
}

static void mode_window_size(App *a,int *width,int *height) {
    // Window sizing is asynchronous: allow GTK and the display backend to
    // finish allocation before inspecting the actual window, not its request.
    gint64 deadline=g_get_monotonic_time()+250000;
    while (g_get_monotonic_time()<deadline) {
        g_main_context_iteration(NULL,FALSE);
        g_usleep(1000);
    }
    gtk_window_get_size(GTK_WINDOW(a->mode_dialog),width,height);
}

static void exercise_mode_window_size(App *a) {
    int large_width,large_height,small_width,small_height,width,height;
    show_mode(NULL,a);
    mode_window_size(a,&large_width,&large_height);
    select_standard(a->standard_box,0);
    mode_window_size(a,&small_width,&small_height);
    g_assert_cmpint(small_height,<,large_height);
    g_assert_cmpint(small_width,<=,large_width);
    // Reopening a previously enlarged popup must also fit the current fields.
    gtk_widget_hide(a->mode_dialog);
    gtk_window_resize(GTK_WINDOW(a->mode_dialog),large_width,large_height);
    show_mode(NULL,a);
    mode_window_size(a,&width,&height);
    g_assert_cmpint(height,==,small_height);
    g_assert_cmpint(width,==,small_width);
    select_standard(a->standard_box,4);
    mode_window_size(a,&width,&height);
    g_assert_cmpint(height,>=,large_height);
    gtk_widget_hide(a->mode_dialog);
}

static gboolean exercise_dab_lifecycle(gpointer data) {
    App *a=data;
    static int phase,ticks;static GPid old_decoder,old_source;
    g_assert_cmpint(++ticks,<,150);
    if (!phase) {
        g_assert_true(a->running);g_assert_false(a->stopping);
        old_decoder=a->stages[1].pid;old_source=a->stages[0].pid;
        g_assert_true(old_decoder!=0);
        tune_step(a,-1);g_assert_false(a->stopping);g_assert_cmpuint(a->dab.generation,==,1);++phase;
    } else if (phase==1 && a->running && !a->stopping && a->dab.snapshot && dab_view_number(&a->dab,"generation")==1 && !dab_view_number(&a->dab,"tuning")) {
        g_assert_true(a->stages[1].pid==old_decoder);
        g_assert_true(a->stages[0].pid==old_source);g_assert_null(a->scatter_backend);
        g_assert_cmpint(a->stage_count,==,2);
        char *state_path=g_build_filename(a->dab.directory,"state.json",NULL);
        g_assert_false(g_file_test(state_path,G_FILE_TEST_EXISTS));g_free(state_path);

        // Coalesce rapid A -> B -> A changes without restarting either process.
        tune_step(a,1);tune_step(a,-1);g_assert_cmpuint(a->dab.generation,==,3);++phase;
    } else if (phase==2 && a->dab.snapshot && dab_view_number(&a->dab,"generation")==3 && !dab_view_number(&a->dab,"tuning")) {
        g_assert_true(a->stages[1].pid==old_decoder);g_assert_true(a->stages[0].pid==old_source);
        power_clicked(NULL,a);++phase;
    } else if (phase==3 && !a->running) {
        g_assert_false(a->stopping);
        g_assert_cmpint(a->exit_code,==,0);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_free_box),TRUE);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->dab_frequency_box),5700.0);
        power_clicked(NULL,a);++phase;
    } else if (phase==4 && a->running && !a->stopping) {
        old_decoder=a->stages[1].pid;old_source=a->stages[0].pid;
        tune_step(a,1);g_assert_cmpuint(a->dab.generation,==,1);++phase;
    } else if (phase==5 && a->dab.snapshot && dab_view_number(&a->dab,"generation")==1 && !dab_view_number(&a->dab,"tuning")) {
        g_assert_true(a->stages[1].pid==old_decoder);g_assert_true(a->stages[0].pid==old_source);
        g_assert_cmpfloat(dab_view_number(&a->dab,"frequency"),==,5700001250.0);
        g_assert_cmpstr(dab_view_text(&a->dab,"channel"),==,"free");
        g_key_file_set_boolean(a->config,"status","control",TRUE);
        const char *error=NULL;
        g_assert_cmpstr(network_control(a,"frequency/5A",&error),==,"200 OK");
        g_assert_false(dab_free_tuning(a));
        ++phase;
    } else if (phase==6 && a->dab.snapshot && dab_view_number(&a->dab,"generation")==2 && !dab_view_number(&a->dab,"tuning")) {
        g_assert_true(a->stages[1].pid==old_decoder);g_assert_true(a->stages[0].pid==old_source);
        g_assert_cmpstr(dab_view_text(&a->dab,"channel"),==,"5A");
        g_assert_cmpfloat(dab_view_number(&a->dab,"frequency"),==,174928000);
        power_clicked(NULL,a);++phase;
    } else if (phase==7 && !a->running) {
        g_assert_false(a->stopping);g_assert_cmpint(a->exit_code,==,0);
        gtk_main_quit();return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean exercise_dab(gpointer data) {
    App *a=data;
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->source_box),2);
    select_standard(a->standard_box,0);
    g_key_file_remove_key(a->config,"b210","rx_input",NULL);
    g_key_file_set_string(a->config,"b210","antenna","RX2");
    show_config(NULL,a);
    GtkComboBoxText *ports=GTK_COMBO_BOX_TEXT(a->b210_input_box);
    char *selected_port=gtk_combo_box_text_get_active_text(ports);
    g_assert_cmpstr(selected_port,==,"RX1");g_free(selected_port);
    const char *expected_ports[]={"TRX1","RX1","RX2","TRX2"};
    for (unsigned i=0;i<G_N_ELEMENTS(expected_ports);++i) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(ports),i);
        selected_port=gtk_combo_box_text_get_active_text(ports);
        g_assert_cmpstr(selected_port,==,expected_ports[i]);g_free(selected_port);
        char *preview=describe(a);
        char *option=g_strdup_printf("'--b210-input' '%s'",expected_ports[i]);
        g_assert_nonnull(strstr(preview,option));g_free(option);g_free(preview);
    }
    gtk_widget_hide(a->config_dialog);
    select_standard(a->standard_box,4);
    g_assert_cmpint(a->sr,==,1536000);
    g_assert_null(receiver_offset_problem(a));
    g_assert_true(gtk_widget_get_visible(a->dab.info));
    g_assert_true(gtk_widget_get_visible(gtk_widget_get_parent(a->decoder_view.area)));
    g_assert_true(gtk_widget_get_visible(a->decoder_view.service_frame));
    g_assert_true(gtk_widget_get_parent(a->dab.tii_button)==a->iq_view.filter_controls);
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a->dab.tii_button)),==,"TII");
    g_assert_false(gtk_style_context_has_class(gtk_widget_get_style_context(a->dab.tii_button),"information-ready"));
    g_assert_false(gtk_widget_get_visible(a->scatter_box));
    g_assert_false(gtk_widget_get_visible(a->information.buttons[0]));
    g_assert_false(gtk_widget_get_visible(a->information.buttons[1]));
    g_assert_false(gtk_widget_get_visible(a->programs.frame));
    g_assert_false(gtk_widget_get_visible(a->video_frame));
    g_assert_cmpint(a->stage_count,==,2);
    g_assert_nonnull(strstr(a->stages[1].args->pdata[0],"dab_worker"));
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)),"12C · 227.360000"));
    gtk_button_clicked(GTK_BUTTON(a->dab_next));
    g_assert_cmpstr(dab_channels[dab_channel(a)].name,==,"12D");
    gtk_button_clicked(GTK_BUTTON(a->dab_previous));
    g_assert_cmpstr(dab_channels[dab_channel(a)].name,==,"12C");
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->dab_channel_box),0);
    gtk_button_clicked(GTK_BUTTON(a->dab_previous));
    g_assert_cmpint(dab_channel(a),==,0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->dab_channel_box),DAB_CHANNEL_COUNT-1);
    gtk_button_clicked(GTK_BUTTON(a->dab_next));
    g_assert_cmpint(dab_channel(a),==,DAB_CHANNEL_COUNT-1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_free_box),TRUE);
    g_assert_false(gtk_widget_get_sensitive(a->dab_channel_box));
    g_assert_true(gtk_widget_get_sensitive(a->dab_frequency_box));
    g_assert_true(gtk_widget_get_sensitive(a->step_box));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->dab_frequency_box),145.500123);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(a->step_box),1250);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->frequency_display)),==,"145.500123 MHz");
    gtk_button_clicked(GTK_BUTTON(a->dab_next));
    g_assert_cmpfloat(dab_frequency(a),==,145501373);
    gtk_button_clicked(GTK_BUTTON(a->dab_previous));
    g_assert_cmpfloat(dab_frequency(a),==,145500123);
    g_assert_cmpint(dab_channel(a),==,DAB_CHANNEL_COUNT-1);
    save_settings(a);
    GKeyFile *saved=g_key_file_new();
    g_assert_true(g_key_file_load_from_file(saved,a->config_path,0,NULL));
    g_assert_true(g_key_file_get_boolean(saved,"dab","free_tuning",NULL));
    g_assert_cmpfloat(g_key_file_get_double(saved,"dab","frequency_hz",NULL),==,145500123);
    g_key_file_unref(saved);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_free_box),FALSE);
    g_assert_true(gtk_widget_get_sensitive(a->dab_channel_box));
    g_assert_false(gtk_widget_get_sensitive(a->dab_frequency_box));
    g_assert_cmpfloat(dab_frequency(a),==,239200000);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_mixer_box),TRUE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_lo_box),TRUE);
    char *pipeline=describe(a);
    g_assert_nonnull(strstr(pipeline,"'--dab-if' '53000000'"));
    g_assert_nonnull(strstr(pipeline,"'--dab-lo-output'"));g_free(pipeline);
    show_config(NULL,a);
    gtk_combo_box_set_active(GTK_COMBO_BOX(ports),0);
    g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(a->dab_input_box)),==,0);
    gtk_widget_hide(a->config_dialog);
    g_assert_nonnull(receiver_offset_problem(a));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->dab_input_box),1);
    g_assert_null(receiver_offset_problem(a));
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->dab_profile_box),2);
    pipeline=describe(a);g_assert_nonnull(strstr(pipeline,"'--profile' 'aircraft'"));g_free(pipeline);

    const char *json="{\"channel\":\"9C\",\"frequency\":206352000,\"ensemble\":\"Test ensemble\","
        "\"synced\":1,\"signal_synced\":1,\"audio_active\":1,\"station\":\"Station one\",\"snr\":15.5,\"cfo\":120,\"mer\":12.5,"
        "\"scope_sequence\":1,\"scope_age_ms\":20,\"constellation\":[0.7,0.7,-0.7,-0.7],"
        "\"iq_queue_ms\":125,\"iq_queue_peak_ms\":500,\"audio_queue_frames\":2,\"audio_queue_peak_frames\":8,"
        "\"dropped_audio\":3,\"alsa_underruns\":4,\"dropped_dx\":5,\"dx_decode_ms\":6500,"
        "\"radio_ensemble\":\"Test ensemble\",\"ueid\":14909596,\"observed\":1793989196,\"radio_available\":1,"
        "\"services\":[{\"id\":4660,\"label\":\"Station one\",\"bitrate\":96},{\"id\":4661,\"label\":\"Station two\",\"bitrate\":64}],"
        "\"tii\":[{\"main\":19,\"sub\":4,\"confidence\":0.9,\"hits\":12,\"confirmed\":1,\"ambiguous\":0},"
        "{\"main\":46,\"sub\":15,\"confidence\":0.5,\"hits\":6,\"confirmed\":1,\"ambiguous\":1}]}";
    dab_view_feed(&a->dab,json,strlen(json));dab_view_feed(&a->dab,"\n",1);
    dab_view_tick(&a->dab,TRUE);
    check_network_snapshot(a);
    g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(a->dab.tii_button),"information-ready"));
    g_assert_true(gtk_widget_get_visible(a->decoder_view.country));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->decoder_view.country)),==,"NL");
    g_assert_cmpstr(dab_country_code(0xE08001),==,"PS");
    g_assert_cmpstr(dab_country_code(0xE0D001),==,"DE");
    g_assert_cmpstr(dab_country_code(0xE01001),==,"DE");
    g_assert_cmpstr(dab_country_code(0xE1C001),==,"GB");
    g_assert_cmpstr(dab_country_code(0xF03001),==,"AU");
    g_assert_cmpstr(dab_country_code(0x008001),==,"");
    g_assert_cmpstr(dab_country_code(0xE30001),==,"");
    g_assert_cmpstr(dab_country_code(0xE38001),==,"NL");
    g_assert_cmpstr(dab_country_code(0xE48001),==,"PT");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(a->dab.label)),"Test ensemble"));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->decoder_view.provider)),==,"Station one");
    g_assert_cmpuint(a->decoder_view.status.locks,==,15);
    g_assert_cmpfloat(a->decoder_view.status.snr_db,==,15.5);
    g_assert_cmpuint(a->decoder_view.points.count,==,2);
    // Diagnostic values remain available in the snapshot without extra UI rows.
    g_assert_cmpfloat(dab_view_number(&a->dab,"iq_queue_ms"),==,125);
    g_assert_cmpfloat(dab_view_number(&a->dab,"dx_decode_ms"),==,6500);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(g_object_get_data(G_OBJECT(a->decoder_view.service),"caption"))),==,"Ensemble");
    const char *screenshot=g_getenv("LINRAD_DAB_SCREENSHOT");
    if (screenshot) {
        GtkRequisition minimum,natural;gtk_widget_get_preferred_size(a->window,&minimum,&natural);
        GtkAllocation allocation={0,0,1600,900};gtk_widget_size_allocate(a->window,&allocation);
        cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,
            gtk_widget_get_allocated_width(a->window),gtk_widget_get_allocated_height(a->window));
        cairo_t *cr=cairo_create(surface);gtk_widget_draw(a->window,cr);
        g_assert_cmpint(cairo_surface_write_to_png(surface,screenshot),==,CAIRO_STATUS_SUCCESS);
        cairo_destroy(cr);cairo_surface_destroy(surface);
    }
    GList *stations=gtk_container_get_children(GTK_CONTAINER(a->dab.stations));
    g_assert_cmpuint(g_list_length(stations),==,2);
    gtk_button_clicked(GTK_BUTTON(stations->data));g_list_free(stations);
    char *command=g_build_filename(a->dab.directory,"station",NULL), *selected=NULL;
    g_assert_true(g_file_get_contents(command,&selected,NULL,NULL));g_assert_cmpstr(selected,==,"0x1234\n");
    g_free(command);g_free(selected);
    gtk_button_clicked(GTK_BUTTON(a->dab.tii_button));
    g_assert_true(gtk_widget_get_visible(a->dab.tii_dialog));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,0,1))),==,"1904");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,1,1))),==,"90%");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,2,1))),==,"12");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,3,1))),==,"confirmed");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,4,1))),==,"New");
    GtkWidget *log=tii_cell_at(a,5,1);
    g_assert_true(gtk_widget_get_sensitive(log));gtk_button_clicked(GTK_BUTTON(log));
    g_assert_nonnull(a->reception_dialog);
    gtk_dialog_response(GTK_DIALOG(a->reception_dialog),GTK_RESPONSE_CANCEL);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,4,1))),==,"New");
    g_assert_false(gtk_widget_get_sensitive(tii_cell_at(a,5,2)));
    // A saved code on another ensemble must not hide this new transmitter.
    char *log_path=reception_log_path(a);
    g_assert_true(reception_log_append(log_path,(char *[]){"2026-11-06T12:00:00Z","206352000",
        "Other ensemble","","DAB","1904","file","","1536000","auto","","","","","","","","","","","","","",NULL},NULL));
    dab_view_refresh_tii(&a->dab);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,4,1))),==,"New");
    gtk_button_clicked(GTK_BUTTON(tii_cell_at(a,5,1)));
    gtk_dialog_response(GTK_DIALOG(a->reception_dialog),GTK_RESPONSE_ACCEPT);
    g_assert_null(a->reception_dialog);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,4,1))),==,"✓ Logged");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,4,2))),==,"New");
    // Reopening reads saved history, including a pre-existing spaced TII code.
    g_assert_true(reception_log_append(log_path,(char *[]){"2026-11-06T12:00:00Z","206352000",
        "Test ensemble","","DAB","46 15","file","","1536000","auto","","","","","","","","","","","","","",NULL},NULL));
    gtk_dialog_response(GTK_DIALOG(a->dab.tii_dialog),GTK_RESPONSE_CLOSE);
    gtk_button_clicked(GTK_BUTTON(a->dab.tii_button));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,4,2))),==,"✓ Logged");
    g_assert_false(gtk_widget_get_sensitive(tii_cell_at(a,5,2)));
    g_free(log_path);
    // Empty captures reset the indicator; an unknown ECC never guesses a country.
    const char *empty="{\"ueid\":32769,\"tii\":[]}\n";
    dab_view_feed(&a->dab,empty,strlen(empty));
    dab_view_tick(&a->dab,TRUE);
    g_assert_false(gtk_style_context_has_class(gtk_widget_get_style_context(a->dab.tii_button),"information-ready"));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->decoder_view.country)),==,"—");
    dab_view_feed(&a->dab,json,strlen(json));dab_view_feed(&a->dab,"\n",1);
    dab_view_tick(&a->dab,TRUE);
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(tii_cell_at(a,4,1))),==,"✓ Logged");
    dab_view_mute(&a->dab,TRUE);
    command=g_build_filename(a->dab.directory,"mute",NULL);
    g_assert_true(g_file_get_contents(command,&selected,NULL,NULL));g_assert_cmpstr(selected,==,"1");
    g_free(command);g_free(selected);
    dab_view_reset(&a->dab);
    g_assert_null(a->dab.snapshot);
    g_assert_false(gtk_style_context_has_class(gtk_widget_get_style_context(a->dab.tii_button),"information-ready"));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a->decoder_view.country)),==,"—");
    g_assert_cmpint(gtk_image_get_storage_type(GTK_IMAGE(a->dab.image)),==,GTK_IMAGE_EMPTY);
    GtkComboBox *modes=GTK_COMBO_BOX(a->standard_box);
    GtkTreeModel *model=gtk_combo_box_get_model(modes);
    const char *expected[]={"Video Modes","DVB-S","DVB-S2","DVB-T","DVB-T2","FM-ATV","AM-ATV","Audio Modes","DAB","WBFM-CCIR","WBFM-OIRT"};
    g_assert_cmpint(gtk_tree_model_iter_n_children(model,NULL),==,G_N_ELEMENTS(expected));
    for (unsigned i=0;i<G_N_ELEMENTS(expected);++i) {
        GtkTreeIter iter;
        gtk_tree_model_iter_nth_child(model,&iter,NULL,i);
        char *id=NULL;
        gtk_tree_model_get(model,&iter,gtk_combo_box_get_id_column(modes),&id,-1);
        char *label=NULL;
        gtk_tree_model_get(model,&iter,0,&label,-1);
        g_assert_cmpstr(label,==,expected[i]);
        g_assert_cmpstr(id,==,(i==0 || i==7) ? NULL : expected[i]);
        GtkCellArea *area=gtk_cell_layout_get_area(GTK_CELL_LAYOUT(modes));
        gtk_cell_area_apply_attributes(area,model,&iter,FALSE,FALSE);
        GList *cells=gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(modes));
        g_assert_cmpint(gtk_cell_renderer_get_sensitive(cells->data),==,id!=NULL);
        g_list_free(cells);
        g_free(label);
        g_free(id);
    }
    select_standard(a->standard_box,0);
    int width,height;
    mode_window_size(a,&width,&height);
    GtkWidget *service_frame=a->decoder_view.service_frame;
    int dvb_width=gtk_widget_get_allocated_width(service_frame);
    int dvb_height=gtk_widget_get_allocated_height(service_frame);
    select_standard(a->standard_box,STANDARD_WBFM_OIRT);
    gtk_widget_show_all(a->decoder_view.service_frame);
    g_assert_false(gtk_widget_get_visible(a->decoder_view.wbfm_peak));
    g_assert_false(gtk_widget_get_visible(a->decoder_view.wbfm_power));
    for (unsigned i=0;i<G_N_ELEMENTS(a->wbfm_mpx_captions);i++)
        g_assert_false(gtk_widget_get_visible(a->wbfm_mpx_captions[i]));
    select_standard(a->standard_box,STANDARD_WBFM);
    g_assert_true(gtk_widget_get_visible(a->decoder_view.wbfm_peak));
    g_assert_true(gtk_widget_get_visible(a->decoder_view.wbfm_power));
    mode_window_size(a,&width,&height);
    g_assert_true(gtk_widget_get_mapped(service_frame));
    g_assert_cmpint(gtk_widget_get_allocated_width(service_frame),==,dvb_width);
    g_assert_cmpint(gtk_widget_get_allocated_height(service_frame),==,dvb_height);
    GtkLabel *lamp=GTK_LABEL(a->decoder_view.stereo_lamp);
    g_assert_true(gtk_widget_get_mapped(GTK_WIDGET(lamp)));
    g_assert_nonnull(strstr(gtk_label_get_label(lamp),"#888888"));
    a->decoder_view.wbfm_stereo_time=g_get_monotonic_time();
    decoder_view_tick(&a->decoder_view,TRUE,"WBFM");
    g_assert_nonnull(strstr(gtk_label_get_label(lamp),"#36d866"));
    a->decoder_view.wbfm_stereo_time-=2*G_USEC_PER_SEC;
    decoder_view_tick(&a->decoder_view,TRUE,"WBFM");
    g_assert_nonnull(strstr(gtk_label_get_label(lamp),"#888888"));
    DecoderView *v=&a->decoder_view;
    v->wbfm_report_time=g_get_monotonic_time();
    v->wbfm_pi_unix=g_get_real_time()/G_USEC_PER_SEC;
    v->wbfm_report.signal_dbfs=-27.5f;
    v->wbfm_report.snr_db=14.5f;
    v->wbfm_report.mpx_peak_khz=82.5f;
    v->wbfm_report.mpx_power_dbr=-1.5f;
    v->wbfm_report.rds=(RdsInfo){.detected=1,.pi=0x0823,.ps_length=8,.rt_length=4,
        .ps={'D','X'},.rt={'C','a','f',0x82}};
    decoder_view_tick(v,TRUE,"WBFM");
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->rds_lamp)),"#36d866"));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->wbfm_peak)),==,"82.5 kHz (110%)");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->wbfm_power)),==,"-1.5 dBr");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->wbfm_snr)),==,"14.5 dB");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->wbfm_signal)),==,"-27.5 dBFS");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rds_fields[0])),==,"0823");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rds_fields[1])),==,"DX······");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rds_fields[2])),==,"Café");
    a->running=TRUE;
    show_reception_log(NULL,a);
    ReceptionEntry *entry=g_object_get_data(G_OBJECT(a->reception_dialog),"reception-entry");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_RDS_PI])),==,"0823");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_RDS_PS])),==,"DX······");
    gtk_dialog_response(GTK_DIALOG(a->reception_dialog),GTK_RESPONSE_CANCEL);
    a->running=FALSE;
    v->wbfm_report_time-=2*G_USEC_PER_SEC;
    v->wbfm_report.rds.detected=0;
    decoder_view_tick(v,TRUE,"WBFM");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->wbfm_snr)),==,"—");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->wbfm_signal)),==,"—");
    g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(v->rds_fields[0])),"UTC"));
    g_assert_nonnull(strstr(gtk_label_get_label(GTK_LABEL(v->rds_lamp)),"#888888"));
    decoder_view_stop(v);
    decoder_view_tick(&a->decoder_view,FALSE,"WBFM");
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(v->rds_fields[0])),==,"—");
    show_mode(NULL,a);
    g_assert_true(gtk_widget_get_visible(a->wbfm_controls));
    g_assert_false(gtk_widget_get_visible(a->video_frame));
    g_assert_false(gtk_widget_get_visible(a->fec_box));
    filter_apply(a,51000,TRUE);
    filter_step(a,-1);
    g_assert_cmpint(a->iq_view.bandwidth,==,50000);
    g_assert_true(a->iq_view.enabled);
    g_assert_null(pipeline_problem(a));
    filter_apply(a,49000,TRUE);
    g_assert_cmpint(a->iq_view.bandwidth,==,50000);
    filter_apply(a,50000,FALSE);
    GtkComboBox *emphasis=GTK_COMBO_BOX(gtk_grid_get_child_at(GTK_GRID(a->wbfm_controls),1,0));
    g_assert_cmpint(gtk_combo_box_get_active(emphasis),==,1);
    gtk_combo_box_set_active(emphasis,2);
    g_assert_cmpint(g_key_file_get_integer(a->config,"wbfm","deemphasis_us",NULL),==,75);
    select_standard(a->standard_box,4);
    g_assert_false(gtk_widget_get_visible(a->wbfm_controls));
    exercise_mode_window_size(a);
    for (int mode=0; mode<4; ++mode) {
        select_standard(a->standard_box,mode);
        g_assert_null(strstr(gtk_label_get_text(GTK_LABEL(a->frequency_display))," · "));
        g_assert_true(gtk_widget_get_sensitive(a->frequency_box));
        g_assert_false(gtk_widget_get_visible(a->dab_controls));
        g_assert_false(gtk_widget_get_visible(a->dab_previous));
        g_assert_false(gtk_widget_get_visible(a->dab.stations_frame));
        // Reopening Mode must not resurrect hidden DAB controls via show_all.
        show_mode(NULL,a);
        g_assert_false(gtk_widget_get_visible(a->dab_controls));
        gtk_widget_hide(a->mode_dialog);
        select_standard(a->standard_box,4);
        g_assert_true(gtk_widget_get_visible(a->dab_controls));
    }
    select_standard(a->standard_box,0);
    g_assert_true(gtk_widget_get_visible(a->decoder_view.service_frame));
    g_assert_false(gtk_widget_get_visible(a->dab.tii_button));
    g_assert_true(gtk_widget_get_visible(a->scatter_box));
    g_assert_true(gtk_widget_get_visible(a->video_frame));
    g_assert_false(gtk_widget_get_visible(a->dab.tii_dialog));
    decoder_view_tick(&a->decoder_view,FALSE,"DVB-S");
    g_assert_false(gtk_widget_get_visible(a->decoder_view.country));
    select_standard(a->standard_box,4);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_lo_box),FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->dab_mixer_box),FALSE);
    gtk_combo_box_set_active(GTK_COMBO_BOX(a->dab_profile_box),0);
    // The harness replaces [paths] sdr with an IQ generator before launch.
    char *source=setting(a,"paths","sdr");
#ifdef _WIN32
    g_assert_true(g_str_has_suffix(source,"dab_fake_source.exe"));
#else
    g_assert_true(g_str_has_suffix(source,"fake-dab-source"));
#endif
    g_free(source);
    power_clicked(NULL,a);
    g_timeout_add(50,exercise_dab_lifecycle,a);return G_SOURCE_REMOVE;
}
int main(int argc,char **argv) {
    g_assert_cmpint(argc,==,2);
    App a={.sr=125000,.tune_fd=-1};
    a.config=g_key_file_new();a.config_path=g_canonicalize_filename(argv[1],NULL);
    a.directory=g_path_get_dirname(a.config_path);
    g_assert_true(g_key_file_load_from_file(a.config,a.config_path,0,NULL));
    a.status_http=status_http_start("127.0.0.1",0,network_status,network_constellation,network_pzn_logo,NULL,configured_tci_port,&a.messages,&a,NULL);
    g_assert_nonnull(a.status_http);
    g_timeout_add(200,exercise_dab,&a);gui(&a,FALSE);
    status_http_stop(a.status_http);
    g_string_free(a.status_log,TRUE);g_free(a.status_message);
    clear_stages(&a);g_key_file_unref(a.config);g_free(a.config_path);g_free(a.directory);
    return 0;
}
