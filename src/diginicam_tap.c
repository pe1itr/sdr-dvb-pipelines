#define _POSIX_C_SOURCE 200809L
#include "diginicam_tap.h"
#include "process_control.h"
#include <errno.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

void diginicam_tap_start(DigiNicamTap *tap, const char *settings, double rate, gboolean u8)
{
    if (!settings) return;
    char **fields=g_strsplit(settings,",",-1);
    guint n=g_strv_length(fields);
    if (n!=2 && n!=3) {
        fprintf(stderr,"[diginicam] Expected submode,offset1[,offset2]\n");
        g_strfreev(fields);
        return;
    }
    const char *program=g_getenv("LINRAD_DIGINICAM_PROGRAM");
    char *sibling=NULL;
    if (!program) {
        char *self=g_file_read_link("/proc/self/exe",NULL);
        if (self) {
            char *dir=g_path_get_dirname(self);
#ifdef _WIN32
            sibling=g_build_filename(dir,"linrad_dvb.exe",NULL);
#else
            sibling=g_build_filename(dir,"linrad_dvb",NULL);
#endif
            g_free(dir);
            g_free(self);
        }
        program=sibling;
    }
    char hz[32];
    g_snprintf(hz,sizeof(hz),"%.0f",rate);
    char *argv[]={(char *)program,"--decoder-worker=diginicam",hz,u8 ? "u8" : "s16",
                  fields[0],fields[1],fields[2],NULL};
    GError *error=NULL;
    if (program && g_spawn_async_with_pipes(NULL,argv,NULL,
            G_SPAWN_STDOUT_TO_DEV_NULL|G_SPAWN_DO_NOT_REAP_CHILD,
            NULL,NULL,&tap->pid,&tap->input,NULL,NULL,&error)) {
        /* About half a second at typical rates, with a fixed memory ceiling. */
        size_t bytes=CLAMP(rate*(u8 ? 2 : 4)/2,262144,16777216);
        tap->queue=iq_output_create(tap->input,bytes,1);
        if (tap->queue) fprintf(stderr,"[diginicam] Parallel RX started: %s Hz, %s\n",hz,settings);
        else {
            perror("[diginicam] Parallel IQ queue");
            diginicam_tap_stop(tap,FALSE);
        }
    } else fprintf(stderr,"[diginicam] Cannot start parallel RX: %s\n",error ? error->message : "worker unavailable");
    g_clear_error(&error);
    g_free(sibling);
    g_strfreev(fields);
}

void diginicam_tap_feed(DigiNicamTap *tap, const void *iq, size_t bytes)
{
    if (!tap->queue) return;
    int result=iq_output_push(tap->queue,iq,bytes);
    if (result<0) {
        fprintf(stderr,"[diginicam] Parallel receiver stopped; DVB reception continues\n");
        diginicam_tap_stop(tap,FALSE);
    } else if (result && !tap->reported_drop) {
        fprintf(stderr,"[diginicam] Parallel receiver queue full; dropping digiNICAM IQ\n");
        tap->reported_drop=TRUE;
    }
}

void diginicam_tap_stop(DigiNicamTap *tap, gboolean eof)
{
    if (!tap->pid) return;
    if (tap->queue) {
        IQOutputStats stats;
        gint64 deadline=g_get_monotonic_time()+2*G_USEC_PER_SEC;
        for (;;) {
            iq_output_stats(tap->queue,&stats);
            if (!eof || !stats.queued || iq_output_error(tap->queue) || g_get_monotonic_time()>=deadline) break;
            g_usleep(10000);
        }
        fprintf(stderr,"[diginicam] Parallel IQ: %" G_GUINT64_FORMAT " bytes delivered, %" G_GUINT64_FORMAT " bytes dropped\n",
                (guint64)stats.written,(guint64)(stats.dropped+stats.queued));
        iq_output_destroy(tap->queue);
        tap->queue=NULL;
    }
    close(tap->input);
    if (eof) {
        gint64 deadline=g_get_monotonic_time()+2*G_USEC_PER_SEC;
        while (g_get_monotonic_time()<deadline) {
            if (waitpid(tap->pid,NULL,WNOHANG)==tap->pid) goto done;
            g_usleep(10000);
        }
    }
    process_stop(tap->pid,FALSE,TRUE);
    while (waitpid(tap->pid,NULL,0)==(GPid)-1 && errno==EINTR) {}
done:
    g_spawn_close_pid(tap->pid);
    tap->pid=0;
}
