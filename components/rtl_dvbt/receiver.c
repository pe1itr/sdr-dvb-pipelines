/* DVB tuning, full-multiplex TS tap and output loop adapted from dvbt-wb-rx. */
#define _GNU_SOURCE
#include "frontend.h"
#include "options.h"
#include "../tsscatterfix/src/continuity.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/dvb/dmx.h>
#include <linux/dvb/frontend.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static const unsigned values[][8] = {
    {TRANSMISSION_MODE_AUTO, TRANSMISSION_MODE_2K, TRANSMISSION_MODE_8K},
    {QAM_AUTO, QPSK, QAM_16, QAM_64}, {FEC_AUTO,FEC_1_2,FEC_2_3,FEC_3_4,FEC_5_6,FEC_7_8},
    {GUARD_INTERVAL_AUTO,GUARD_INTERVAL_1_4,GUARD_INTERVAL_1_8,GUARD_INTERVAL_1_16,GUARD_INTERVAL_1_32}
};

static void detected_parameters(int fd, const char **names)
{
    struct dtv_property props[] = {
        {.cmd=DTV_TRANSMISSION_MODE}, {.cmd=DTV_MODULATION},
        {.cmd=DTV_CODE_RATE_HP}, {.cmd=DTV_GUARD_INTERVAL}
    };
    struct dtv_properties request = {.num=G_N_ELEMENTS(props), .props=props};
    if (ioctl(fd, FE_GET_PROPERTY, &request) < 0) return;
    for (guint i=0; i<G_N_ELEMENTS(props); i++) {
        if (props[i].result != 0) continue;
        /* Index zero denotes automatic acquisition, not a decoded value. */
        for (guint j=1; rtl_dvbt_options[i].values[j]; j++) {
            if (props[i].u.data == values[i][j]) {
                names[i] = rtl_dvbt_options[i].values[j];
                break;
            }
        }
    }
}

static int tune(int fd, int frequency, int bandwidth, const unsigned *params)
{
    struct dtv_property props[] = {
        {.cmd=DTV_CLEAR}, {.cmd=DTV_DELIVERY_SYSTEM, .u.data=SYS_DVBT},
        {.cmd=DTV_FREQUENCY, .u.data=frequency}, {.cmd=DTV_BANDWIDTH_HZ, .u.data=bandwidth},
        {.cmd=DTV_TRANSMISSION_MODE, .u.data=params[0]}, {.cmd=DTV_MODULATION, .u.data=params[1]},
        {.cmd=DTV_CODE_RATE_HP, .u.data=params[2]}, {.cmd=DTV_GUARD_INTERVAL, .u.data=params[3]},
        {.cmd=DTV_CODE_RATE_LP, .u.data=FEC_AUTO}, {.cmd=DTV_HIERARCHY, .u.data=HIERARCHY_AUTO},
        {.cmd=DTV_INVERSION, .u.data=INVERSION_AUTO}, {.cmd=DTV_TUNE}
    };
    struct dtv_properties request = {.num=G_N_ELEMENTS(props), .props=props};
    return ioctl(fd, FE_SET_PROPERTY, &request);
}

static double stat_db(int fd, unsigned cmd)
{
    struct dtv_property prop = {.cmd=cmd};
    struct dtv_properties request = {.num=1, .props=&prop};
    if (ioctl(fd, FE_GET_PROPERTY, &request) == 0 && prop.u.st.len &&
        prop.u.st.stat[0].scale == FE_SCALE_DECIBEL)
        return prop.u.st.stat[0].svalue / 1000.0;
    return NAN;
}

static int stream(int frontend, int dvr)
{
    unsigned char buf[188 * 512 + 187];
    size_t carry = 0;
    ContinuityContext *continuity = g_new0(ContinuityContext, 1);
    Stats stats = {0};
    gint64 last_report = g_get_monotonic_time();
    guint64 last_bytes = 0;
    gint64 next = 0;
    guint64 bytes = 0, overflows = 0;
    struct pollfd pollfd = {.fd=dvr, .events=POLLIN};
    for (;;) {
        gint64 now = g_get_monotonic_time();
        if (now >= next) {
            fe_status_t state;
            if (ioctl(frontend, FE_READ_STATUS, &state) < 0) { perror("FE_READ_STATUS"); return 1; }
            guint64 bps = now > last_report ? (bytes-last_bytes)*8000000/(now-last_report) : 0;
            last_report = now;
            last_bytes = bytes;
            const char *names[] = {"-", "-", "-", "-"};
            if (state & FE_HAS_LOCK) detected_parameters(frontend, names);
            fprintf(stderr, "[rtl-dvbt] lock=%d cnr_db=%.2f ts_bytes=%" G_GUINT64_FORMAT
                    " dvr_overflows=%" G_GUINT64_FORMAT " bps=%" G_GUINT64_FORMAT " cc=%" G_GUINT64_FORMAT
                    " viterbi=%d fft=%s mod=%s fec=%s gi=%s\n", !!(state & FE_HAS_LOCK),
                    stat_db(frontend, DTV_STAT_CNR), bytes, overflows, bps, (guint64)stats.continuity_errors,
                    !!(state & FE_HAS_VITERBI), names[0], names[1], names[2], names[3]);
            next = now + 500000;
        }
        int ready = poll(&pollfd, 1, (next - now + 999) / 1000);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) { perror("poll DVR"); return 1; }
        if (!ready) continue;
        ssize_t n = read(dvr, buf+carry, 188*512);
        if (n < 0 && errno == EOVERFLOW) { overflows++; continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR) && !(pollfd.revents & (POLLERR|POLLHUP|POLLNVAL))) continue;
        if (n <= 0) { if (n < 0) perror("read DVR"); else fputs("DVR closed\n", stderr); return 1; }
        for (ssize_t pos=0; pos<n;) {
            ssize_t written = write(STDOUT_FILENO, buf+carry+pos, n-pos);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) { perror("write TS"); return 1; }
            pos += written;
        }
        bytes += n;
        size_t used = carry+n, pos = 0;
        while (used-pos >= TS_PACKET_SIZE) {
            TsPacket packet;
            if (buf[pos] != TS_SYNC_BYTE) { pos++; continue; }
            if (ts_packet_parse(buf+pos,&packet))
                continuity_observe(continuity,&packet,&stats,0);
            pos += TS_PACKET_SIZE;
        }
        carry = used-pos;
        memmove(buf,buf+pos,carry);
    }
}

