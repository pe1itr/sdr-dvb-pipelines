#ifndef AVM_SPECTRUM_H
#define AVM_SPECTRUM_H
#include <gtk/gtk.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include "../../src/plot_font.h"
#include "../../src/waterfall_color.h"

#define AVM_WATERFALL_ROWS 120
#define AVM_ROW_US (300 * G_TIME_SPAN_MILLISECOND)

typedef struct {
    GtkWidget *frame, *area, *brighter, *darker;
    float (*history)[512];
    unsigned newest, rows, bins;
    gint64 row_start;
    int brightness;
    double first, step, width, channel_width, shift, rate, cursor;
    gint64 received;
} AvmSpectrum;

static int avm_compare_power(const void *a,const void *b) {
    float x=*(const float *)a, y=*(const float *)b;
    return (x>y)-(x<y);
}

/* One native modem waterfall packet is one Hann-windowed measurement.
 * Store levels relative to the row's background so brightness changes also
 * apply to the visible history. Exclude bins outside the captured IQ band. */
static void avm_spectrum_receive(AvmSpectrum *v, const char *packet, size_t length) {
    char text[3072];
    if (!v->history || length>=sizeof(text) || length<12 || memcmp(packet,"[waterfall] ",12)) return;
    memcpy(text,packet,length);
    text[length]=0;
    char *end;
    double first=g_ascii_strtod(text+12,&end);
    if (*end!=' ' || !isfinite(first)) return;
    double step=g_ascii_strtod(end+1,&end);
    if (*end!=' ' || !isfinite(step) || step<=0) return;
    char *start=end+1;
    unsigned long bins=strtoul(start,&end,10);
    if (end==start || *end!=' ' || bins<1 || bins>512 ||
        fabs(first+(bins/2)*step)>step*.01) return;
    const char *encoded=end+1;
    size_t row_bytes=bins*sizeof(float);
    if (strlen(encoded)!=4*((row_bytes+2)/3)) return;
    gsize bytes;
    float *power=(float *)g_base64_decode(encoded,&bytes);
    float visible[512];
    int count=0;
    if (bytes==row_bytes) {
        for (unsigned i=0;i<bins;i++) {
            double hz=first+i*step;
            if (!isfinite(power[i])) { count=0; break; }
            if (fabs(hz)<=v->width && fabs(v->shift+hz)<=v->rate/2)
                visible[count++]=power[i];
        }
    }
    if (count) {
        qsort(visible,count,sizeof(*visible),avm_compare_power);
        /* Keep ordinary noise dark and reserve headroom for strong signals.
         * A single DC spike must not determine the contrast of the channel. */
        double floor=MAX(visible[count/4]+5.,visible[(count-1)*98/100]-40.);
        gint64 now=g_get_monotonic_time();
        if (!v->received || now-v->received>1500000 || first!=v->first || step!=v->step || bins!=v->bins) {
            v->rows=0;
            v->row_start=now;
        }
        /* Scroll by elapsed time, including when several packets arrive in
         * one GUI tick. Keep short peaks inside each time slot. */
        unsigned advance=(now-v->row_start)/AVM_ROW_US;
        if (!v->rows || advance) {
            for (unsigned j=0;j<advance;j++) {
                v->newest=(v->newest+1)%AVM_WATERFALL_ROWS;
                for (unsigned i=0;i<bins;i++) v->history[v->newest][i]=-1000;
            }
            v->row_start+=advance*AVM_ROW_US;
            v->rows=MIN(v->rows+MAX(advance,1u),AVM_WATERFALL_ROWS);
            for (unsigned i=0;i<bins;i++) v->history[v->newest][i]=power[i]-floor;
        } else {
            for (unsigned i=0;i<bins;i++)
                v->history[v->newest][i]=MAX(v->history[v->newest][i],power[i]-floor);
        }
        v->bins=bins; v->first=first; v->step=step; v->received=now;
    }
    g_free(power);
}

