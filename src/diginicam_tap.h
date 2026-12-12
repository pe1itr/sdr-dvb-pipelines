#ifndef LINRAD_DIGINICAM_TAP_H
#define LINRAD_DIGINICAM_TAP_H
#include "iq_output.h"
#include <glib.h>

typedef struct {
    IQOutput *queue;
    GPid pid;
    int input;
    gboolean reported_drop;
} DigiNicamTap;

/* The source supplies raw, packed IQ before the DVB filter or mixer. */
void diginicam_tap_start(DigiNicamTap *tap, const char *settings, double rate, gboolean u8);
void diginicam_tap_feed(DigiNicamTap *tap, const void *iq, size_t bytes);
void diginicam_tap_stop(DigiNicamTap *tap, gboolean eof);
#endif
