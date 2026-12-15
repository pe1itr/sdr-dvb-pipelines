#include "plot_font.h"
#ifndef IQ_VIEW_H
#define IQ_VIEW_H
#include "iq_monitor.h"
#include "waterfall_color.h"
#include "../components/avm/spectrum.h"
#include "../components/mt_express/scan.h"
#include "signal_meter.h"
#include "usb_demod.h"
#include <math.h>
#include <sys/socket.h>
#define IQ_VIEW_ROWS 180
#define IQ_PLOT_RIGHT_MARGIN 40
typedef struct {
    GtkWidget *area, *floor_controls, *span_controls, *level_buttons[4], *auto_floor, *filter_toggle, *filter_controls;
    int fd, port, rows;
    guint timer;
    gboolean ts_only;
    IQMonitorFrame frame;
    float history[IQ_VIEW_ROWS][IQ_MONITOR_BINS];
    double bandwidth, center, rate, floor, span, receiver_offset;
    gboolean enabled, active, mt_scan;
    double mt_floor, mt_span;
    gboolean usb_enabled, internal_reference;
    MonitorMode monitor_mode;
    double usb_frequency;
    gint64 last_frame;
    AvmSpectrum avm;
    SignalMeter meter;
} IQView;
static gboolean iq_view_draw(GtkWidget *widget, cairo_t *cr, gpointer data) {
    IQView *v = data;
    double w=gtk_widget_get_allocated_width(widget), h=gtk_widget_get_allocated_height(widget);
    double left=65, right=w-IQ_PLOT_RIGHT_MARGIN, wf=5, wh=h/2-32;
    double top=h/2+25, bottom=h-30;
    double floor=v->mt_scan ? v->mt_floor : v->floor, span=v->mt_scan ? v->mt_span : v->span;
    cairo_set_source_rgb(cr, 0,0,0); cairo_paint(cr);
    if (v->ts_only) return FALSE;
    plot_font(cr,"sans",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_NORMAL); cairo_set_font_size(cr,12);
    cairo_set_source_rgb(cr,.9,.9,.9);
    char text[200];
    if (right <= left || wh <= 0) return FALSE;
    for (int j=0;j<=4;++j) {
        double y=top+(bottom-top)*j/4;
        cairo_set_source_rgb(cr,.2,.2,.2); cairo_move_to(cr,left,y); cairo_line_to(cr,right,y); cairo_stroke(cr);
        g_snprintf(text,sizeof(text),"%.0f",floor+span-span*j/4);
        cairo_set_source_rgb(cr,.8,.8,.8); cairo_move_to(cr,12,y+4); cairo_show_text(cr,text);
    }
    cairo_move_to(cr,4,top-12); cairo_show_text(cr,v->mt_scan ? "rel. dB" : "dBFS/Hz");
    if (v->rows) {
        cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_RGB24,IQ_MONITOR_BINS,IQ_VIEW_ROWS);
        unsigned char *bytes=cairo_image_surface_get_data(surface);
        int stride=cairo_image_surface_get_stride(surface);
        for(int y=0;y<IQ_VIEW_ROWS;++y) for(int x=0;x<IQ_MONITOR_BINS;++x) {
            if (y<v->rows && !isfinite(v->history[y][x])) {
                ((uint32_t *)(bytes+y*stride))[x]=0x303030;
                continue;
            }
            double t=y<v->rows ? (v->history[y][x]-floor)/span : 0;
            ((uint32_t *)(bytes+y*stride))[x]=waterfall_color(t);
        }
        cairo_surface_mark_dirty(surface); cairo_save(cr); cairo_translate(cr,left,wf);
        cairo_scale(cr,(right-left)/IQ_MONITOR_BINS,wh/IQ_VIEW_ROWS);
        cairo_set_source_surface(cr,surface,0,0); cairo_paint(cr); cairo_restore(cr); cairo_surface_destroy(surface);
        cairo_set_source_rgb(cr,.2,1,.45);
        for(int i=0;i<IQ_MONITOR_BINS;++i) {
            double x=left+(right-left)*i/(IQ_MONITOR_BINS-1), y=bottom-CLAMP((v->frame.power[i]-floor)/span,0,1)*(bottom-top);
            if (!isfinite(v->frame.power[i])) continue;
            if(i && isfinite(v->frame.power[i-1])) cairo_line_to(cr,x,y); else cairo_move_to(cr,x,y);
        }
        cairo_stroke(cr);

    }
    double rate=v->rate;
    if(rate>0) {
        /* Use wider tick spacing at higher sample rates. */
        double tick_step=rate>=20000000 ? 2000000 : rate>6000000 ? 1000000 : 25000;
        double low=v->center-rate/2, high=v->center+rate/2;
        cairo_save(cr);
        cairo_set_antialias(cr,CAIRO_ANTIALIAS_NONE);
        cairo_set_source_rgb(cr,1,1,1); cairo_set_line_width(cr,1);
        for (double frequency=ceil(low/tick_step)*tick_step; frequency<=high; frequency+=tick_step) {
            double x=trunc(left+(frequency-low)/rate*(right-left))+.5;
            cairo_move_to(cr,x,wf+wh); cairo_line_to(cr,x,wf+wh+6);
        }
        cairo_stroke(cr);
        cairo_restore(cr);
        for(int j=0;j<=4;++j) {
            double x=left+(right-left)*j/4;
            g_snprintf(text,sizeof(text),"%.6f",(v->center+(j/4.0-.5)*rate)/1e6);
            cairo_text_extents_t ext; cairo_text_extents(cr,text,&ext);
            double tx=CLAMP(x-ext.width/2,left,right-ext.width);
            cairo_set_source_rgb(cr,.9,.9,.9);
            cairo_move_to(cr,tx,wf+wh+18); cairo_show_text(cr,text);
            cairo_move_to(cr,tx,bottom+18); cairo_show_text(cr,text);
        }
    }
    if (rate>0 && !v->mt_scan) {
        double low=v->center-rate/2;
        double shift=isfinite(v->receiver_offset) ? v->receiver_offset : 0;
        double half=CLAMP(v->bandwidth/rate,0,1)*(right-left)/2, center=(left+right)/2+shift/rate*(right-left);
        cairo_save(cr);
        cairo_rectangle(cr,left,top,right-left,bottom-top);
        cairo_rectangle(cr,left,wf,right-left,wh); cairo_clip(cr);
        cairo_set_source_rgba(cr,0.2,.7,1,v->enabled?.12:.035);
        cairo_rectangle(cr,center-half,top,2*half,bottom-top); cairo_fill(cr);
        cairo_set_source_rgba(cr,.3,.8,1,v->enabled?.9:.35);
        for(int side=-1;side<=1;side+=2) {
            cairo_move_to(cr,center+side*half,top); cairo_line_to(cr,center+side*half,bottom);
            cairo_move_to(cr,center+side*half,wf); cairo_line_to(cr,center+side*half,wf+wh);
        }
        cairo_stroke(cr);
        if (shift != 0) {
            const double dash[]={3,3}; cairo_set_dash(cr,dash,2,0);
            cairo_move_to(cr,center,top); cairo_line_to(cr,center,bottom);
            cairo_move_to(cr,center,wf); cairo_line_to(cr,center,wf+wh); cairo_stroke(cr);
        }
        cairo_restore(cr);
        /* Right-align the bandwidth just inside the right filter boundary;
         * recompute its position on every draw so it follows the moving line. */
        g_snprintf(text,sizeof(text),"BW %.0f Hz%s",v->bandwidth,v->enabled ? "" : " (off)");
        if (shift) g_snprintf(text,sizeof(text),"Shift %+.3f kHz · BW %.0f Hz%s",shift/1000,v->bandwidth,v->enabled ? "" : " (off)");
        cairo_text_extents_t ext; cairo_text_extents(cr,text,&ext);
        double tx=CLAMP(center+half-6-ext.width-ext.x_bearing,left,right-ext.width), ty=top+18;
        cairo_set_source_rgba(cr,0,0,0,.85);
        cairo_rectangle(cr,tx+ext.x_bearing-3,ty+ext.y_bearing-3,ext.width+6,ext.height+6);
        cairo_fill(cr);
        cairo_set_source_rgb(cr,v->enabled ? .3 : .65,v->enabled ? .8 : .65,v->enabled ? 1 : .65);
        cairo_move_to(cr,tx,ty); cairo_show_text(cr,text);
        if (v->usb_enabled && isfinite(v->usb_frequency)) {
            double beat=left+(v->usb_frequency-low)/rate*(right-left);
            double lower=left+(v->usb_frequency+monitor_low(v->monitor_mode)-low)/rate*(right-left);
            double upper=left+(v->usb_frequency+monitor_high(v->monitor_mode)-low)/rate*(right-left);
            cairo_save(cr);
            cairo_rectangle(cr,left,top,right-left,bottom-top); cairo_clip(cr);
            cairo_set_source_rgba(cr,1,.8,.4,.12);
            cairo_rectangle(cr,lower,top,upper-lower,bottom-top); cairo_fill(cr);
            cairo_set_source_rgb(cr,1,.8,.4); cairo_set_line_width(cr,1);
            cairo_move_to(cr,beat,top); cairo_line_to(cr,beat,bottom); cairo_stroke(cr);
            const double dash[]={4,3}; cairo_set_dash(cr,dash,2,0);
            if (v->monitor_mode!=MONITOR_USB) {
                cairo_move_to(cr,lower,top); cairo_line_to(cr,lower,bottom);
            }
            cairo_move_to(cr,upper,top); cairo_line_to(cr,upper,bottom); cairo_stroke(cr);
            cairo_set_dash(cr,NULL,0,0);
            /* USB dial is the lower edge; FM dial is the channel center. */
            g_snprintf(text,sizeof(text),"%s %.6f MHz",monitor_name(v->monitor_mode),v->usb_frequency/1e6);
            cairo_text_extents(cr,text,&ext);
            tx=CLAMP(beat-6-ext.width,left+3,right-ext.width-3)-ext.x_bearing; ty=top+44;
            cairo_set_source_rgba(cr,0,0,0,.85);
            cairo_rectangle(cr,tx+ext.x_bearing-3,ty+ext.y_bearing-3,ext.width+6,ext.height+6);
            cairo_fill(cr); cairo_set_source_rgb(cr,1,.8,.4);
            cairo_move_to(cr,tx,ty); cairo_show_text(cr,text);
            if (v->active && v->internal_reference) {
                const char *warning="No external ref";
                cairo_text_extents(cr,warning,&ext);
                tx=CLAMP(tx,left+3-ext.x_bearing,right-ext.width-3-ext.x_bearing);
                ty+=19;
                cairo_set_source_rgb(cr,.75,.03,.03);
                cairo_rectangle(cr,tx+ext.x_bearing-3,ty+ext.y_bearing-3,ext.width+6,ext.height+6);
                cairo_fill(cr);
                cairo_set_source_rgb(cr,1,1,1);
                cairo_move_to(cr,tx,ty); cairo_show_text(cr,warning);
            }
            cairo_restore(cr);
        }
    }
    /* Keep the waterfall edge and tick baseline visible before data arrives. */
    cairo_save(cr);
    cairo_set_antialias(cr,CAIRO_ANTIALIAS_NONE);
    cairo_set_source_rgb(cr,.4,.4,.4); cairo_set_line_width(cr,1);
    double baseline=trunc(wf+wh)+.5;
    cairo_move_to(cr,left,baseline); cairo_line_to(cr,right,baseline);
    cairo_stroke(cr);
    cairo_restore(cr);
    cairo_set_source_rgb(cr,.8,.8,.8);
    cairo_move_to(cr,left,top-10); cairo_show_text(cr,v->mt_scan ? "MT scan · frequency (MHz)" : "Spectrum · receive frequency (MHz)");
    return FALSE;
}
static void iq_view_receive(IQView *v) {
    if (!v->meter.mt) signal_meter_configure(&v->meter,v->active,v->enabled,v->bandwidth,
                           v->receiver_offset,v->center,v->rate);
    IQMonitorFrame frame; int count=0;
    while(v->fd>=0 && count++<32) {
        union { IQMonitorFrame iq; MtScanRow scan; } packet;
        ssize_t n=recv(v->fd,&packet,sizeof(packet),MSG_DONTWAIT|MSG_TRUNC);
        if(n<0) break;
        if (v->avm.width>0 && v->active && n>=12 && n<(ssize_t)sizeof(packet) &&
            !memcmp(&packet,"[waterfall] ",12)) {
            avm_spectrum_receive(&v->avm,(const char *)&packet,n);
            continue;
        }
        if (v->mt_scan) {
            const MtScanRow *row=&packet.scan;
            if (!v->active || n!=sizeof(*row) || row->magic!=MT_SCAN_MAGIC ||
                row->center_khz*1000.0!=v->center) continue;
            frame=(IQMonitorFrame){.rate=v->rate};
            for (int i=0;i<IQ_MONITOR_BINS;++i) {
                unsigned point=(i*(MT_SCAN_POINTS-1)+(IQ_MONITOR_BINS-1)/2)/(IQ_MONITOR_BINS-1);
                unsigned code=row->power[point];
                frame.power[i]=code>510 ? NAN : 10*log10(MAX(1u,code)/510.0);
            }
        } else {
            if(n!=sizeof(frame)) continue;
            frame=packet.iq;
            if(frame.magic!=IQ_MONITOR_MAGIC||!isfinite(frame.rate)||frame.rate<=0) continue;
            gboolean valid=TRUE;
            for(int i=0;i<IQ_MONITOR_BINS;++i) if(!isfinite(frame.power[i])) valid=FALSE;
            if(!valid || !v->active) continue;
        }
        if(frame.rate!=v->frame.rate) v->rows=0;
        memmove(v->history+1,v->history,(IQ_VIEW_ROWS-1)*sizeof(v->history[0]));
        memcpy(v->history[0],frame.power,sizeof(frame.power));
        v->frame=frame; v->rows=MIN(v->rows+1,IQ_VIEW_ROWS); v->last_frame=g_get_monotonic_time();
        if (!v->mt_scan) signal_meter_feed(&v->meter,&frame,v->last_frame/1e6);
    }
    gtk_widget_set_sensitive(v->auto_floor,v->rows>0);
    if (v->avm.width>0 && v->avm.area) gtk_widget_queue_draw(v->avm.area);
    gtk_widget_queue_draw(v->area);
    if (v->meter.area) gtk_widget_queue_draw(v->meter.area);
}

