#define _POSIX_C_SOURCE 200809L
#include "decoder_view.h"
#include "plot_font.h"
#include "decoder_margin.h"
#include <arpa/inet.h>
#include <math.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define STATUS_AGE (10 * G_USEC_PER_SEC)

static gboolean draw_audio_meter(GtkWidget *widget,cairo_t *cr,gpointer data) {
    DecoderView *v=data;
    const double height=gtk_widget_get_allocated_height(widget);
    const double width=gtk_widget_get_allocated_width(widget);
    const double x=(width-92)*.5;
    const double top=23, bottom=height-33, step=(bottom-top)/30;
    gboolean fresh=v->active && v->audio_time && g_get_monotonic_time()-v->audio_time<500000;

    cairo_set_source_rgb(cr,.055,.065,.07);
    cairo_paint(cr);
    cairo_translate(cr,x,0);
    plot_font(cr,"sans",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr,11);
    cairo_set_source_rgb(cr,.9,.92,.93);
    cairo_move_to(cr,7,15);
    cairo_show_text(cr,"L");
    cairo_move_to(cr,40,15);
    cairo_show_text(cr,"R");
    cairo_text_extents_t ext;
    cairo_text_extents(cr,"dBFS",&ext);
    cairo_move_to(cr,width-x-ext.x_bearing-ext.width,15);
    cairo_show_text(cr,"dBFS");
    for (int db=0;db>=-60;db-=12) {
        char label[8];
        g_snprintf(label,sizeof(label),"%d",db);
        cairo_text_extents(cr,label,&ext);
        cairo_move_to(cr,width-x-ext.x_bearing-ext.width,top-db*step/2+4);
        cairo_show_text(cr,label);
    }
    for (int ch=0;ch<2;ch++) {
        float peak=v->audio_peak[ch];
        double level=peak>0 ? 20*log10(peak) : -INFINITY;
        for (int i=0;i<30;i++) {
            int threshold=-58+2*i;
            double lit=fresh && level>=threshold ? 1 : .19;
            double red=threshold>=-12 ? .97 : .16;
            double green=threshold>=-6 ? .18 : .82;
            cairo_set_source_rgb(cr,red*lit,green*lit,.20*lit);
            cairo_rectangle(cr,4+33*ch,bottom-(i+1)*step,22,MAX(1.,step-1));
            cairo_fill(cr);
        }
        char value[16]="—";
        if (fresh && peak>0) g_snprintf(value,sizeof(value),"%.1f",level);
        else if (fresh) g_strlcpy(value,"−∞",sizeof(value));
        cairo_set_source_rgb(cr,.9,.92,.93);
        cairo_move_to(cr,2+33*ch,bottom+17);
        cairo_show_text(cr,value);
    }
    return FALSE;
}

GtkWidget *decoder_audio_meter_create(DecoderView *v) {
    GtkWidget *area=v->audio_meter=gtk_drawing_area_new();
    gtk_widget_set_size_request(area,98,165);
    gtk_widget_set_no_show_all(area,TRUE);
    gtk_widget_set_tooltip_text(area,"Received left and right audio · 100 ms sample peaks in dBFS");
    g_signal_connect(area,"draw",G_CALLBACK(draw_audio_meter),v);
    return area;
}

