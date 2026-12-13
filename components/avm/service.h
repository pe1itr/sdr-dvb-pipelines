#ifndef LINRAD_AVM_SERVICE_H
#define LINRAD_AVM_SERVICE_H
#include <gtk/gtk.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { AVM_STATION, AVM_MESSAGE, AVM_AUDIO, AVM_VIDEO, AVM_TOTAL,
       AVM_SEQ, AVM_STATUS, AVM_CFO, AVM_BER, AVM_MER, AVM_EVM, AVM_FADE, AVM_FIELDS };
typedef struct {
    GtkWidget *values[AVM_FIELDS], *lamps[2];
    gint64 acquired, valid;
} AvmService;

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

static GtkWidget *avm_service_create(AvmService *s) {
    GtkGrid *grid=GTK_GRID(gtk_grid_new());
    gtk_container_set_border_width(GTK_CONTAINER(grid),8);
    gtk_grid_set_column_spacing(grid,12);
    gtk_grid_set_row_spacing(grid,4);
    GtkWidget *indicators=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,12);
    gtk_grid_attach(grid,indicators,0,0,4,1);
    for (unsigned i=0;i<2;++i) {
        s->lamps[i]=gtk_label_new(NULL);
        gtk_label_set_xalign(GTK_LABEL(s->lamps[i]),0);
        gtk_box_pack_start(GTK_BOX(indicators),s->lamps[i],FALSE,FALSE,0);
    }
    avm_service_tick(s,FALSE);
    const char *names[AVM_FIELDS]={"Station ID","Message","Audio","Video","Fragments / bytes",
                                   "Sequence","Status","CFO","BER","MER","EVM","Deep fade"};
    GtkWidget *heading=gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(heading),"<b>Last fragment</b>");
    gtk_label_set_xalign(GTK_LABEL(heading),0);
    gtk_widget_set_margin_top(heading,4);
    gtk_grid_attach(grid,heading,0,AVM_SEQ+1,4,1);
    for (unsigned i=0;i<AVM_FIELDS;++i) {
        GtkWidget *label=gtk_label_new(names[i]);
        gtk_label_set_xalign(GTK_LABEL(label),0);
        int col=i<AVM_SEQ ? 0 : 2*((i-AVM_SEQ)%2);
        int row=i<AVM_SEQ ? i+1 : AVM_SEQ+2+(i-AVM_SEQ)/2;
        gtk_grid_attach(grid,label,col,row,1,1);
        GtkWidget *value=s->values[i]=gtk_label_new("—");
        gtk_label_set_xalign(GTK_LABEL(value),0);
        /* Size the panel from the font before telemetry arrives. */
        int chars=i<AVM_SEQ ? 28 : 11;
        gtk_label_set_width_chars(GTK_LABEL(value),chars);
        gtk_label_set_max_width_chars(GTK_LABEL(value),chars);
        gtk_label_set_single_line_mode(GTK_LABEL(value),TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(value),PANGO_ELLIPSIZE_END);
        if (i<AVM_SEQ)
            g_object_bind_property(value,"label",value,"tooltip-text",G_BINDING_SYNC_CREATE);
        gtk_grid_attach(grid,value,col+1,row,i<AVM_SEQ ? 3 : 1,1);
    }
    return GTK_WIDGET(grid);
}

static void avm_service_reset(AvmService *s) {
    s->acquired=s->valid=0;
    for (int i=0;i<AVM_FIELDS;++i)
        if (s->values[i]) gtk_label_set_text(GTK_LABEL(s->values[i]),"—");
}

static double avm_fragment_metric(const char *line,const char *prefix,const char *unit) {
    const char *start=strstr(line,prefix);
    if (!start) return NAN;
    start+=strlen(prefix);
    char *end;
    double value=g_ascii_strtod(start,&end);
    if (end==start || !g_str_has_prefix(end,unit)) return NAN;
    end+=strlen(unit);
    return (!*end || g_ascii_isspace(*end)) ? value : NAN;
}

static void avm_show_metric(AvmService *s,int field,double value,const char *format) {
    char text[64]="—";
    if (isfinite(value)) g_snprintf(text,sizeof(text),format,value);
    gtk_label_set_text(GTK_LABEL(s->values[field]),text);
}

static void avm_service_line(AvmService *s,const char *line) {
    if (!s->values[0]) return;
    if (g_str_has_prefix(line,"Signal acquired")) s->acquired=g_get_monotonic_time();
    if (g_str_has_prefix(line,"Fragment: FAILED") || g_str_has_prefix(line,"Fragment: INCOMPLETE")) {
        s->valid=s->acquired=0;
        for (int i=AVM_SEQ;i<AVM_FIELDS;++i) gtk_label_set_text(GTK_LABEL(s->values[i]),"—");
        gtk_label_set_text(GTK_LABEL(s->values[AVM_STATUS]),
                           g_str_has_prefix(line,"Fragment: FAILED") ? "Failed" : "Incomplete");
    }
    const char *prefix="Fragment seq=";
    if (g_str_has_prefix(line,prefix)) {
        const char *start=line+strlen(prefix);
        char *end;
        guint64 seq=g_ascii_strtoull(start,&end,10);
        if (end==start || seq>65535 || !g_str_has_prefix(end,": ")) return;
        const char *status=end+2;
        gboolean ok=g_str_has_prefix(status,"OK ");
        char number[16];
        g_snprintf(number,sizeof(number),"%u",(unsigned)seq);
        gtk_label_set_text(GTK_LABEL(s->values[AVM_SEQ]),number);
        gtk_label_set_text(GTK_LABEL(s->values[AVM_STATUS]),ok ? "OK" :
                           g_str_has_prefix(status,"CRC MISMATCH") ? "Mismatch" : "—");
        double evm=avm_fragment_metric(line," EVM=","%");
        avm_show_metric(s,AVM_CFO,avm_fragment_metric(line," CFO=","Hz"),"%+.1f Hz");
        avm_show_metric(s,AVM_BER,avm_fragment_metric(line," BER=",""),"%.4f");
        avm_show_metric(s,AVM_EVM,evm>=0 ? evm : NAN,"%.1f %%");
        avm_show_metric(s,AVM_MER,evm>0 ? 20*log10(100/evm) : NAN,"%.1f dB");
        avm_show_metric(s,AVM_FADE,avm_fragment_metric(line," DeepFade=","%"),"%.2f %%");
        s->acquired=g_get_monotonic_time();
        s->valid=ok ? s->acquired : 0;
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
