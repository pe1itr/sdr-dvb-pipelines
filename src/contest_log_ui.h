/* Included by linrad_dvb.c after reception_log_path. Participations are
 * private to this logbook. Only the calendar button performs network I/O. */
static GKeyFile *contest_load(App *a,char **path,char **etag,GError **error) {
    char *log=reception_log_path(a);
    *path=g_strconcat(log,".contests.ini",NULL);
    g_free(log);
    GKeyFile *book=g_key_file_new();
    GFile *file=g_file_new_for_path(*path);
    char *contents=NULL;
    gsize length;
    GError *failure=NULL;
    if (g_file_load_contents(file,NULL,&contents,&length,etag,&failure))
        g_key_file_load_from_data(book,contents,length,G_KEY_FILE_NONE,&failure);
    g_free(contents);
    g_object_unref(file);
    if (g_error_matches(failure,G_IO_ERROR,G_IO_ERROR_NOT_FOUND)) g_clear_error(&failure);
    if (failure) {
        g_propagate_error(error,failure);
        g_key_file_unref(book);
        return NULL;
    }
    return book;
}

static char *contest_value(GKeyFile *book,const char *id,const char *key) {
    char *value=g_key_file_get_string(book,id,key,NULL);
    return value ? value : g_strdup("");
}

static gboolean contest_matches(GKeyFile *book,const char *id,int band,GDateTime *time) {
    if (!book || !id || !*id || band<0 || !time ||
        !g_key_file_has_key(book,id,contest_bands[band].name,NULL)) return FALSE;
    g_autofree char *start=contest_value(book,id,"start");
    g_autofree char *end=contest_value(book,id,"end");
    g_autoptr(GDateTime) from=g_date_time_new_from_iso8601(start,NULL);
    g_autoptr(GDateTime) until=g_date_time_new_from_iso8601(end,NULL);
    return from && until && g_date_time_compare(time,from)>=0 && g_date_time_compare(time,until)<0;
}

static char *contest_title(GKeyFile *book,const char *id) {
    g_autofree char *name=contest_value(book,id,"name");
    g_autofree char *start=contest_value(book,id,"start");
    return g_strdup_printf("%.10s · %s",start,name);
}

static void contest_add_saved(GtkComboBoxText *combo,GKeyFile *book) {
    if (!book) return;
    g_auto(GStrv) groups=g_key_file_get_groups(book,NULL);
    for (char **id=groups;*id;++id) {
        g_autofree char *label=contest_title(book,*id);
        gtk_combo_box_text_append(combo,*id,label);
    }
}

typedef struct {
    App *app;
    GKeyFile *book;
    char *etag,*path;
    GtkWidget *dialog,*choices,*fetch,*message,*name,*start,*end,*type,*year;
    GtkWidget *codes[G_N_ELEMENTS(contest_bands)];
    GKeyFile *calendar;
} ContestEditor;

static void contest_choice_changed(GtkComboBox *combo,ContestEditor *editor) {
    const char *id=gtk_combo_box_get_active_id(combo);
    if (!id) return;
    GKeyFile *source=g_key_file_has_group(editor->book,id) ? editor->book : editor->calendar;
    GtkWidget *fields[]={editor->name,editor->start,editor->end};
    const char *keys[]={"name","start","end"};
    for (unsigned i=0;i<G_N_ELEMENTS(fields);++i) {
        g_autofree char *value=contest_value(source,id,keys[i]);
        gtk_entry_set_text(GTK_ENTRY(fields[i]),value);
    }
    g_autofree char *type=contest_value(source,id,"type");
    gtk_combo_box_set_active(GTK_COMBO_BOX(editor->type),!strcmp(type,"DATV") ? 1 : 0);
    for (unsigned i=0;i<G_N_ELEMENTS(contest_bands);++i) {
        g_autofree char *value=contest_value(source,id,contest_bands[i].name);
        gtk_entry_set_text(GTK_ENTRY(editor->codes[i]),value);
    }
}

static const char *calendar_text(json_object *item,const char *key) {
    json_object *value=NULL;
    return json_object_object_get_ex(item,key,&value) && json_object_is_type(value,json_type_string)
        ? json_object_get_string(value) : "";
}