static gboolean draw_constellation(GtkWidget *widget, cairo_t *cr, gpointer data) {
    DecoderView *v=data;
    double w=gtk_widget_get_allocated_width(widget), h=gtk_widget_get_allocated_height(widget);
    double size=fmin(w,h), left=(w-size)/2, top=(h-size)/2;
    cairo_set_source_rgb(cr,0,0,0); cairo_paint(cr);
    cairo_save(cr);
    cairo_set_antialias(cr,CAIRO_ANTIALIAS_NONE);
    cairo_set_source_rgb(cr,.25,.25,.25); cairo_set_line_width(cr,1);
    cairo_move_to(cr,left+size/2,top); cairo_line_to(cr,left+size/2,top+size);
    cairo_move_to(cr,left,top+size/2); cairo_line_to(cr,left+size,top+size/2);
    cairo_stroke(cr);
    /* Place ideal QPSK symbols (+/-1/sqrt(2)) at the quadrant centres. */
    gboolean dx=v->points.type==DECODER_DX_SOFT_BITS;
    double scale=dx ? size/128.0 : size/(4*.70710678);
    cairo_set_source_rgb(cr,.65,.65,.65);
    unsigned order=v->avm_8psk || (v->active && v->status.constellation_order==8) ? 8 : 4;
    for (unsigned i=0;!dx && i<order && v->status.constellation_order<=8;++i) {
        double angle=2*G_PI*i/order+(order==4 ? G_PI/4 : 0);
        double x=floor(left+size/2+cos(angle)*scale)+.5;
        double y=floor(top+size/2-sin(angle)*scale)+.5;
        cairo_move_to(cr,x-4,y); cairo_line_to(cr,x+4,y);
        cairo_move_to(cr,x,y-4); cairo_line_to(cr,x,y+4);
    }
    cairo_stroke(cr);
    gint64 now=g_get_monotonic_time();
    gboolean fresh=v->active && v->points_time && now-v->points_time<STATUS_AGE;
    if (fresh) {
        cairo_save(cr); cairo_rectangle(cr,left,top,size,size); cairo_clip(cr);
        /* Draw oldest first. A half-second history keeps small updates dense;
         * retain the newest frame across a short pause in incoming telemetry. */
        for (unsigned f=0;f<DECODER_HISTORY_FRAMES;++f) {
            unsigned slot=(v->history_next+f)%DECODER_HISTORY_FRAMES;
            gboolean latest=f==DECODER_HISTORY_FRAMES-1;
            gint64 age=now-v->history_time[slot];
            if (!v->history_time[slot] || (!latest && age>=DECODER_HISTORY_AGE)) continue;
            double alpha=latest ? 1 : .25+.75*(1.-(double)age/DECODER_HISTORY_AGE);
            cairo_set_source_rgba(cr,50./255,205./255,50./255,alpha);
            DecoderConstellation *points=&v->history[slot];
            for (uint32_t i=0;i<points->count;++i) {
                double re=points->iq[2*i], im=points->iq[2*i+1];
                if (!isfinite(re) || !isfinite(im)) continue;
                cairo_rectangle(cr,floor(left+size/2+re*scale),floor(top+size/2-im*scale),1,1);
            }
            cairo_fill(cr);
        }
        cairo_restore(cr);
    }
    cairo_restore(cr);
    plot_font(cr,"sans",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_source_rgb(cr,.8,.8,.8); cairo_set_font_size(cr,12);
    cairo_move_to(cr,left+6,top+16); cairo_show_text(cr,fresh ? (dx ? "LSB" : "Q") : "No current constellation");
    cairo_move_to(cr,left+size-(dx ? 32 : 14),top+size/2-6); cairo_show_text(cr,dx ? "MSB" : "I");
    if (dx) {
        cairo_move_to(cr,left+6,top+size-6);
        cairo_show_text(cr,"Zachte bits uit de trellis (4GFSK)");
    }
    return FALSE;
}

static GtkWidget *label(GtkWidget *box, const char *text) {
    GtkWidget *l=gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l),0);
    gtk_label_set_ellipsize(GTK_LABEL(l),PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(box),l,FALSE,FALSE,0);
    return l;
}

static GtkWidget *field(GtkWidget *grid, int column, int row, const char *name,
                        const char *unit, gboolean numeric) {
    GtkWidget *caption=gtk_label_new(name), *value=gtk_label_new("—");
    gtk_style_context_add_class(gtk_widget_get_style_context(caption),"decoder-caption");
    gtk_style_context_add_class(gtk_widget_get_style_context(value),"decoder-value");
    gtk_label_set_xalign(GTK_LABEL(caption),0);
    gtk_grid_attach(GTK_GRID(grid),caption,column,row,1,1);
    gtk_label_set_xalign(GTK_LABEL(value),numeric ? 1 : 0);
    /* Bound both size requests so changing digits or missing data cannot
     * move neighbouring fields. Long values remain available as tooltips. */
    gtk_label_set_ellipsize(GTK_LABEL(value),PANGO_ELLIPSIZE_END);
    gtk_label_set_width_chars(GTK_LABEL(value),10);
    gtk_label_set_max_width_chars(GTK_LABEL(value),10);
    if (numeric) {
        PangoAttrList *attrs=pango_attr_list_new();
        pango_attr_list_insert(attrs,pango_attr_family_new("monospace"));
        gtk_label_set_attributes(GTK_LABEL(value),attrs);
        pango_attr_list_unref(attrs);
    }
    gtk_grid_attach(GTK_GRID(grid),value,column+1,row,1,1);
    GtkWidget *units=gtk_label_new(unit);
    gtk_style_context_add_class(gtk_widget_get_style_context(units),"decoder-unit");
    gtk_label_set_xalign(GTK_LABEL(units),0);
    gtk_grid_attach(GTK_GRID(grid),units,column+2,row,1,1);
    g_object_set_data(G_OBJECT(value),"caption",caption);
    g_object_set_data(G_OBJECT(value),"units",units);
    return value;
}

static GtkWidget *name_field(GtkWidget *grid, int row, const char *name) {
    GtkWidget *caption=gtk_label_new(name), *value=gtk_label_new("—");
    gtk_style_context_add_class(gtk_widget_get_style_context(caption),"decoder-caption");
    gtk_style_context_add_class(gtk_widget_get_style_context(value),"decoder-value");
    gtk_label_set_xalign(GTK_LABEL(caption),0);
    gtk_label_set_xalign(GTK_LABEL(value),0);
    gtk_label_set_ellipsize(GTK_LABEL(value),PANGO_ELLIPSIZE_END);
    gtk_label_set_width_chars(GTK_LABEL(value),12);
    gtk_label_set_max_width_chars(GTK_LABEL(value),12);
    gtk_grid_attach(GTK_GRID(grid),caption,0,row,1,1);
    gtk_grid_attach(GTK_GRID(grid),value,1,row,5,1);
    g_object_set_data(G_OBJECT(value),"caption",caption);
    return value;
}

