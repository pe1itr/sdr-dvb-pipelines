/* Exercise shared FM-ATV on the video side of the FM discriminator, without SDR hardware. */
#include "../components/fmatv/analog/atv.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static Decoder d;
static float samples[100000]; /* one PAL field at 5 MS/s */

static void field(int onset_us)
{
    for(int i=0;i<100000;++i) {
        int phase=(i-onset_us*5+100000)%100000;
        int broad=onset_us>=0 && phase<800;
        samples[i]=broad ? (phase%160<136 ? -.25f : 0.f)
                         : ((d.tick+i)%320<24 ? -.25f : 0.f);
    }
    decoder_process_video(&d,samples,NULL,100000);
}

int main(void)
{
    decoder_init(&d,5000000,4000000,0,NULL,NULL);
    d.free_sync=d.adaptive_sync=1;
    d.sync_threshold=-.15f;
    unsigned seed=17;
    for(int i=0;i<50;++i) {
        for(int j=0;j<100000;++j) {
            seed=1664525u*seed+1013904223u;
            samples[j]=(seed>>16)/32768.f-1.f;
        }
        decoder_process_video(&d,samples,NULL,100000);
    }
    assert(!d.vsync_updates && !d.hsync_updates);
    for(int i=0;i<12;++i) field(3000);
    assert(d.hsync_updates>=4 && d.vsync_updates>=6);
    assert(d.sync_threshold>-.15f && d.sync_threshold<-.08f);
    unsigned updates=d.vsync_updates, epoch=d.vsync_epoch;
    uint64_t resets=d.sync_evidence.v_timing_resets;
    field(3200); /* single false pulse */
    field(3000);
    field(3000);
    assert(d.vsync_updates==updates+2 && d.vsync_epoch==epoch);
    assert(d.sync_evidence.v_timing_resets==resets);
    field(-1);
    updates=d.vsync_updates;
    for(int i=0;i<10;++i) field(-1);
    assert(d.vsync_updates==updates); /* old evidence cannot maintain lock */
    for(int i=0;i<8;++i) field(7000);
    assert(d.vsync_updates>updates && d.vsync_epoch>epoch);
    assert(fabs(remainder((double)d.vsync_confirmed-35000,100000))<100);
    /* A repeated dark step with no return after 160 us used to win
     * against a real, weaker PAL sync group elsewhere in the field. */
    decoder_init(&d,5000000,4000000,0,NULL,NULL);
    d.free_sync=d.adaptive_sync=1;
    d.sync_threshold=-.15f;
    for(int j=0;j<20;++j) {
        for(int i=0;i<100000;++i) {
            int broad=j>=10 && i>=65000 && i<65800;
            samples[i]=(i>=15000 && i<25000) ? -.32f :
                broad && (i-65000)%160<136 ? -.16f : 0.f;
        }
        decoder_process_video(&d,samples,NULL,100000);
        if(j<10) assert(!d.vsync_updates);
    }
    assert(d.vsync_updates>=6);
    assert(fabs(remainder((double)d.vsync_confirmed-65000,100000))<100);
    puts("shared FM-ATV sync OK");
}