static void avm_spectrum_text(cairo_t *cr,double x,double y,const char *label,double align) {
    cairo_text_extents_t ext;
    cairo_text_extents(cr,label,&ext);
    cairo_move_to(cr,x-ext.width*align-ext.x_bearing,y);
    cairo_show_text(cr,label);
}

static gboolean avm_spectrum_draw(GtkWidget *widget,cairo_t *cr,gpointer data) {
    AvmSpectrum *v=data;
    double w=gtk_widget_get_allocated_width(widget), h=gtk_widget_get_allocated_height(widget);
    double left=32, right=w-20, top=26, bottom=h-29, mid=(left+right)/2;
    cairo_set_source_rgb(cr,.035,.045,.055); cairo_paint(cr);
    if (bottom<=top || right<=left || !(v->width>0)) return FALSE;
    plot_font(cr,"sans",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr,11);
    double dx=(right-left)/(2*v->width);
    char text[96];
    gint64 now=g_get_monotonic_time();
    gboolean fresh=v->received && now-v->received<1500000;
    if (fresh && v->rows) {
        cairo_surface_t *image=cairo_image_surface_create(CAIRO_FORMAT_RGB24,v->bins,AVM_WATERFALL_ROWS);
        uint32_t palette[193];
        for (int c=0;c<193;c++) palette[c]=waterfall_color(c/192.);
        unsigned char *pixels=cairo_image_surface_get_data(image);
        int stride=cairo_image_surface_get_stride(image);
        for (unsigned y=0;y<v->rows;y++) {
            uint32_t *row=(uint32_t *)(pixels+y*stride);
            const float *levels=v->history[(v->newest+AVM_WATERFALL_ROWS-y)%AVM_WATERFALL_ROWS];
            for (unsigned i=0;i<v->bins;i++) {
                double hz=v->first+i*v->step;
                if (fabs(v->shift+hz)<=v->rate/2)
                    row[i]=palette[(int)CLAMP((levels[i]+v->brightness)*4.,0.,192.)];
            }
        }
        cairo_surface_mark_dirty(image);
        cairo_save(cr);
        cairo_rectangle(cr,left,top,right-left,bottom-top); cairo_clip(cr);
        cairo_translate(cr,mid+(v->first-v->step/2)*dx,top);
        cairo_scale(cr,v->step*dx,(bottom-top)/AVM_WATERFALL_ROWS);
        double phase=CLAMP((double)(now-v->row_start)/AVM_ROW_US,0.,1.);
        cairo_set_source_surface(cr,image,0,phase-1.);
        cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_BILINEAR);
        cairo_paint(cr); cairo_restore(cr); cairo_surface_destroy(image);
    }
    if (v->channel_width>0) {
        cairo_set_source_rgba(cr,.53,.69,.76,.55);
        for (int side=-1;side<=1;side+=2) {
            double x=mid+side*v->channel_width*.5*dx;
            cairo_move_to(cr,x,top); cairo_line_to(cr,x,bottom); cairo_stroke(cr);
        }
    }
    for (int i=0;i<=4;i++) {
        double x=left+(right-left)*i/4;
        g_snprintf(text,sizeof(text),"%g",(i-2)*v->width/2000);
        cairo_set_source_rgb(cr,.79,.83,.86);
        avm_spectrum_text(cr,x,bottom+15,text,.5);
    }
    cairo_set_source_rgb(cr,.85,.87,.9);
    avm_spectrum_text(cr,mid,h-2,"Offset (kHz)",.5);
    if (!fresh) avm_spectrum_text(cr,mid,(top+bottom)/2,"Waiting for IQ",.5);
    if (v->cursor>=left && v->cursor<=right) {
        double hz=(v->cursor-mid)/dx;
        cairo_set_source_rgb(cr,.95,.93,.8);
        g_snprintf(text,sizeof(text),"%+.2f kHz   ·   Tune shift %+.2f kHz",hz/1000,(v->shift+hz)/1000);
    } else {
        g_snprintf(text,sizeof(text),"Tune shift %+.2f kHz",v->shift/1000);
    }
    cairo_set_source_rgb(cr,.87,.89,.9); avm_spectrum_text(cr,right,15,text,1);
    return FALSE;
}