GtkWidget *decoder_view_create(DecoderView *v) {
    v->fd=-1;
    GtkWidget *row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    GtkWidget *square=gtk_aspect_frame_new("Constellation",0,0,1,FALSE);
    gtk_widget_set_size_request(square,228,248);
    gtk_widget_set_valign(square,GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(row),square,FALSE,FALSE,0);
    v->area=gtk_drawing_area_new();
    gtk_widget_set_size_request(v->area,220,220);
    gtk_container_add(GTK_CONTAINER(square),v->area);
    g_signal_connect(v->area,"draw",G_CALLBACK(draw_constellation),v);
    GtkWidget *frame=gtk_frame_new("Service info"), *box=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);
    v->service_frame=frame;
    gtk_container_set_border_width(GTK_CONTAINER(box),8);
    gtk_container_add(GTK_CONTAINER(frame),box);
    gtk_box_pack_start(GTK_BOX(row),frame,FALSE,FALSE,0);
    v->state=label(box,"");
    GtkWidget *lamps=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,18);
    gtk_widget_set_halign(lamps,GTK_ALIGN_START);
    gtk_box_set_homogeneous(GTK_BOX(lamps),TRUE);
    gtk_box_pack_start(GTK_BOX(box),lamps,FALSE,FALSE,0);
    for (int i=0;i<4;++i) {
        v->lamps[i]=label(lamps,"");
        gtk_label_set_width_chars(GTK_LABEL(v->lamps[i]),9);
        gtk_label_set_max_width_chars(GTK_LABEL(v->lamps[i]),9);
        gtk_box_set_child_packing(GTK_BOX(lamps),v->lamps[i],TRUE,TRUE,0,GTK_PACK_START);
    }
    GtkWidget *grid=gtk_grid_new();
    gtk_widget_set_name(grid,"decoder-grid");
    gtk_widget_set_halign(grid,GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box),grid,FALSE,FALSE,0);
    v->snr=field(grid,0,0,"SNR","dB",TRUE);
    v->pilot=field(grid,3,0,"Pilot","%",TRUE);
    v->cfo=field(grid,0,1,"CFO","Hz",TRUE);
    v->buffer=field(grid,3,1,"Buffer","%",TRUE);
    v->rms=field(grid,0,2,"IQ RMS","dBFS",TRUE);
    v->peak=field(grid,3,2,"Peak","dBFS",TRUE);
    gtk_widget_set_tooltip_text(v->buffer,"OFDM → FEC queue fill level; excludes the task currently being processed.");
    v->service=name_field(grid,3,"Service");
    v->provider=name_field(grid,4,"Provider");
    v->modulation=name_field(grid,5,"Mode");
    v->video_codec=field(grid,0,6,"Video codec","",FALSE);
    v->audio_codec=field(grid,3,6,"Audio codec","",FALSE);
    v->fec=field(grid,0,7,"FEC","",FALSE);
    v->guard=field(grid,3,7,"GI","",FALSE);
    v->packets=field(grid,0,8,"TS","",TRUE);
    v->written=field(grid,3,8,"Output","",TRUE);
    v->rs_ok=field(grid,0,9,"RS OK","",TRUE);
    v->rs_errors=field(grid,3,9,"RS errors","",TRUE);
    v->cc_errors=field(grid,0,10,"CC errors","",TRUE);
    v->margin=field(grid,3,10,"D margin","dB",TRUE);
    v->country=name_field(grid,11,"Country");
    gtk_widget_set_no_show_all(v->country,TRUE);
    gtk_widget_set_no_show_all(g_object_get_data(G_OBJECT(v->country),"caption"),TRUE);
    return row;
}

void decoder_view_stop(DecoderView *v) {
    if (v->fd>=0 && v->port) close(v->fd);
    v->fd=-1; v->port=0; v->active=FALSE;
    memset(v->last_rf,0,sizeof(v->last_rf));
    memset(v->dvbt_lamp_last_seen,0,sizeof(v->dvbt_lamp_last_seen));
    v->selected_service_id=0;
    v->service_valid=FALSE; v->selected_service[0]=v->selected_provider[0]=0;
    v->selected_video_codec[0]=v->selected_audio_codec[0]=0;
    v->status_time=v->points_time=v->buffer_time=v->health_time=0;
    memset(v->history_time,0,sizeof(v->history_time));
    v->history_next=0;
    memset(&v->queue,0,sizeof(v->queue));
    v->mt_valid=FALSE;
    v->wbfm_stereo_time=v->wbfm_report_time=v->wbfm_pi_unix=0;
    v->audio_time=0;
    v->wbfm_generation=0;
    v->wbfm_report=(DecoderWbfm){0};
    memset(&v->status,0,sizeof(v->status)); memset(&v->points,0,sizeof(v->points));
}