int main(int argc, char **argv)
{
    char *selector = NULL, *options[G_N_ELEMENTS(rtl_dvbt_options)] = {0};
    int frequency = 0, bandwidth = 0;
    gboolean list = FALSE;
    GOptionEntry entries[] = {
        {"device",0,0,G_OPTION_ARG_STRING,&selector,"Frontend selector","ID"},
        {"list-devices",0,0,G_OPTION_ARG_NONE,&list,"List RTL2832 DVB-T frontends",NULL},
        {"freq",0,0,G_OPTION_ARG_INT,&frequency,"RF frequency in Hz","HZ"},
        {"bw",0,0,G_OPTION_ARG_INT,&bandwidth,"Channel width in MHz","MHz"},
        {0},{0},{0},{0},{0}
    };
    unsigned params[G_N_ELEMENTS(values)];
    for (guint i=0; i<G_N_ELEMENTS(values); i++)
        entries[4+i]=(GOptionEntry){rtl_dvbt_options[i].key,0,0,G_OPTION_ARG_STRING,&options[i],rtl_dvbt_options[i].label,"VALUE"};
    GOptionContext *context=g_option_context_new("- RTL2832 DVB-T to MPEG-TS");
    g_option_context_add_main_entries(context,entries,NULL);
    GError *error=NULL;
    if (!g_option_context_parse(context,&argc,&argv,&error)) { g_printerr("%s\n",error->message); return 1; }
    for (guint i=0;i<G_N_ELEMENTS(values);i++) {
        guint j=0;
        while (options[i] && rtl_dvbt_options[i].values[j] && strcmp(options[i],rtl_dvbt_options[i].values[j])) j++;
        if (!rtl_dvbt_options[i].values[j]) { g_printerr("Invalid --%s\n",rtl_dvbt_options[i].key); return 1; }
        params[i]=values[i][j];
    }
    GPtrArray *devices=rtl_dvbt_devices();
    RtlDvbDevice *selected=NULL;
    for (guint i=0;i<devices->len;i++) {
        RtlDvbDevice *dev=devices->pdata[i];
        if (list) g_print("%s  %s\n",dev->selector,dev->name);
        if (selector && *selector ? !strcmp(selector,dev->selector) : devices->len==1) selected=dev;
    }
    if (list) return 0;
    if (!selected) {
        g_printerr("Select an available RTL2832 DVB-T frontend in Input. Check the kernel DVB driver, permissions and other receivers.\n");
        return 1;
    }
    if (frequency<=0 || bandwidth<6 || bandwidth>8) { g_printerr("Set frequency and 6, 7 or 8 MHz bandwidth.\n"); return 1; }
    char path[80];
    snprintf(path,sizeof(path),"/dev/dvb/adapter%d/frontend%d",selected->adapter,selected->frontend);
    int frontend=open(path,O_RDWR|O_CLOEXEC);
    if (frontend<0) { perror(path); return 1; }
    if (tune(frontend,frequency,bandwidth*1000000,params)<0) { perror("Tune DVB-T frontend"); return 1; }
    snprintf(path,sizeof(path),"/dev/dvb/adapter%d/demux0",selected->adapter);
    int demux=open(path,O_RDWR|O_CLOEXEC);
    if (demux<0) { perror(path); return 1; }
    struct dmx_pes_filter_params tap={.pid=0x2000,.input=DMX_IN_FRONTEND,.output=DMX_OUT_TS_TAP,
                                       .pes_type=DMX_PES_OTHER,.flags=DMX_IMMEDIATE_START};
    snprintf(path,sizeof(path),"/dev/dvb/adapter%d/dvr0",selected->adapter);
    int dvr=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if (dvr<0) { perror(path); return 1; }
    if (ioctl(dvr,DMX_SET_BUFFER_SIZE,16*1024*1024)<0) { perror("DVR buffer"); return 1; }
    if (ioctl(demux,DMX_SET_PES_FILTER,&tap)<0) { perror("DVB TS tap"); return 1; }
    return stream(frontend,dvr);
}