static void iq_view_level_refresh(IQView *v) {
    for (int i=0; i<4; ++i) {
        gboolean span=i>=2, up=i%2==0;
        double value=span ? (v->mt_scan ? v->mt_span : v->span) : (v->mt_scan ? v->mt_floor : v->floor);
        gtk_widget_set_sensitive(v->level_buttons[i], up ? value<(span ? 160 : -10) : value>(span ? 10 : -200));
        char *tip=g_strdup_printf("%s %s (5 dB) · currently %.0f %s",
            up ? "Increase" : "Decrease", span ? "range" : "floor", value, span ? "dB" : v->mt_scan ? "rel. dB" : "dBFS/Hz");
        gtk_widget_set_tooltip_text(v->level_buttons[i],tip); g_free(tip);
    }
    gtk_widget_queue_draw(v->area);
}

static void iq_view_level_clicked(GtkButton *button, gpointer data) {
    IQView *v=data;
    int index=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),"level-index"));
    double delta=index%2==0 ? 5 : -5;
    double *level=index>=2 ? (v->mt_scan ? &v->mt_span : &v->span) : (v->mt_scan ? &v->mt_floor : &v->floor);
    *level=CLAMP(*level+delta,index>=2 ? 10 : -200,index>=2 ? 160 : -10);
    iq_view_level_refresh(v);
}