gboolean decoder_view_start(DecoderView *v) {
    decoder_view_stop(v);
    int fd=socket(AF_INET,SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC,0);
    if (fd<0) return FALSE;
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    socklen_t size=sizeof(addr);
    if (bind(fd,(struct sockaddr *)&addr,size)<0 || getsockname(fd,(struct sockaddr *)&addr,&size)<0) {
        close(fd); return FALSE;
    }
    v->fd=fd; v->port=ntohs(addr.sin_port);
    return TRUE;
}

static void receive_frames(DecoderView *v) {
    if (v->fd<0 || !v->port) return;
    union { DecoderMtStatus mt; DecoderStatus status; DecoderConstellation points; DecoderBuffer queue; DecoderDvbtHealth health; DecoderWbfm wbfm; DecoderAudioPeak audio; } frame;
    /* Bound GUI work even if a backend produces too many updates. MSG_TRUNC
     * ensures oversized datagrams cannot masquerade as a valid frame. */
    for (int i=0;i<64;++i) {
        ssize_t n=recv(v->fd,&frame,sizeof(frame),MSG_DONTWAIT | MSG_TRUNC);
        if (n<0) break;
        if (n<8 || frame.status.magic!=DECODER_MONITOR_MAGIC || !v->active) continue;
        if (frame.status.type==DECODER_STATUS && (n==sizeof(DecoderStatus) || (v->hardware_ts && n==sizeof(DecoderMtStatus)))) {
            if (n==sizeof(DecoderMtStatus) && v->mt_expected_khz && frame.mt.frequency_khz!=v->mt_expected_khz) {
                v->mt_valid=FALSE;
                continue;
            }
            v->mt_valid=n==sizeof(DecoderMtStatus);
            if (v->mt_valid) {
                v->mt_lna_gain_db=frame.mt.lna_gain_db;
                v->mt_rf_input_dbm=frame.mt.rf_input_dbm;
                v->mt_agc1=frame.mt.agc1; v->mt_agc2=frame.mt.agc2;
                v->mt_bch_flag=frame.mt.bch_flag;
            }
            if (v->hardware_ts && frame.status.satellite) {
                /* The USB relay owns TS counters and service lock. The RF
                 * monitor cannot observe either at its demodulator registers. */
                unsigned mask=DECODER_TS|DECODER_SERVICE;
                frame.status.locks=(frame.status.locks & ~mask)|(v->status.locks & mask);
                frame.status.lock_valid=(frame.status.lock_valid & ~mask)|(v->status.lock_valid & mask);
                frame.status.packets=v->status.packets;
                frame.status.written_packets=v->status.written_packets;
                g_strlcpy(frame.status.service,v->status.service,sizeof(frame.status.service));
                g_strlcpy(frame.status.provider,v->status.provider,sizeof(frame.status.provider));
            }
            v->status=frame.status;
            v->status.service[sizeof(v->status.service)-1]=0;
            v->status.provider[sizeof(v->status.provider)-1]=0;
            v->status.modulation[sizeof(v->status.modulation)-1]=0;
            v->status.fec[sizeof(v->status.fec)-1]=0;
            v->status.guard[sizeof(v->status.guard)-1]=0;
            v->status_time=g_get_monotonic_time();
            if (!v->hardware_ts) {
                const float rf[]={v->status.cfo_hz,v->status.rms_dbfs,v->status.peak_dbfs};
                for (unsigned i=0;i<G_N_ELEMENTS(rf);++i) if (isfinite(rf[i])) {
                    v->last_rf[i].value=rf[i];
                    v->last_rf[i].time=v->status_time;
                }
            }
        } else if ((frame.points.type==DECODER_CONSTELLATION || frame.points.type==DECODER_DX_SOFT_BITS) && n==sizeof(DecoderConstellation) && frame.points.count<=DECODER_POINTS) {
            if (v->hardware_ts && v->mt_expected_khz && !v->mt_valid) continue;
            if (v->points.type!=frame.points.type)
                memset(v->history_time,0,sizeof(v->history_time));
            if (!frame.points.count) {
                v->points.type=frame.points.type;
                v->points.count=0;
                v->points_time=0;
                memset(v->history_time,0,sizeof(v->history_time));
                continue;
            }
            v->points=frame.points; v->points_time=g_get_monotonic_time();
            v->points_received_us=g_get_real_time();
            v->history[v->history_next]=frame.points;
            v->history_time[v->history_next]=v->points_time;
            v->history_next=(v->history_next+1)%DECODER_HISTORY_FRAMES;
        } else if (frame.wbfm.type==DECODER_WBFM && n==sizeof(DecoderWbfm)) {
            if (frame.wbfm.generation!=v->wbfm_generation ||
                frame.wbfm.sequence<=v->wbfm_report.sequence) continue;
            if (frame.wbfm.rds.pi!=v->wbfm_report.rds.pi || frame.wbfm.rds.pi_age_ms<200)
                v->wbfm_pi_unix=(g_get_real_time()-(gint64)frame.wbfm.rds.pi_age_ms*1000)/G_USEC_PER_SEC;
            memcpy(v->audio_peak,frame.wbfm.audio_peak,sizeof(v->audio_peak));
            v->audio_time=g_get_monotonic_time();
            v->wbfm_report=frame.wbfm;
            v->wbfm_report_time=g_get_monotonic_time();
            v->wbfm_stereo_time=frame.wbfm.stereo==1 ? g_get_monotonic_time() : 0;
        } else if (frame.audio.type==DECODER_AUDIO_PEAK && n==sizeof(DecoderAudioPeak)) {
            memcpy(v->audio_peak,frame.audio.peak,sizeof(v->audio_peak));
            v->audio_time=g_get_monotonic_time();
        } else if (frame.health.type==DECODER_DVBT_HEALTH && n==sizeof(DecoderDvbtHealth)) {
            v->health=frame.health; v->health.outer_state[sizeof(v->health.outer_state)-1]=0;
            v->health_time=g_get_monotonic_time();
            v->health_received_us=g_get_real_time();
        } else if (frame.queue.type==DECODER_BUFFER && n==sizeof(DecoderBuffer)) {
            v->queue=frame.queue; v->buffer_time=g_get_monotonic_time();
        }
    }
}

