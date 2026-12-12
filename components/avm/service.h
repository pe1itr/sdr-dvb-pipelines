#ifndef LINRAD_AVM_SERVICE_H
#define LINRAD_AVM_SERVICE_H
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>

enum { AVM_STATION, AVM_MESSAGE, AVM_AUDIO, AVM_VIDEO, AVM_TOTAL, AVM_RF, AVM_FIELDS };
typedef struct {
    GtkWidget *values[AVM_FIELDS], *lamps[2];
    gint64 acquired, valid;
} AvmService;

static GtkWidget *avm_service_create(AvmService *s) {
    GtkGrid *grid=GTK_GRID(gtk_grid_new());
    gtk_container_set_border_width(GTK_CONTAINER(grid),8);
    gtk_grid_set_column_spacing(grid,12);
    gtk_grid_set_row_spacing(grid,4);
    for (unsigned i=0;i<2;++i) {
        s->lamps[i]=gtk_label_new(NULL);
        gtk_grid_attach(grid,s->lamps[i],i,0,1,1);
    }
    const char *names[]={"Station ID","Message","Audio","Video","Fragments / bytes","Last fragment"};
    for (unsigned i=0;i<AVM_FIELDS;++i) {
        GtkWidget *label=gtk_label_new(names[i]);
        gtk_label_set_xalign(GTK_LABEL(label),0);
        gtk_grid_attach(grid,label,0,i+1,1,1);
        GtkWidget *value=s->values[i]=gtk_label_new("—");
        gtk_label_set_xalign(GTK_LABEL(value),0);
        gtk_label_set_line_wrap(GTK_LABEL(value),TRUE);
        gtk_label_set_line_wrap_mode(GTK_LABEL(value),PANGO_WRAP_WORD_CHAR);
        gtk_label_set_max_width_chars(GTK_LABEL(value),28);
        gtk_grid_attach(grid,value,1,i+1,1,1);
    }
    return GTK_WIDGET(grid);
}

static void avm_service_reset(AvmService *s) {
    s->acquired=s->valid=0;
    for (int i=0;i<AVM_FIELDS;++i)
        if (s->values[i]) gtk_label_set_text(GTK_LABEL(s->values[i]),"—");
}

static void avm_service_tick(AvmService *s,gboolean running) {
    gint64 cutoff=g_get_monotonic_time()-3*G_USEC_PER_SEC;
    gint64 times[]={s->acquired,s->valid};
    const char *names[]={"Signal sync","Fragment CRC"};
    for (unsigned i=0;i<2;++i) {
        if (!s->lamps[i]) continue;
        char markup[96];
        gboolean on=running && times[i]>0 && times[i]>cutoff;
        g_snprintf(markup,sizeof(markup),"<span foreground='%s'>●</span> %s",
                   on ? "#39b54a" : "#888888",names[i]);
        gtk_label_set_markup(GTK_LABEL(s->lamps[i]),markup);
    }
}

static void avm_service_line(AvmService *s,const char *line) {
    if (!s->values[0]) return;
    if (g_str_has_prefix(line,"Signal acquired")) s->acquired=g_get_monotonic_time();
    if (g_str_has_prefix(line,"Fragment: FAILED") || g_str_has_prefix(line,"Fragment: INCOMPLETE"))
        s->valid=s->acquired=0;
    if (g_str_has_prefix(line,"Fragment seq=")) {
        const char *detail=strstr(line,"  CFO=");
        const char *end=detail ? strstr(detail,"  Time=") : NULL;
        if (end) {
            char *summary=g_strndup(line+9,end-(line+9));
            gtk_label_set_text(GTK_LABEL(s->values[AVM_RF]),summary);
            g_free(summary);
            s->acquired=g_get_monotonic_time();
            s->valid=strstr(line,": OK ") ? s->acquired : 0;
        }
    }
    const char *keys[]={"[avm] station=","[avm] message=","[avm] audio=","[avm] video="};
    for (unsigned i=0;i<G_N_ELEMENTS(keys);++i) {
        if (!g_str_has_prefix(line,keys[i])) continue;
        char *value=g_utf8_make_valid(line+strlen(keys[i]),-1);
        gtk_label_set_text(GTK_LABEL(s->values[i]),g_strchomp(value));
        g_free(value);
    }
    unsigned long long fragments,bytes;
    if (sscanf(line,"[avm] fragments=%llu bytes=%llu",&fragments,&bytes)==2) {
        char totals[64];
        g_snprintf(totals,sizeof(totals),"%llu / %llu",fragments,bytes);
        gtk_label_set_text(GTK_LABEL(s->values[AVM_TOTAL]),totals);
    }
}
#endif