static void iq_view_auto_floor_clicked(GtkButton *button, gpointer data) {
    (void)button;
    IQView *v=data;
    if (!v->rows) return;
    float power[IQ_MONITOR_BINS];
    int count=0;
    for (int i=0;i<IQ_MONITOR_BINS;++i) {
        if (isfinite(v->frame.power[i])) power[count++]=v->frame.power[i];
    }
    if (!count) return;
    qsort(power,count,sizeof(*power),waterfall_compare_power);
    /* Place the lower quartile in the dark blue part of the current palette. */
    double span=v->mt_scan ? v->mt_span : v->span;
    double *floor=v->mt_scan ? &v->mt_floor : &v->floor;
    *floor=CLAMP(round(power[count/4]-0.15*span),-200,-10);
    iq_view_level_refresh(v);
}

/* Anchor the controls to the spectrum axes, including after resizing. */
static gboolean iq_view_control_position(GtkOverlay *overlay, GtkWidget *child, GdkRectangle *rect, gpointer data) {
    (void)overlay; IQView *v=data;
    if (child!=v->floor_controls && child!=v->span_controls && child!=v->filter_controls) return FALSE;
    GtkRequisition size;
    gtk_widget_get_preferred_size(child,NULL,&size);
    int w=gtk_widget_get_allocated_width(v->area), h=gtk_widget_get_allocated_height(v->area);
    if (v->ts_only && child==v->filter_controls) {
        *rect=(GdkRectangle){8,(h-size.height)/2,size.width,size.height};
        return TRUE;
    }
    int y=child==v->floor_controls ? h-33-size.height : h/2+28;
    if (child==v->span_controls) {
        GtkRequisition lower;
        gtk_widget_get_preferred_size(v->floor_controls,NULL,&lower);
        y=MIN(y,h-33-lower.height-3-size.height);
    }
    *rect=(GdkRectangle){child==v->filter_controls ? 69 : w-size.width-5,
                         y,
                         size.width, size.height};
    return TRUE;
}

