/* Local logbook workflows. Work on one version of the CSV throughout the
 * selection dialog so another writer cannot silently change selected rows. */
static char *logbook_pick_contest(App *a,GKeyFile *book) {
    GtkWidget *dialog=gtk_dialog_new_with_buttons("Choose contest participation",GTK_WINDOW(a->logbook_dialog),
        GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,"Cancel",GTK_RESPONSE_CANCEL,"Continue",GTK_RESPONSE_ACCEPT,NULL);
    GtkWidget *combo=gtk_combo_box_text_new();
    contest_add_saved(GTK_COMBO_BOX_TEXT(combo),book);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo),0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),combo);
    gtk_widget_show_all(dialog);
    char *id=NULL;
    if (gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_ACCEPT)
        id=g_strdup(gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo)));
    gtk_widget_destroy(dialog);
    return id;
}

static const char *contest_export_issue(char **row) {
    if (!contest_atv_mode(row[LOG_MODE]) || contest_band_index(row[LOG_FREQUENCY])<0) return "Check ATV mode and band";
    if (!*row[LOG_MY_CALLSIGN] || !*row[LOG_HIS_CALLSIGN]) return "Missing callsign";
    if (!*row[LOG_MY_LOCATOR] || !*row[LOG_HIS_LOCATOR]) return "Missing locator";
    if (!contest_report(row[LOG_HIS_REPORT]) || !contest_report(row[LOG_MY_REPORT])) return "Enter both B reports";
    if (!*row[LOG_TX_CODE] && strcmp(row[LOG_HIS_REPORT],"B0")) return "Missing transmitted code";
    if (!*row[LOG_ATV_RX_CODE] && strcmp(row[LOG_MY_REPORT],"B0")) return "Missing received code";
    if (!*row[LOG_MY_SERIAL] || !*row[LOG_HIS_SERIAL]) return "Missing serial number";
    return NULL;
}

static void contest_fill_missing(char **row,int field,GKeyFile *book,const char *id,const char *key) {
    if (*row[field]) return;
    g_free(row[field]);
    row[field]=contest_value(book,id,key);
}

static GPtrArray *contest_review(App *a,gboolean linking) {
    g_autoptr(GError) error=NULL;
    g_autofree char *book_path=NULL,*etag=NULL,*log=reception_log_path(a);
    g_autoptr(GKeyFile) book=contest_load(a,&book_path,NULL,&error);
    g_autofree char *first=book ? g_key_file_get_start_group(book) : NULL;
    if (!first) {
        gtk_label_set_text(GTK_LABEL(a->logbook_message),error ? error->message : "Prepare a participation under Log → Contests first.");
        return NULL;
    }
    g_autofree char *id=logbook_pick_contest(a,book);
    if (!id) return NULL;
    g_autoptr(GPtrArray) rows=reception_log_load(log,&etag,&error);
    if (!rows) { gtk_label_set_text(GTK_LABEL(a->logbook_message),error->message); return NULL; }
    g_autofree char *title=contest_title(book,id);
    GtkWidget *dialog=gtk_dialog_new_with_buttons(title,GTK_WINDOW(a->logbook_dialog),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,
        "Cancel",GTK_RESPONSE_CANCEL,linking ? "Link checked QSOs" : "Choose export file",GTK_RESPONSE_ACCEPT,NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog),660,400);
    GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL),*list=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
    gtk_container_set_border_width(GTK_CONTAINER(list),8);
    gtk_container_add(GTK_CONTAINER(scroll),list);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),scroll,TRUE,TRUE,0);
    GPtrArray *selected=g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    g_autoptr(GPtrArray) checks=g_ptr_array_sized_new(rows->len);
    g_ptr_array_set_size(checks,rows->len);
    gboolean issues=FALSE;
    guint matches=0,counts[G_N_ELEMENTS(contest_bands)]={0};
    for (guint i=0;i<rows->len;++i) {
        char **row=g_ptr_array_index(rows,i);
        int band=contest_band_index(row[LOG_FREQUENCY]);
        const char *issue=NULL;
        if (linking) {
            g_autoptr(GDateTime) time=g_date_time_new_from_iso8601(row[LOG_TIME],NULL);
            if (*row[LOG_EDITION] || !contest_atv_mode(row[LOG_MODE]) || !contest_matches(book,id,band,time)) continue;
        } else {
            if (strcmp(row[LOG_EDITION],id)) continue;
            issue=contest_export_issue(row);
        }
        ++matches;
        if (band>=0) ++counts[band];
        g_autofree char *text=g_strdup_printf("%s   %s   %s   #%s%s%s",row[LOG_TIME],
            band>=0 ? contest_bands[band].name : "?",row[LOG_HIS_CALLSIGN],row[LOG_MY_SERIAL],issue ? "   · " : "",issue ? issue : "");
        GtkWidget *line=linking ? gtk_check_button_new_with_label(text) : gtk_label_new(text);
        if (linking) { checks->pdata[i]=line; gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(line),TRUE); }
        else { gtk_label_set_xalign(GTK_LABEL(line),0); g_ptr_array_add(selected,g_strdupv(row)); }
        gtk_box_pack_start(GTK_BOX(list),line,FALSE,FALSE,0);
        issues|=issue!=NULL;
    }
    GString *summary=g_string_new(matches ? "" : "No matching QSOs.");
    for (unsigned i=0;i<G_N_ELEMENTS(counts);++i)
        if (counts[i]) g_string_append_printf(summary,"%s%s · %u QSOs",summary->len ? "     " : "",contest_bands[i].name,counts[i]);
    if (issues) g_string_append(summary,"\nEdit the indicated QSOs in the logbook before exporting.");
    GtkWidget *label=gtk_label_new(summary->str);
    g_string_free(summary,TRUE);
    gtk_box_pack_start(GTK_BOX(list),label,FALSE,FALSE,0);
    gtk_box_reorder_child(GTK_BOX(list),label,0);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(dialog),GTK_RESPONSE_ACCEPT,matches && !issues);
    gtk_widget_show_all(dialog);
    gboolean accept=gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_ACCEPT;
    if (accept && linking) {
        guint linked=0;
        for (guint i=0;i<rows->len && !error;++i) {
            if (!checks->pdata[i] || !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(checks->pdata[i]))) continue;
            char **row=rows->pdata[i];
            g_free(row[LOG_EDITION]); row[LOG_EDITION]=g_strdup(id);
            contest_fill_missing(row,LOG_TX_CODE,book,id,contest_bands[contest_band_index(row[LOG_FREQUENCY])].name);
            contest_fill_missing(row,LOG_EMAIL,book,id,"my_email");
            contest_fill_missing(row,LOG_MY_CALLSIGN,book,id,"my_callsign");
            contest_fill_missing(row,LOG_MY_LOCATOR,book,id,"my_locator");
            if (!reception_serial_available(rows,row,i,&error) || !reception_row_valid(row,&error))
                g_prefix_error(&error,"%s · %s: ",row[LOG_TIME],row[LOG_HIS_CALLSIGN]);
            ++linked;
        }
        if (linked && !error && reception_log_write(log,rows,etag,&error)) logbook_refresh(a);
        g_autofree char *message=g_strdup_printf("Linked %u QSOs to %s",linked,title);
        gtk_label_set_text(GTK_LABEL(a->logbook_message),error ? error->message : message);
    }
    gtk_widget_destroy(dialog);
    if (accept && !linking) return selected;
    g_ptr_array_unref(selected);
    return NULL;
}