static gboolean avm_spectrum_motion(GtkWidget *widget,GdkEventMotion *event,gpointer data) {
    ((AvmSpectrum *)data)->cursor=event->x;
    gtk_widget_queue_draw(widget); return FALSE;
}

static gboolean avm_spectrum_leave(GtkWidget *widget,GdkEventCrossing *event,gpointer data) {
    (void)event;
    ((AvmSpectrum *)data)->cursor=-1;
    gtk_widget_queue_draw(widget); return FALSE;
}

static void avm_waterfall_set_level(AvmSpectrum *v,int level) {
    v->brightness=CLAMP(level,-24,24);
    gtk_widget_set_sensitive(v->brighter,v->brightness<24);
    gtk_widget_set_sensitive(v->darker,v->brightness>-24);
    gtk_widget_queue_draw(v->area);
}

static void avm_waterfall_level(GtkButton *button,gpointer data) {
    AvmSpectrum *v=data;
    avm_waterfall_set_level(v,v->brightness+(GTK_WIDGET(button)==v->brighter ? 3 : -3));
}

static GtkWidget *avm_spectrum_create(AvmSpectrum *v,int brightness) {
    v->frame=gtk_frame_new("AVM tuning waterfall");
    v->area=gtk_drawing_area_new(); v->cursor=-1;
    gtk_widget_set_size_request(v->area,320,180);
    GtkWidget *box=gtk_box_new(GTK_ORIENTATION_VERTICAL,2);
    gtk_container_add(GTK_CONTAINER(v->frame),box);
    gtk_box_pack_start(GTK_BOX(box),v->area,TRUE,TRUE,0);
    v->history=g_malloc0_n(AVM_WATERFALL_ROWS,sizeof(*v->history));
    g_object_set_data_full(G_OBJECT(v->area),"waterfall-history",v->history,g_free);
    GtkWidget *controls=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    gtk_container_set_border_width(GTK_CONTAINER(controls),4);
    gtk_box_pack_start(GTK_BOX(controls),gtk_label_new("Brightness"),FALSE,FALSE,0);
    GtkWidget *arrows=gtk_box_new(GTK_ORIENTATION_VERTICAL,1);
    gtk_box_pack_start(GTK_BOX(controls),arrows,FALSE,FALSE,0);
    for (int i=0;i<2;i++) {
        GtkWidget *button=gtk_button_new();
        GtkWidget *icon=gtk_image_new_from_icon_name(i ? "pan-down-symbolic" : "pan-up-symbolic",GTK_ICON_SIZE_MENU);
        gtk_image_set_pixel_size(GTK_IMAGE(icon),12);
        gtk_container_add(GTK_CONTAINER(button),icon);
        gtk_style_context_add_class(gtk_widget_get_style_context(button),"spectrum-arrow");
        const char *name=i ? "Decrease waterfall brightness" : "Increase waterfall brightness";
        gtk_widget_set_tooltip_text(button,name);
        atk_object_set_name(gtk_widget_get_accessible(button),name);
        gtk_box_pack_start(GTK_BOX(arrows),button,FALSE,FALSE,0);
        g_signal_connect(button,"clicked",G_CALLBACK(avm_waterfall_level),v);
        if (i) v->darker=button; else v->brighter=button;
    }
    gtk_box_pack_start(GTK_BOX(box),controls,FALSE,FALSE,0);
    avm_waterfall_set_level(v,brightness);
    gtk_widget_set_tooltip_text(v->area,"Newest row at the top. Inner markers: AVM channel edges. Point at the station center to read its tune shift.");
    gtk_widget_add_events(v->area,GDK_POINTER_MOTION_MASK|GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(v->area,"draw",G_CALLBACK(avm_spectrum_draw),v);
    g_signal_connect(v->area,"motion-notify-event",G_CALLBACK(avm_spectrum_motion),v);
    g_signal_connect(v->area,"leave-notify-event",G_CALLBACK(avm_spectrum_leave),v);
    return v->frame;
}
#endif
