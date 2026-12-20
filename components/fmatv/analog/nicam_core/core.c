#include "core.h"
static _Thread_local NicamCoreIO *core_io;
/* Keep the proven decoder in its own translation unit and namespace. */
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#define main nicam_original_main
#include "nicam_cli.c"
#undef main
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
/* The FM-ATV channel filter and fractional resampler attenuate the
 * edges of the NICAM band. Fold a symmetric [-.25, 1.5, -.25] correction
 * into the RRC taps once. Repeat the end taps to preserve DC gain,
 * symmetry and group delay without extending the streaming filter. */
static void compensate_fmatv_passband(MatchedFilter *mf)
{
    double left=mf->taps[0];
    for(size_t k=0;k<mf->taps_len;k++) {
        double centre=mf->taps[k];
        double right=k+1<mf->taps_len ? mf->taps[k+1] : centre;
        mf->taps[k]=centre+0.25*(2*centre-left-right);
        left=centre;
    }
}

static int run_core(NicamCoreIO *io,int fmatv)
{
    core_io=io;
    char *args[]={"nicam", "--iq-format", "s16", "--adaptive-fixed", "--matched-filter"};
    /* Live playback inserts silence for damaged frames; never build up a
     * deferred interpolation backlog after an extended fade. */
    Config cfg;
    if(parse_args(5,args,&cfg)) return -1;
    cfg.conceal_mode=2;
    /* The 6.552 MHz FM-ATV path receives both 1.0 and 0.4 RRC shaping.
     * Use a compromise matched filter and track the translated subcarrier
     * with narrower loops. Keep direct NICAM reception independent. */
    if(fmatv) {
        cfg.matched_rolloff=0.7;
        cfg.adaptive_costas_alpha=0.02;
        cfg.adaptive_gain_mu=0.015;
    } else {
        cfg.adaptive_costas_alpha=0.04;
        cfg.adaptive_gain_mu=0.05;
    }
    init_scramble();
    FrontendFilter frontend;
    MatchedFilter matched;
    if(init_frontend_filter(&frontend,&cfg)) return -1;
    if(init_matched_filter(&matched,&cfg)) { free_frontend_filter(&frontend); return -1; }
    if(fmatv) compensate_fmatv_passband(&matched);
    int result=run_adaptive_quality(&cfg,&frontend,&matched);
    free_frontend_filter(&frontend); free_matched_filter(&matched);
    core_io=NULL;
    return result;
}

int nicam_core_run(NicamCoreIO *io) { return run_core(io,0); }
int nicam_core_run_fmatv(NicamCoreIO *io) { return run_core(io,1); }