static void set_value(GtkWidget *widget, const char *value) {
    char *valid=g_utf8_make_valid(value,-1);
    gtk_label_set_text(GTK_LABEL(widget),*valid ? valid : "—");
    gtk_widget_set_tooltip_text(widget,*valid ? valid : NULL);
    g_free(valid);
}

static void measurement(GtkWidget *widget, const char *format, double value) {
    char text[32];
    if (isfinite(value)) g_snprintf(text,32,format,value);
    else g_strlcpy(text,"—",32);
    if (strcmp(gtk_label_get_text(GTK_LABEL(widget)),text))
        set_value(widget,text);
}

static void update_margin(DecoderView *v, gboolean fresh, const char *mode) {
    const DecoderStatus *s=&v->status;
    gboolean terrestrial=!strcmp(mode,"DVB-T") && !v->hardware_ts && !s->satellite;
    gboolean matches=terrestrial || (s->satellite==1 && !strcmp(mode,"DVB-S")) ||
                     (s->satellite==2 && !strcmp(mode,"DVB-S2"));
    double margin=fresh && matches ? decoder_margin_db(s) : NAN;
    char text[768];
    if (isfinite(margin)) {
        /* Round before colouring so a displayed zero never appears negative. */
        double shown=round(margin*10)/10;
        if (shown==0) shown=0; /* Avoid -0.0. */
        const char *color=shown<0 ? "#e05a55" : shown<2 ? "#e8b44c" : "#36d866";
        g_snprintf(text,sizeof(text),"<span foreground=\"%s\" weight=\"bold\">%+.1f</span>",color,shown);
        gtk_label_set_markup(GTK_LABEL(v->margin),text);
        if (terrestrial)
            g_snprintf(text,sizeof(text),
                "%.1f dB from QPSK constellation error minus %.1f dB reference for FEC %s.\n"
                "Zero equals the Gaussian-channel reference in ETSI EN 300 744 V1.6.2, table A.1. "
                "The decoding threshold of this receiver can differ.",
                s->snr_db,decoder_margin_reference(s),s->fec);
        else g_snprintf(text,sizeof(text),
            "Estimated MER reserve: %.1f dB MER minus %.2f dB reference.\n"
            "%s%s\nRed: below 0 dB; amber: 0 to 2 dB; green: at least 2 dB.\n"
            "A signal report estimate, not a calibrated decoding limit; fading and interference can still cause errors.",
            s->mer_db,decoder_margin_reference(s),
            s->satellite==2 ? "DVB-S2 AWGN reference (ETSI EN 302 307-1, table 13)." :
                             "DVB-S reference (ETSI EN 300 421, table 3, converted to Es/N0).",
            s->satellite==2 && s->short_frame ? " Short frame: approximate +0.30 dB allowance." : "");
    } else {
        gtk_label_set_text(GTK_LABEL(v->margin),"—");
        g_snprintf(text,sizeof(text),!strcmp(mode,"DVB-T") ?
            "Requires current DVB-T 2K QPSK measurements, OFDM lock and a known FEC." :
            "Estimated MER reserve. Requires current MER, sync/PL lock and a supported modulation/FEC and frame size.");
    }
    gtk_widget_set_tooltip_text(v->margin,text);
}

static void rds_text(GtkWidget *label,const uint8_t *bytes,unsigned length) {
    char output[64*4+1], *p=output;
    for (unsigned i=0;i<length;i++) p+=g_unichar_to_utf8(rds_character(bytes[i]),p);
    *p=0;
    const char *value=length ? output : "—";
    if (strcmp(gtk_label_get_text(GTK_LABEL(label)),value)) gtk_label_set_text(GTK_LABEL(label),value);
}