static double iq_view_saved_level(GKeyFile *config, const char *key, double fallback,
                                  double low, double high) {
    GError *error=NULL;
    double value=g_key_file_get_double(config,"display",key,&error);
    if (error || !isfinite(value) || value<low || value>high) value=fallback;
    g_clear_error(&error);
    return value;
}

static void iq_view_tooltip(IQView *v) {
    gtk_widget_set_tooltip_text(v->area,v->fd<0 ? "IQ monitor could not open a local socket" :
        v->mt_scan ? "Second tuner scan: relative power, newest sweep at the top. Gray cells indicate missing readings." :
        "Waterfall: newest at the top. IQ before filtering; blue → green → yellow = more power. Frequency in MHz. Click the spectrum to tune the active USB / FM / FM-DATA receiver.");
}

static GtkWidget *iq_view_create(IQView *v, GKeyFile *config) {
    v->fd=socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    socklen_t len=sizeof(addr);
    if(v->fd>=0 && (bind(v->fd,(struct sockaddr *)&addr,sizeof(addr)) || getsockname(v->fd,(struct sockaddr *)&addr,&len))) {close(v->fd);v->fd=-1;}
    if(v->fd>=0) v->port=ntohs(addr.sin_port);
    v->mt_floor=-20; v->mt_span=20;
    v->floor=iq_view_saved_level(config,"floor_dbfs_hz",-160,-200,-10);
    v->span=iq_view_saved_level(config,"range_db",100,10,160);
    v->area=gtk_drawing_area_new(); gtk_widget_set_size_request(v->area,600,280);
    iq_view_tooltip(v);
    g_signal_connect(v->area,"draw",G_CALLBACK(iq_view_draw),v);
    GtkWidget *overlay=gtk_overlay_new();
    gtk_container_add(GTK_CONTAINER(overlay),v->area);
    v->floor_controls=gtk_box_new(GTK_ORIENTATION_VERTICAL,1);
    v->span_controls=gtk_box_new(GTK_ORIENTATION_VERTICAL,1);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay),v->floor_controls);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay),v->span_controls);
    v->filter_toggle=gtk_toggle_button_new_with_label("BW");
    gtk_widget_set_name(v->filter_toggle,"spectrum-bw");
    atk_object_set_name(gtk_widget_get_accessible(v->filter_toggle),"IQ bandpass filter on/off");
    v->filter_controls=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);
    gtk_widget_set_name(v->filter_controls,"spectrum-controls");
    gtk_box_pack_start(GTK_BOX(v->filter_controls),v->filter_toggle,FALSE,FALSE,0);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay),v->filter_controls);
    for (int i=0; i<4; ++i) {
        GtkWidget *button=gtk_button_new(), *icon=gtk_image_new_from_icon_name(
            i%2==0 ? "pan-up-symbolic" : "pan-down-symbolic",GTK_ICON_SIZE_MENU);
        gtk_image_set_pixel_size(GTK_IMAGE(icon),12);
        gtk_container_add(GTK_CONTAINER(button),icon);
        gtk_style_context_add_class(gtk_widget_get_style_context(button),"spectrum-arrow");
        atk_object_set_name(gtk_widget_get_accessible(button),
            (const char *[]) {"Increase floor", "Decrease floor", "Increase range", "Decrease range"}[i]);
        g_object_set_data(G_OBJECT(button),"level-index",GINT_TO_POINTER(i));
        g_signal_connect(button,"clicked",G_CALLBACK(iq_view_level_clicked),v);
        gtk_box_pack_start(GTK_BOX(i<2 ? v->floor_controls : v->span_controls),button,FALSE,FALSE,0);
        v->level_buttons[i]=button;
    }
    v->auto_floor=gtk_button_new_with_label("A");
    gtk_style_context_add_class(gtk_widget_get_style_context(v->auto_floor),"spectrum-arrow");
    atk_object_set_name(gtk_widget_get_accessible(v->auto_floor),"Auto scale waterfall floor");
    gtk_widget_set_tooltip_text(v->auto_floor,"Set the waterfall floor to the current noise level");
    gtk_widget_set_sensitive(v->auto_floor,FALSE);
    g_signal_connect(v->auto_floor,"clicked",G_CALLBACK(iq_view_auto_floor_clicked),v);
    gtk_box_pack_start(GTK_BOX(v->floor_controls),v->auto_floor,FALSE,FALSE,0);
    gtk_box_reorder_child(GTK_BOX(v->floor_controls),v->auto_floor,1);
    g_signal_connect(overlay,"get-child-position",G_CALLBACK(iq_view_control_position),v);
    iq_view_level_refresh(v);
    return overlay;
}
#endif
