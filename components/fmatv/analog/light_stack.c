#include "light_stack.h"
#include <string.h>

void light_stack_reset(LightStack *s, unsigned depth)
{
    s->count=s->next=0;
    memset(s->motion_hold,0,sizeof(s->motion_hold));
    s->depth=depth>=1 && depth<=FMATV_STACK_MAX ? depth : FMATV_STACK_DEFAULT;
}
static unsigned luma(uint32_t rgb)
{
    return (77*((rgb>>16)&255)+150*((rgb>>8)&255)+29*(rgb&255)+128)>>8;
}

static unsigned channel(float value)
{
    return value<=0 ? 0 : value>=255 ? 255 : (unsigned)(value+.5f);
}

/* Luminance variance across the stack, in squared 8-bit levels. */
#define RELIABLE_VARIANCE 1500.f

static float spatial_correction(const LightStack *s, int i, float inv)
{
    /* The original stack is the reference. Never use corrected values
     * as evidence for another pixel, or borrow from the opposite edge. */
    float sum=0,weights=0;
    for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
        int j=i+dy*WIDTH+dx;
        if(s->variance[j]>RELIABLE_VARIANCE || 2*s->variance[j]>s->variance[i]) continue;
        float delta=s->mean[j]-s->mean[i];
        float uncertainty=16+(s->variance[i]+s->variance[j])*inv;
        if(delta*delta>4*uncertainty) continue;
        float ratio=delta*delta/uncertainty;
        float w=1.f/((16+s->variance[j]*inv)*(1+.25f*ratio*ratio)*(1+dx*dx+dy*dy));
        sum+=delta*w;
        weights+=w;
    }
    return sum/(weights+1.f/(16+s->variance[i]*inv));
}

/* Compare the latest two fields against the full stack. For stationary
 * independent noise the expected squared difference is variance*(1/2-1/N).
 * Require excess energy over a neighbourhood, not just one noisy pixel. */
static void adaptive_output(LightStack *s, uint32_t *output)
{
    const uint32_t *current=s->history[s->next];
    const uint32_t *prev=s->history[(s->next+s->depth-1)%s->depth];
    float inv=1.f/s->count;
    _Static_assert(WIDTH%8==0 && HEIGHT%8==0,"whole motion blocks");
    float activity[HEIGHT/8][WIDTH/8];
    for(int by=0;by<HEIGHT;by+=8) for(int bx=0;bx<WIDTH;bx+=8) {
        float total=0,columns[8]={0},block_noise=0;
        for(int y=by;y<by+8;++y) {
            float energy=0,noise=0;
            for(int x=bx;x<bx+8;++x) {
                int j=y*WIDTH+x;
                energy+=s->difference[j]*s->difference[j];
                noise+=s->variance[j];
                columns[x-bx]+=s->difference[j];
            }
            block_noise+=noise;
            float ratio=energy/(8*64+noise*(.5f-inv));
            total+=ratio>4 ? 4 : ratio;
        }
        float motion=(total/8-2.0f)/1.2f;
        /* Moving lettering often affects only a few columns. Its changes
         * are coherent down the column, unlike isolated horizontal streaks. */
        float coherent=0;
        for(int k=0;k<8;++k) coherent+=columns[k]*columns[k];
        float vertical=coherent/(64*64+block_noise*(.5f-inv));
        if(vertical>6) motion+=(vertical-6)*.25f;
        activity[by/8][bx/8]=motion<0 ? 0 : motion>1 ? 1 : motion;
    }
    for(int by=0;by<HEIGHT;by+=8) for(int bx=0;bx<WIDTH;bx+=8) {
        /* Isolated activity is likely noise. Look for nearby movement
         * before replacing the long average with the latest two fields. */
        int r=by/8,c=bx/8;
        float here=activity[r][c],nearby=0;
        for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
            if((!dx && !dy) || r+dy<0 || r+dy>=HEIGHT/8 || c+dx<0 || c+dx>=WIDTH/8) continue;
            nearby+=activity[r+dy][c+dx];
        }
        float motion=here*(nearby>.8f ? 1.f : .2f+nearby);
        if(nearby>3) motion+=(1-motion)*((nearby-3)*.2f);
        /* Keep old positions out of the picture until the moving object
         * has left the stack, including the trailing edge. */
        if(here>.9f && nearby>2.8f) s->motion_hold[r][c]=s->depth;
        if(s->motion_hold[r][c]) {
            --s->motion_hold[r][c];
            motion=1;
        }
        for(int y=by;y<by+8;++y) for(int x=bx;x<bx+8;++x) {
            int i=y*WIDTH+x;
            /* Even in a moving block, reliable pixels stay bit-exact. */
            if(s->variance[i]<=RELIABLE_VARIANCE) continue;
            float correction=0;
            if(motion<1 && x>0 && x<WIDTH-1 && y>0 && y<HEIGHT-1)
                correction=spatial_correction(s,i,inv);
            if(!motion && !correction) continue;
            uint32_t rgb=0xff000000u;
            for(int b=0;b<=16;b+=8) {
                float recent=.5f*(((current[i]>>b)&255)+((prev[i]>>b)&255));
                float base=((output[i]>>b)&255)+correction;
                rgb|=channel(base+motion*(recent-base))<<b;
            }
            output[i]=rgb;
        }
    }
}

void light_stack_add(LightStack *s,const uint32_t *pixels,uint32_t *output)
{
    if(!s->depth) light_stack_reset(s,FMATV_STACK_DEFAULT);
    if(s->depth==1) {
        memcpy(output,pixels,WIDTH*HEIGHT*sizeof(*pixels));
        s->count=1;
        return;
    }
    int first=s->count==0,full=s->count==s->depth;
    if(!full) ++s->count;
    unsigned count=s->count;
    if(s->depth>=LIGHT_STACK_ADAPTIVE) {
        const uint32_t *prev=s->history[(s->next+s->depth-1)%s->depth];
        float inv=1.f/count;
        for(size_t j=0;j<WIDTH*HEIGHT;++j) {
            unsigned v=luma(pixels[j]), old=full ? luma(s->history[s->next][j]) : 0;
            s->luma_sum[j]=(first ? 0 : s->luma_sum[j])+v-old;
            s->luma_square[j]=(first ? 0 : s->luma_square[j])+v*v-old*old;
            if(count<LIGHT_STACK_ADAPTIVE) continue;
            unsigned sum=s->luma_sum[j];
            s->mean[j]=sum*inv;
            s->variance[j]=(count*s->luma_square[j]-sum*sum)/(float)(count*(count-1));
            s->difference[j]=.5f*(v+luma(prev[j]))-s->mean[j];
        }
    }
    for(size_t j=0;j<WIDTH*HEIGHT;++j) {
        uint32_t old=full?s->history[s->next][j]:0,new=pixels[j];
        s->history[s->next][j]=new;
        unsigned red=(first?0:s->sum[j][0])+((new>>16)&255)-((old>>16)&255);
        unsigned green=(first?0:s->sum[j][1])+((new>>8)&255)-((old>>8)&255);
        unsigned blue=(first?0:s->sum[j][2])+(new&255)-(old&255);
        s->sum[j][0]=red; s->sum[j][1]=green; s->sum[j][2]=blue;
        output[j]=0xff000000u|((red+count/2)/count<<16)|
            ((green+count/2)/count<<8)|((blue+count/2)/count);
    }
    if(count>=LIGHT_STACK_ADAPTIVE) adaptive_output(s,output);
    s->next=(s->next+1)%s->depth;
}
