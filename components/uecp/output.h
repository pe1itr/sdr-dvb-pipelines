#ifndef LINRAD_UECP_OUTPUT_H
#define LINRAD_UECP_OUTPUT_H
#include "uecp.h"
#include <gio/gio.h>

typedef struct {
    GSocket *socket;
    gboolean warned;
} UecpOutput;

void uecp_output_open(UecpOutput *out);
gboolean uecp_output_send(UecpOutput *out, const uint8_t *wire, size_t size);
#endif