static gboolean calendar_choices(ContestEditor *editor,const char *body) {
    json_object *root=json_tokener_parse(body),*events=NULL;
    gboolean valid=root && json_object_object_get_ex(root,"contests",&events) &&
        json_object_is_type(events,json_type_array);
    for (size_t i=0;valid && i<json_object_array_length(events);++i) {
        json_object *item=json_object_array_get_idx(events,i),*number=NULL;
        const char *type=calendar_text(item,"contest_type");
        if (strcmp(type,"ATV") && strcmp(type,"DATV")) continue;
        if (!json_object_object_get_ex(item,"id",&number) || !json_object_is_type(number,json_type_int) ||
            json_object_get_int64(number)<=0) continue;
        g_autofree char *id=g_strdup_printf("robot-%" G_GINT64_FORMAT,(gint64)json_object_get_int64(number));
        if (g_key_file_has_group(editor->book,id) || g_key_file_has_group(editor->calendar,id)) continue;
        const char *name=calendar_text(item,"name"), *start=calendar_text(item,"starts_at"), *end=calendar_text(item,"ends_at");
        g_autoptr(GDateTime) from=g_date_time_new_from_iso8601(start,NULL);
        g_autoptr(GDateTime) until=g_date_time_new_from_iso8601(end,NULL);
        if (!*name || !from || !until || g_date_time_compare(from,until)>=0) continue;
        g_key_file_set_string(editor->calendar,id,"name",name);
        g_key_file_set_string(editor->calendar,id,"type",type);
        g_key_file_set_string(editor->calendar,id,"start",start);
        g_key_file_set_string(editor->calendar,id,"end",end);
        g_autofree char *label=g_strdup_printf("%.10s · %s · %s",start,name,calendar_text(item,"organisation"));
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(editor->choices),id,label);
    }
    if (root) json_object_put(root);
    return valid;
}

static void calendar_ready(GObject *source,GAsyncResult *result,gpointer data) {
    GtkWidget *dialog=data;
    ContestEditor *editor=g_object_get_data(G_OBJECT(dialog),"contest-editor");
    g_autoptr(GError) error=NULL;
    g_autofree char *body=NULL;
    gboolean ok=g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source),result,&body,NULL,&error);
    if (editor) {
        ok=ok && g_subprocess_get_successful(G_SUBPROCESS(source)) && body && calendar_choices(editor,body);
        gtk_label_set_text(GTK_LABEL(editor->message),ok ? "Calendar loaded. Choose an edition above." :
            "Calendar unavailable. Enter the edition manually or choose a saved participation.");
        gtk_widget_set_sensitive(editor->fetch,TRUE);
    }
    g_object_unref(dialog);
}

static void calendar_fetch(GtkButton *button,ContestEditor *editor) {
    g_autoptr(GError) error=NULL;
    const char *year=gtk_entry_get_text(GTK_ENTRY(editor->year));
    if (*year && (strlen(year)!=4 || strspn(year,"0123456789")!=4 || atoi(year)<2015 || atoi(year)>9998)) {
        gtk_label_set_text(GTK_LABEL(editor->message),"Enter a calendar year, or leave it empty for upcoming contests.");
        return;
    }
    g_autofree char *url=g_strconcat("https://contestrobot.pe1itr.com/api/calendar.php?",
        *year ? "year=" : "period=upcoming",year,NULL);
    g_autoptr(GSubprocess) process=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
        &error,"curl","--disable","--fail","--silent","--connect-timeout","3","--max-time","8","--max-filesize","2097152",
        url,NULL);
    if (!process) {
        gtk_label_set_text(GTK_LABEL(editor->message),"Calendar unavailable. You can enter the edition manually.");
        return;
    }
    gtk_widget_set_sensitive(GTK_WIDGET(button),FALSE);
    gtk_label_set_text(GTK_LABEL(editor->message),"Loading calendar…");
    g_subprocess_communicate_utf8_async(process,NULL,NULL,calendar_ready,g_object_ref(editor->dialog));
}

