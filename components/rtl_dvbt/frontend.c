#define _XOPEN_SOURCE 700
#include "frontend.h"
#include <fcntl.h>
#include <linux/dvb/frontend.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void free_device(gpointer data)
{
    RtlDvbDevice *dev = data;
    g_free(dev->selector);
    g_free(dev->name);
    g_free(dev);
}

static char *usb_serial(const char *entry)
{
    char *link = g_build_filename("/sys/class/dvb", entry, "device", NULL);
    char *path = realpath(link, NULL);
    g_free(link);
    char *serial = NULL;
    while (path && *path) {
        char *vendor = g_build_filename(path, "idVendor", NULL);
        gboolean usb = g_file_test(vendor, G_FILE_TEST_EXISTS);
        g_free(vendor);
        if (usb) {
            char *file = g_build_filename(path, "serial", NULL);
            if (g_file_get_contents(file, &serial, NULL, NULL)) g_strchomp(serial);
            g_free(file);
            break;
        }
        char *slash = strrchr(path, '/');
        if (!slash) break;
        *slash = 0;
    }
    free(path);
    return serial;
}

GPtrArray *rtl_dvbt_devices(void)
{
    GPtrArray *devices = g_ptr_array_new_with_free_func(free_device);
    GDir *dir = g_dir_open("/sys/class/dvb", 0, NULL);
    if (!dir) return devices;
    const char *entry;
    while ((entry = g_dir_read_name(dir))) {
        int adapter, frontend;
        char extra;
        if (sscanf(entry, "dvb%d.frontend%d%c", &adapter, &frontend, &extra) != 2) continue;
        char *path = g_strdup_printf("/dev/dvb/adapter%d/frontend%d", adapter, frontend);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        g_free(path);
        if (fd < 0) continue;
        struct dvb_frontend_info info;
        struct dtv_property prop = {.cmd = DTV_ENUM_DELSYS};
        struct dtv_properties props = {.num = 1, .props = &prop};
        gboolean supported = ioctl(fd, FE_GET_INFO, &info) == 0 &&
            strstr(info.name, "RTL2832") && ioctl(fd, FE_GET_PROPERTY, &props) == 0 &&
            memchr(prop.u.buffer.data, SYS_DVBT, MIN(prop.u.buffer.len, sizeof(prop.u.buffer.data)));
        close(fd);
        if (!supported) continue;
        RtlDvbDevice *dev = g_new0(RtlDvbDevice, 1);
        dev->adapter = adapter;
        dev->frontend = frontend;
        char *serial = usb_serial(entry);
        dev->selector = serial && *serial ? g_strconcat("serial:", serial, NULL) : g_strdup(entry);
        dev->name = g_strdup_printf("%s · %s · %s", info.name, serial && *serial ? serial : "no serial", entry);
        g_free(serial);
        g_ptr_array_add(devices, dev);
    }
    g_dir_close(dir);
    /* Factory serials may be identical. Use the adapter identity in that case. */
    for (guint i = 0; i < devices->len; i++) {
        RtlDvbDevice *dev = devices->pdata[i];
        gboolean duplicate = FALSE;
        for (guint j = i + 1; j < devices->len; j++) {
            RtlDvbDevice *other = devices->pdata[j];
            if (strcmp(dev->selector, other->selector)) continue;
            duplicate = TRUE;
            g_free(other->selector);
            other->selector = g_strdup_printf("dvb%d.frontend%d", other->adapter, other->frontend);
        }
        if (duplicate) {
            g_free(dev->selector);
            dev->selector = g_strdup_printf("dvb%d.frontend%d", dev->adapter, dev->frontend);
        }
    }
    return devices;
}
