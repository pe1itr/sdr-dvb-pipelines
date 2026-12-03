#ifndef RTL_DVBT_FRONTEND_H
#define RTL_DVBT_FRONTEND_H

#include <glib.h>

typedef struct {
    char *selector, *name;
    int adapter, frontend;
} RtlDvbDevice;

/* Enumerate RTL2832 frontends advertising SYS_DVBT. Caller owns the array. */
GPtrArray *rtl_dvbt_devices(void);

#endif