static gboolean contest_save(ContestEditor *e,GError **error) {
    const char *id=gtk_combo_box_get_active_id(GTK_COMBO_BOX(e->choices));
    g_autofree char *local=NULL;
    if (!id || !strcmp(id,"new")) id=local=g_uuid_string_random();
    const char *name=gtk_entry_get_text(GTK_ENTRY(e->name));
    g_autoptr(GTimeZone) utc=g_time_zone_new_utc();
    g_autoptr(GDateTime) start=g_date_time_new_from_iso8601(gtk_entry_get_text(GTK_ENTRY(e->start)),utc);
    g_autoptr(GDateTime) end=g_date_time_new_from_iso8601(gtk_entry_get_text(GTK_ENTRY(e->end)),utc);
    if (!*name || !start || !end || g_date_time_compare(start,end)>=0) {
        g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,"Enter an edition name and a valid UTC start and end.");
        return FALSE;
    }
    gboolean any=FALSE;
    for (unsigned i=0;i<G_N_ELEMENTS(contest_bands);++i) {
        const char *code=gtk_entry_get_text(GTK_ENTRY(e->codes[i]));
        if (*code && !reception_atv_code_complete(code)) {
            g_set_error(error,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,"Enter four digits for %s.",contest_bands[i].name);
            return FALSE;
        }
        any|=*code!=0;
    }
    if (!any) {
        g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,"Enter your transmitted code for at least one band.");
        return FALSE;
    }
    /* Build a candidate so a failed save cannot alter later selections. */
    g_autoptr(GKeyFile) candidate=g_key_file_new();
    gsize previous_size;
    g_autofree char *previous=g_key_file_to_data(e->book,&previous_size,NULL);
    if (!g_key_file_load_from_data(candidate,previous,previous_size,G_KEY_FILE_NONE,error)) return FALSE;
    gboolean existing=g_key_file_has_group(candidate,id);
    if (!existing) {
        const char *keys[]={"my_callsign","my_locator","my_email"};
        for (unsigned i=0;i<G_N_ELEMENTS(keys);++i) {
            g_autofree char *value=contest_value(e->app->config,"logging",keys[i]);
            g_key_file_set_string(candidate,id,keys[i],value);
        }
    }
    g_autoptr(GDateTime) start_utc=g_date_time_to_utc(start),end_utc=g_date_time_to_utc(end);
    g_autofree char *from=g_date_time_format(start_utc,"%Y-%m-%dT%H:%M:%SZ");
    g_autofree char *until=g_date_time_format(end_utc,"%Y-%m-%dT%H:%M:%SZ");
    g_key_file_set_string(candidate,id,"name",name);
    g_key_file_set_string(candidate,id,"start",from);
    g_key_file_set_string(candidate,id,"end",until);
    g_key_file_set_string(candidate,id,"type",gtk_combo_box_get_active_id(GTK_COMBO_BOX(e->type)));
    for (unsigned i=0;i<G_N_ELEMENTS(contest_bands);++i) {
        const char *code=gtk_entry_get_text(GTK_ENTRY(e->codes[i]));
        if (*code) g_key_file_set_string(candidate,id,contest_bands[i].name,code);
        else g_key_file_remove_key(candidate,id,contest_bands[i].name,NULL);
    }
    gsize len=0;
    g_autofree char *contents=g_key_file_to_data(candidate,&len,error);
    return contents && reception_store(e->path,contents,len,e->etag,error);
}

