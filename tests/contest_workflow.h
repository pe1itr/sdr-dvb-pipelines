/* Exercise the GTK workflow on a private copy. The fixture contains ATV QSOs
 * on 70/23 cm during the December 2026 contest. */
static gboolean prepare_offline_edition(gpointer data) {
    (void)data;
    GList *windows=gtk_window_list_toplevels();
    for (GList *w=windows;w;w=w->next) {
        ContestEditor *e=g_object_get_data(G_OBJECT(w->data),"contest-editor");
        if (!e) continue;
        g_autofree char *path=g_strdup(g_getenv("PATH"));
        g_setenv("PATH","/missing-contest-test-curl",TRUE);
        gtk_button_clicked(GTK_BUTTON(e->fetch));
        g_setenv("PATH",path,TRUE);
        g_assert_nonnull(strstr(gtk_label_get_text(GTK_LABEL(e->message)),"unavailable"));
        gtk_entry_set_text(GTK_ENTRY(e->name),"Offline fixture");
        gtk_entry_set_text(GTK_ENTRY(e->start),"2026-12-12 12:00:00");
        gtk_entry_set_text(GTK_ENTRY(e->end),"2026-12-13 18:00:00");
        for (unsigned i=0;i<G_N_ELEMENTS(contest_bands);++i) {
            if (!strcmp(contest_bands[i].name,"70cm")) {
                GtkEntry *field=GTK_ENTRY(e->codes[i]);
                GList *children=gtk_container_get_children(GTK_CONTAINER(gtk_widget_get_parent(e->codes[i])));
                GtkLabel *sum=GTK_LABEL(g_list_last(children)->data);
                g_assert_cmpint(gtk_entry_get_width_chars(field),==,4);
                const char *codes[]={"0000","9999","999","","0123"};
                const char *sums[]={"Som: 0","Som: 36","","","Som: 6"};
                for (unsigned j=0;j<G_N_ELEMENTS(codes);++j) {
                    gtk_entry_set_text(field,codes[j]);
                    g_assert_cmpstr(gtk_label_get_text(sum),==,sums[j]);
                }
                g_list_free(children);
            }
            if (!strcmp(contest_bands[i].name,"23cm")) gtk_entry_set_text(GTK_ENTRY(e->codes[i]),"0456");
        }
        gtk_dialog_response(GTK_DIALOG(e->dialog),GTK_RESPONSE_ACCEPT);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

static gboolean accept_contest_dialog(gpointer data) {
    unsigned *remaining=data;
    GList *windows=gtk_window_list_toplevels();
    for (GList *w=windows;w;w=w->next) {
        if (!GTK_IS_DIALOG(w->data) || !gtk_widget_get_visible(w->data) || !gtk_window_get_modal(w->data)) continue;
        GtkWidget *accept=gtk_dialog_get_widget_for_response(w->data,GTK_RESPONSE_ACCEPT);
        g_assert_nonnull(accept);
        g_assert_true(gtk_widget_get_sensitive(accept));
        gtk_dialog_response(w->data,GTK_RESPONSE_ACCEPT);
        --*remaining;
        break;
    }
    g_list_free(windows);
    return *remaining ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void exercise_contest_workflow(const char *fixture) {
    g_autofree char *dir=g_dir_make_tmp("contest-workflow-XXXXXX",NULL);
    App a={.directory=dir,.config=g_key_file_new()};
    g_key_file_set_string(a.config,"logging","my_email","Fixture@example.org");
    g_autofree char *log=reception_log_path(&a),*contents=NULL;
    gsize length;
    g_assert_true(g_file_get_contents(fixture,&contents,&length,NULL));
    g_assert_true(g_file_set_contents(log,contents,length,NULL));
    a.window=gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWidget *menu=gtk_menu_button_new();
    gtk_container_add(GTK_CONTAINER(a.window),menu);
    a.log_popover=gtk_popover_new(menu);
    g_idle_add(prepare_offline_edition,NULL);
    show_contests(NULL,&a);
    show_logbook(NULL,&a);
    unsigned remaining=2;
    g_idle_add(accept_contest_dialog,&remaining);
    contest_review(&a,TRUE);
    g_assert_cmpuint(remaining,==,0);
    remaining=2;
    g_idle_add(accept_contest_dialog,&remaining);
    g_autoptr(GPtrArray) rows=contest_review(&a,FALSE);
    g_assert_nonnull(rows);
    g_assert_cmpuint(rows->len,>,0);
    g_autofree char *adif=reception_log_adif(rows,NULL);
    g_assert_nonnull(adif);
    for (guint i=0;i<rows->len;++i) {
        char **row=rows->pdata[i];
        g_assert_cmpstr(row[LOG_EMAIL],==,"Fixture@example.org");
        g_assert_cmpstr(row[LOG_TX_CODE],==,reception_band(g_ascii_strtod(row[LOG_FREQUENCY],NULL))==19 ? "0123" : "0456");
    }
    show_reception_editor(&a,rows->pdata[0],0);
    ReceptionEntry *entry=g_object_get_data(G_OBJECT(a.reception_dialog),"reception-entry");
    GtkComboBox *edition=GTK_COMBO_BOX(entry->fields[LOG_EDITION]);
    GtkEntry *serial=GTK_ENTRY(entry->fields[LOG_MY_SERIAL]);
    char **first=rows->pdata[0];
    gtk_combo_box_set_active_id(edition,"");
    g_assert_cmpstr(gtk_entry_get_text(serial),==,first[LOG_MY_SERIAL]);
    gtk_entry_set_text(serial,"");
    gtk_combo_box_set_active_id(edition,first[LOG_EDITION]);
    g_autofree char *expected=reception_next_serial(rows,reception_band(g_ascii_strtod(first[LOG_FREQUENCY],NULL)),first[LOG_EDITION]);
    g_assert_cmpstr(gtk_entry_get_text(serial),==,expected);
    gtk_entry_set_text(serial,"00047");
    gtk_combo_box_set_active_id(edition,"");
    gtk_combo_box_set_active_id(edition,first[LOG_EDITION]);
    g_assert_cmpstr(gtk_entry_get_text(serial),==,"00047");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry->fields[LOG_HIS_SERIAL])),==,first[LOG_HIS_SERIAL]);
    GtkWidget *viewport=gtk_widget_get_ancestor(entry->frequency,GTK_TYPE_VIEWPORT);
    g_assert_nonnull(viewport);
    while (g_main_context_iteration(NULL,FALSE)) {}
    int width=gtk_widget_get_allocated_width(viewport);
    int height=gtk_widget_get_allocated_height(viewport);
    const int first_fields[]={LOG_TIME,LOG_HIS_CALLSIGN,LOG_MY_CALLSIGN};
    int previous_right=0,first_y=0;
    for (unsigned i=0;i<G_N_ELEMENTS(first_fields);++i) {
        GtkWidget *group=gtk_widget_get_parent(entry->fields[first_fields[i]]);
        int x,y;
        g_assert_true(gtk_widget_translate_coordinates(group,viewport,0,0,&x,&y));
        g_assert_cmpint(x,>=,previous_right);
        if (!i) first_y=y;
        g_assert_cmpint(y,==,first_y);
        previous_right=x+gtk_widget_get_allocated_width(group);
    }
    for (int i=0;i<LOG_COLUMNS;++i) {
        int x,y;
        g_assert_true(gtk_widget_translate_coordinates(entry->fields[i],viewport,0,0,&x,&y));
        g_assert_cmpint(x,>=,0);
        g_assert_cmpint(y,>=,0);
        g_assert_cmpint(x+gtk_widget_get_allocated_width(entry->fields[i]),<=,width);
        g_assert_cmpint(y+gtk_widget_get_allocated_height(entry->fields[i]),<=,height);
    }
    g_print("Edit reception opened with three columns and all %d fields visible (%d × %d)\n",LOG_COLUMNS,width,height);
    gtk_dialog_response(GTK_DIALOG(a.reception_dialog),GTK_RESPONSE_CANCEL);
    g_print("Offline contest workflow: %u QSOs linked and exported\n",rows->len);
    gtk_widget_destroy(a.window);
    g_key_file_unref(a.config);
    g_free(a.status_message);
    if (a.status_log) g_string_free(a.status_log,TRUE);
    g_autofree char *book_path=g_strconcat(log,".contests.ini",NULL);
    g_unlink(book_path); g_unlink(log); g_rmdir(dir);
}
