#ifndef LINRAD_PZN_SERVICE_H
#define LINRAD_PZN_SERVICE_H
#include <gtk/gtk.h>
#include <json-c/json.h>

#define PZN_LOGO_WIDTH 256
#define PZN_LOGO_HEIGHT 144

typedef struct {
    char ps[9], *rt, *pty_name;
    gboolean have_clock, have_programme, music, ta;
    guint32 utc;
    int offset, pty;
    unsigned logo_id, total, received;
    guint8 lengths[255], *fragments;
    GBytes *jpeg;
    GdkPixbuf *preview;
} PznService;

void pzn_service_clear(PznService *s);
void pzn_service_packet(PznService *s, unsigned type, const guint8 *payload, gsize size);
json_object *pzn_service_json(const PznService *s);
char *pzn_service_description(const PznService *s);
#endif
