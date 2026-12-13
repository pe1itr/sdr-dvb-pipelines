#include "pzn_service.h"
#include <string.h>

static void logo_clear(PznService *s)
{
    g_clear_pointer(&s->fragments,g_free);
    g_clear_pointer(&s->jpeg,g_bytes_unref);
    g_clear_object(&s->preview);
    s->received=s->total=0;
    memset(s->lengths,0,sizeof(s->lengths));
}

void pzn_service_clear(PznService *s)
{
    logo_clear(s);
    g_free(s->rt);
    g_free(s->pty_name);
    *s=(PznService){0};
}

static void logo_fragment(PznService *s, const guint8 *p, gsize size)
{
    if (size<4 || size>203) return;
    unsigned id=p[0], count=p[1], index=p[2], n=size-3;
    if (index>=count || (index+1<count && n!=200)) return;
    if (id!=s->logo_id || count!=s->total) {
        logo_clear(s);
        s->logo_id=id;
        s->total=count;
        s->fragments=g_malloc(200*count);
    }
    if (s->jpeg || s->lengths[index]) return;
    memcpy(s->fragments+index*200,p+3,n);
    s->lengths[index]=n;
    if (++s->received!=count) return;
    size_t bytes=(count-1)*200+s->lengths[count-1];
    if (bytes>=4 && s->fragments[0]==0xff && s->fragments[1]==0xd8 &&
        s->fragments[bytes-2]==0xff && s->fragments[bytes-1]==0xd9) {
        GInputStream *stream=g_memory_input_stream_new_from_data(s->fragments,bytes,NULL);
        s->preview=gdk_pixbuf_new_from_stream_at_scale(stream,144,81,TRUE,NULL,NULL);
        g_object_unref(stream);
    }
    if (s->preview) s->jpeg=g_bytes_new_take(g_steal_pointer(&s->fragments),bytes);
    else logo_clear(s);
}

void pzn_service_packet(PznService *s, unsigned type, const guint8 *p, gsize n)
{
    switch (type) {
    case 0:
        pzn_service_clear(s);
        break;
    case 1:
        g_free(s->rt);
        s->rt=n ? g_utf8_make_valid((const char *)p,n) : g_strdup("");
        break;
    case 2:
        if (n!=6) break;
        s->utc=((guint32)p[0]<<24) | (p[1]<<16) | (p[2]<<8) | p[3];
        s->offset=(gint16)((p[4]<<8) | p[5]);
        s->have_clock=TRUE;
        break;
    case 3:
        if (n<2) break;
        s->pty=p[0]&31;
        s->ta=p[1]&1;
        s->music=(p[1]&2)!=0;
        g_free(s->pty_name);
        s->pty_name=g_utf8_make_valid((const char *)p+2,n-2);
        s->have_programme=TRUE;
        break;
    case 4:
        logo_fragment(s,p,n);
        break;
    case 5:
        if (n==8) memcpy(s->ps,p,8);
        break;
    }
}

json_object *pzn_service_json(const PznService *s, unsigned channel)
{
    json_object *o=json_object_new_object();
    json_object_object_add(o,"rx",json_object_new_int(channel));
    json_object_object_add(o,"ps",s->ps[0] ? json_object_new_string(s->ps) : NULL);
    json_object_object_add(o,"radiotext",s->rt ? json_object_new_string(s->rt) : NULL);
    json_object_object_add(o,"ct_unix",s->have_clock ? json_object_new_int64(s->utc) : NULL);
    json_object_object_add(o,"utc_offset_minutes",s->have_clock ? json_object_new_int(s->offset) : NULL);
    json_object_object_add(o,"pty",s->have_programme ? json_object_new_int(s->pty) : NULL);
    json_object_object_add(o,"pty_name",s->pty_name ? json_object_new_string(s->pty_name) : NULL);
    json_object_object_add(o,"music",s->have_programme ? json_object_new_boolean(s->music) : NULL);
    json_object_object_add(o,"ta",s->have_programme ? json_object_new_boolean(s->ta) : NULL);
    json_object_object_add(o,"logo_fragments",json_object_new_int(s->received));
    json_object_object_add(o,"logo_total",json_object_new_int(s->total));
    json_object_object_add(o,"logo_url",s->jpeg ? json_object_new_string(channel==1 ?
        "/diginicam/1/logo.jpg" : "/diginicam/2/logo.jpg") : NULL);
    return o;
}

char *pzn_service_description(const PznService *s)
{
    GString *text=g_string_new(s->ps);
    if (s->rt && *s->rt) g_string_append_printf(text,"\n%s",s->rt);
    if (s->have_programme)
        g_string_append_printf(text,"\nPTY %d %s · %s · TA %s",s->pty,s->pty_name,
                               s->music ? "Music" : "Speech",s->ta ? "on" : "off");
    if (s->have_clock) {
        GDateTime *utc=g_date_time_new_from_unix_utc(s->utc);
        GDateTime *local=g_date_time_add_minutes(utc,s->offset);
        char *stamp=g_date_time_format(local,"%Y-%m-%d %H:%M:%S");
        g_string_append_printf(text,"\n%s (UTC%c%02d:%02d)",stamp,s->offset<0 ? '-' : '+',abs(s->offset)/60,abs(s->offset)%60);
        g_free(stamp);
        g_date_time_unref(local);
        g_date_time_unref(utc);
    }
    if (s->total) g_string_append_printf(text,"\nLogo %u/%u",s->received,s->total);
    g_strstrip(text->str);
    return g_string_free(text,FALSE);
}