static void update_rds(DecoderView *v,gboolean active) {
    const RdsInfo *r=&v->wbfm_report.rds;
    gboolean fresh=active && r->detected && g_get_monotonic_time()-v->wbfm_report_time<G_USEC_PER_SEC;
    const char *markup=fresh ? "<span foreground='#36d866'>●</span> RDS" :
                               "<span foreground='#888888'>●</span> RDS";
    if (strcmp(gtk_label_get_label(GTK_LABEL(v->rds_lamp)),markup))
        gtk_label_set_markup(GTK_LABEL(v->rds_lamp),markup);
    char pi[64]="—";
    if (active && r->pi) {
        g_snprintf(pi,sizeof(pi),"%04X",r->pi);
        if (!fresh || r->pi_age_ms>=500) {
            GDateTime *when=g_date_time_new_from_unix_utc(v->wbfm_pi_unix);
            char *time=g_date_time_format(when,"%H:%M:%S UTC");
            g_snprintf(pi,sizeof(pi),"%04X · %s",r->pi,time);
            g_free(time); g_date_time_unref(when);
        }
    }
    if (strcmp(gtk_label_get_text(GTK_LABEL(v->rds_fields[0])),pi))
        gtk_label_set_text(GTK_LABEL(v->rds_fields[0]),pi);
    rds_text(v->rds_fields[1],r->ps,active ? MIN(r->ps_length,sizeof(r->ps)) : 0);
    rds_text(v->rds_fields[2],r->rt,active ? MIN(r->rt_length,sizeof(r->rt)) : 0);
}