static void show_contests(GtkWidget *button,gpointer data) {
    (void)button;
    App *a=data;
    gtk_popover_popdown(GTK_POPOVER(a->log_popover));
    ContestEditor e={.app=a};
    g_autoptr(GError) error=NULL;
    e.book=contest_load(a,&e.path,&e.etag,&error);
    if (!e.book) { status(a,error->message); g_free(e.path); g_free(e.etag); return; }
    e.calendar=g_key_file_new();
    e.dialog=gtk_dialog_new_with_buttons("Contest participation",GTK_WINDOW(a->window),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,
        "Close",GTK_RESPONSE_CLOSE,"Save participation",GTK_RESPONSE_ACCEPT,NULL);
    GtkGrid *grid=GTK_GRID(gtk_grid_new());
    gtk_grid_set_row_spacing(grid,6); gtk_grid_set_column_spacing(grid,8);
    gtk_container_set_border_width(GTK_CONTAINER(grid),12);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(e.dialog))),GTK_WIDGET(grid));
    e.choices=gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(e.choices),"new","New manual edition");
    contest_add_saved(GTK_COMBO_BOX_TEXT(e.choices),e.book);
    gtk_combo_box_set_active(GTK_COMBO_BOX(e.choices),0);
    gtk_grid_attach(grid,e.choices,0,0,3,1);
    e.fetch=gtk_button_new_with_label("Load calendar");
    gtk_grid_attach(grid,e.fetch,3,0,1,1);
    e.name=gtk_entry_new(); e.type=gtk_combo_box_text_new(); e.start=gtk_entry_new(); e.end=gtk_entry_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(e.type),"ATV","ATV");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(e.type),"DATV","DATV");
    gtk_combo_box_set_active(GTK_COMBO_BOX(e.type),0);
    GtkWidget *fields[]={e.name,e.type,e.start,e.end};
    const char *labels[]={"Edition name","Contest type","Start (UTC)","End (UTC, exclusive)"};
    for (unsigned i=0;i<G_N_ELEMENTS(fields);++i) {
        gtk_grid_attach(grid,gtk_label_new(labels[i]),0,1+i,1,1);
        gtk_grid_attach(grid,fields[i],1,1+i,3,1);
    }
    gtk_entry_set_placeholder_text(GTK_ENTRY(e.start),"YYYY-MM-DD HH:MM:SS");
    gtk_entry_set_placeholder_text(GTK_ENTRY(e.end),"YYYY-MM-DD HH:MM:SS");
    gtk_grid_attach(grid,gtk_label_new("My transmitted code · enter four digits for each participating band"),0,5,4,1);
    for (unsigned i=0;i<G_N_ELEMENTS(contest_bands);++i) {
        e.codes[i]=gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(e.codes[i]),4);
        gtk_entry_set_max_width_chars(GTK_ENTRY(e.codes[i]),4);
        gtk_entry_set_input_purpose(GTK_ENTRY(e.codes[i]),GTK_INPUT_PURPOSE_DIGITS);
        gtk_entry_set_max_length(GTK_ENTRY(e.codes[i]),4);
        gtk_grid_attach(grid,gtk_label_new(contest_bands[i].name),2*(i%2),6+i/2,1,1);
        GtkWidget *exchange=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
        GtkWidget *sum=gtk_label_new("");
        gtk_label_set_width_chars(GTK_LABEL(sum),7);
        gtk_label_set_xalign(GTK_LABEL(sum),0);
        gtk_box_pack_start(GTK_BOX(exchange),e.codes[i],FALSE,FALSE,0);
        gtk_box_pack_start(GTK_BOX(exchange),sum,FALSE,FALSE,0);
        g_signal_connect_object(e.codes[i],"changed",G_CALLBACK(update_atv_code_sum),sum,0);
        gtk_grid_attach(grid,exchange,2*(i%2)+1,6+i/2,1,1);
    }
    e.year=gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(e.year),4);
    gtk_entry_set_placeholder_text(GTK_ENTRY(e.year),"Upcoming");
    gtk_grid_attach(grid,gtk_label_new("Calendar year"),0,14,1,1);
    gtk_grid_attach(grid,e.year,1,14,1,1);
    e.message=gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(e.message),TRUE);
    gtk_grid_attach(grid,e.message,0,15,4,1);
    g_object_set_data(G_OBJECT(e.dialog),"contest-editor",&e);
    g_signal_connect(e.fetch,"clicked",G_CALLBACK(calendar_fetch),&e);
    g_signal_connect(e.choices,"changed",G_CALLBACK(contest_choice_changed),&e);
    gtk_widget_show_all(e.dialog);
    while (gtk_dialog_run(GTK_DIALOG(e.dialog))==GTK_RESPONSE_ACCEPT) {
        if (contest_save(&e,&error)) { status(a,"Contest participation saved"); break; }
        gtk_label_set_text(GTK_LABEL(e.message),error->message);
        g_clear_error(&error);
    }
    g_object_set_data(G_OBJECT(e.dialog),"contest-editor",NULL);
    gtk_widget_destroy(e.dialog);
    g_key_file_unref(e.calendar); g_key_file_unref(e.book); g_free(e.path); g_free(e.etag);
}