void decoder_view_tick(DecoderView *v, gboolean active, const char *mode) {
    v->active=active;
    receive_frames(v);
    if (v->audio_meter && gtk_widget_get_visible(v->audio_meter)) gtk_widget_queue_draw(v->audio_meter);
    if (!strcmp(mode,"NICAM-728")) return;
    if (!strcmp(mode,"digiNICAM") || !strcmp(mode,"AVM")) {
        if (v->area) gtk_widget_queue_draw(v->area);
        return;
    }
    if (g_str_has_prefix(mode,"WBFM")) {
        gboolean stereo=active && v->wbfm_stereo_time &&
            g_get_monotonic_time()-v->wbfm_stereo_time<G_USEC_PER_SEC;
        const char *markup=stereo ? "<span foreground='#36d866'>●</span> Stereo" :
                                    "<span foreground='#888888'>●</span> Stereo";
        if (v->wbfm_signal) {
            float db=v->wbfm_report.signal_dbfs;
            char level[32]="—", snr[32]="—", peak[48]="—", power[32]="—";
            if (active && v->wbfm_report_time && g_get_monotonic_time()-v->wbfm_report_time<G_USEC_PER_SEC) {
                float khz=v->wbfm_report.mpx_peak_khz;
                if (isfinite(khz)) g_snprintf(peak,sizeof(peak),"%.1f kHz (%.0f%%)",khz,100.*khz/75.);
                float dbr=v->wbfm_report.mpx_power_dbr;
                if (isfinite(dbr)) g_snprintf(power,sizeof(power),"%+.1f dBr",dbr);
                else if (dbr==-INFINITY) g_strlcpy(power,"−∞ dBr",sizeof(power));
                if (isfinite(v->wbfm_report.snr_db))
                    g_snprintf(snr,sizeof(snr),"%.1f dB",v->wbfm_report.snr_db);
                if (isfinite(db)) g_snprintf(level,sizeof(level),"%.1f dBFS",db);
                else if (db==-INFINITY) g_strlcpy(level,"−∞ dBFS",sizeof(level));
            }
            if (v->wbfm_peak && strcmp(gtk_label_get_text(GTK_LABEL(v->wbfm_peak)),peak))
                gtk_label_set_text(GTK_LABEL(v->wbfm_peak),peak);
            if (v->wbfm_power && strcmp(gtk_label_get_text(GTK_LABEL(v->wbfm_power)),power))
                gtk_label_set_text(GTK_LABEL(v->wbfm_power),power);
            if (v->wbfm_snr && strcmp(gtk_label_get_text(GTK_LABEL(v->wbfm_snr)),snr))
                gtk_label_set_text(GTK_LABEL(v->wbfm_snr),snr);
            if (strcmp(gtk_label_get_text(GTK_LABEL(v->wbfm_signal)),level))
                gtk_label_set_text(GTK_LABEL(v->wbfm_signal),level);
        }
        if (v->rds_lamp) update_rds(v,active);
        if (v->stereo_lamp && strcmp(gtk_label_get_label(GTK_LABEL(v->stereo_lamp)),markup))
            gtk_label_set_markup(GTK_LABEL(v->stereo_lamp),markup);
        return;
    }
    if (!v->area) return;
    gboolean fresh=active && v->status_time && g_get_monotonic_time()-v->status_time<(v->hardware_ts ? 2*G_USEC_PER_SEC : STATUS_AGE);
    DecoderStatus *s=&v->status;
    gboolean satellite=!strcmp(mode,"DVB-S") || !strcmp(mode,"DVB-S2");
    gboolean dab=!strcmp(mode,"DAB");
    gtk_widget_set_visible(v->country,dab);
    gtk_widget_set_visible(g_object_get_data(G_OBJECT(v->country),"caption"),dab);
    gboolean t2=!strcmp(mode,"DVB-T2");
    gboolean s2=!strcmp(mode,"DVB-S2");
    update_margin(v,fresh,mode);
    GtkWidget *fields[]={v->service,v->provider,v->pilot,v->buffer,v->video_codec,v->packets,v->written,v->rs_ok,v->rs_errors,v->cc_errors,v->margin};
    const char *dab_names[]={"Ensemble","Station","CP lock","Capture","Slideshow","FIB OK","Audio","FIGs","FIB errors","IQ drops","MER"};
    const char *dvb_names[]={"Service","Provider","Pilot","Buffer","Video codec","TS","Output","RS OK","RS errors","CC errors","D margin"};
    for (unsigned i=0;i<G_N_ELEMENTS(fields);++i)
        gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(fields[i]),"caption")),dab ? dab_names[i] : dvb_names[i]);
    gboolean mt=v->hardware_ts && satellite;
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->rms),"caption")),mt ? "AGC1" : "IQ RMS");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->peak),"caption")),mt ? "AGC2" : "Peak");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->rms),"units")),mt ? "raw" : "dBFS");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->peak),"units")),mt ? "raw" : "dBFS");
    if (mt) gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->buffer),"caption")),"LNA gain");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->buffer),"units")),mt ? "dB" : "%");
    if (dab) measurement(v->margin,"%.1f",fresh ? s->mer_db : NAN);
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->snr),"caption")),satellite ? "MER" : "SNR");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->pilot),"caption")),dab ? "CP lock" : satellite ? "Pilots" : "Pilot");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->pilot),"units")),satellite ? "" : "%");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->guard),"caption")),satellite ? "Frame" : "GI");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->rs_ok),"caption")),dab ? "FIGs" : (s2 || t2) ? "BCH OK" : "RS OK");
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(v->rs_errors),"caption")),mt && s2 ? "BCH flag" : dab ? "FIB errors" : (s2 || t2) ? "BCH errors" : "RS errors");
    gtk_widget_set_tooltip_text(v->buffer,mt ? "Estimated gain of the selected input LNA" : dab ? "Progress of the current 8-second FIC/TII capture" : t2 ? "Live IQ queue fill level (loss counters above)" : satellite ? "Not reported by this decoder" : "OFDM → FEC queue fill level");
    /* Use the TS parser's per-service SDT metadata across DVB-T decoder blocks. */
    gboolean software_dvbt=!strcmp(mode,"DVB-T") && !v->hardware_ts;
    gboolean selected_dvbt=software_dvbt && v->selected_service_id;
    if ((satellite || t2 || selected_dvbt) && !v->hardware_ts) {
        s->lock_valid |= DECODER_SERVICE;
        if (v->service_valid && (!selected_dvbt || (s->locks & DECODER_TS))) s->locks |= DECODER_SERVICE; else s->locks &= ~DECODER_SERVICE;
        g_strlcpy(s->service,v->selected_service,sizeof(s->service));
        g_strlcpy(s->provider,v->selected_provider,sizeof(s->provider));
    }
    char text[512];
    g_snprintf(text,sizeof(text),"%s · %s",mode,!active ? "stopped" : fresh ? "live" : "waiting for decoder status");
    if (t2 && fresh) g_snprintf(text,sizeof(text),"DVB-T2 · PLP %d · LDPC: %s · IQ lost: %" G_GUINT64_FORMAT " · FEC frames lost: %" G_GUINT64_FORMAT,
        s->plp_id,s->ldpc_backend==2 ? "GPU" : s->ldpc_backend==1 ?
            (s->ldpc_gpu_requested ? "CPU (fallback)" : "CPU") : "waiting",s->input_dropped,s->fec_frames_dropped);
    if (v->rtl_dvbt && fresh)
        g_snprintf(text,sizeof(text),"DVB-T · RTL2832 · TS %.2f Mbit/s",v->rtl_ts_bps/1e6);
    gtk_label_set_text(GTK_LABEL(v->state),text);
    const char *names[]={dab ? "Sync" : satellite ? (s2 ? "PL lock" : "Sync") : "OFDM", dab ? "FIC" : "FEC", dab ? "Ensemble" : "TS", dab ? "Audio" : "Service"};
    gint64 now=g_get_monotonic_time();
    for (int i=0;i<4;++i) {
        unsigned lock=dab && i>=2 ? (i==2 ? DECODER_SERVICE : DECODER_TS) : (1u<<i);
        gboolean lit=(s->locks & lock)!=0;
        /* These three DVB-T flags describe individual processing blocks. */
        if (software_dvbt && i>0) {
            if (!fresh || !(s->locks & DECODER_OFDM) ||
                (lock==DECODER_SERVICE && selected_dvbt && !v->service_valid))
                v->dvbt_lamp_last_seen[i]=0;
            else if (lit)
                v->dvbt_lamp_last_seen[i]=v->status_time;
            else if (v->dvbt_lamp_last_seen[i] && now-v->dvbt_lamp_last_seen[i]<G_USEC_PER_SEC)
                lit=TRUE;
        }
        const char *color=(!fresh || ((satellite || dab || v->hardware_ts) && !(s->lock_valid & lock))) ? "#888888" : lit ? "#36d866" : "#e05a55";
        g_snprintf(text,sizeof(text),"<span foreground=\"%s\">●</span> %s",color,names[i]);
        if (strcmp(gtk_label_get_label(GTK_LABEL(v->lamps[i])),text))
            gtk_label_set_markup(GTK_LABEL(v->lamps[i]),text);
    }
    if (fresh) {
        measurement(v->snr,"%.1f",satellite ? s->mer_db : s->snr_db);
        if (satellite) set_value(v->pilot,s2 && s->modcod>0 ? (s->pilots ? "on" : "off") : "");
        else measurement(v->pilot,"%.0f",100*s->pilot_lock);
        GtkWidget *rf_fields[]={v->cfo,v->rms,v->peak};
        float rf[]={s->cfo_hz,s->rms_dbfs,s->peak_dbfs};
        for (unsigned i=0;i<G_N_ELEMENTS(rf);++i) {
            /* Intermediate decoder reports can omit individual measurements. */
            if (!isfinite(rf[i]) && !v->hardware_ts && !dab && v->last_rf[i].time &&
                now-v->last_rf[i].time<2*G_USEC_PER_SEC)
                rf[i]=v->last_rf[i].value;
            measurement(rf_fields[i],i==0 ? "%+.1f" : "%.1f",rf[i]);
        }
        set_value(v->service,s->service); set_value(v->provider,s->provider);
        if (s->buffer_valid && isfinite(s->buffer_percent))
            g_snprintf(text,sizeof(text),"%.0f",CLAMP(s->buffer_percent,0,100));
        else g_snprintf(text,sizeof(text),"—");
        gtk_label_set_text(GTK_LABEL(v->buffer),text);
        set_value(v->modulation,s->modulation); set_value(v->fec,s->fec);
        set_value(v->guard,satellite ? (s2 && s->modcod>0 ? (s->short_frame ? "short" : "normal") : "") : s->guard);
        measurement(v->packets,"%.0f",s->packets); measurement(v->written,"%.0f",s->written_packets);
        measurement(v->rs_ok,"%.0f",s->rs_ok); measurement(v->rs_errors,"%.0f",s->rs_uncorrectable);
        measurement(v->cc_errors,"%.0f",s->cc_errors);
        if (v->hardware_ts) {
            set_value(v->rs_ok,""); set_value(v->rs_errors,""); if (!v->rtl_dvbt) set_value(v->cc_errors,"");
        }
        if (mt && v->mt_valid) {
            measurement(v->buffer,"%.1f",v->mt_lna_gain_db);
            measurement(v->rms,"%.0f",v->mt_agc1);
            measurement(v->peak,"%.0f",v->mt_agc2);
            if (s2 && v->mt_bch_flag>=0) set_value(v->rs_errors,v->mt_bch_flag ? "Error" : "Clear");
        }
        if (satellite && !v->hardware_ts) {
            measurement(v->rs_ok,"%.0f",s->fec_good); measurement(v->rs_errors,"%.0f",s->fec_bad);
            set_value(v->cc_errors,""); set_value(v->written,"");
        }
    } else {
        GtkWidget *fields[]={v->snr,v->pilot,v->cfo,v->rms,v->peak,v->service,v->provider,
            v->modulation,v->fec,v->guard,v->packets,v->written,v->rs_ok,v->rs_errors,v->cc_errors};
        for (size_t i=0;i<G_N_ELEMENTS(fields);++i) set_value(fields[i],"");
        gtk_label_set_text(GTK_LABEL(v->buffer),"—");
    }
    if (active && v->buffer_time && g_get_monotonic_time()-v->buffer_time<STATUS_AGE && v->queue.capacity) {
        g_snprintf(text,sizeof(text),"%.0f",CLAMP(100. * v->queue.queued/v->queue.capacity,0,100));
        gtk_label_set_text(GTK_LABEL(v->buffer),text);
    }
    /* Service metadata remains useful through brief losses of decoder lock. */
    set_value(v->video_codec,active ? v->selected_video_codec : "");
    set_value(v->audio_codec,active ? v->selected_audio_codec : "");
    gtk_widget_queue_draw(v->area);
}
