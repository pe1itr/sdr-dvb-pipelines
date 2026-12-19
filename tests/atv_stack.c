#include "../components/fmatv/analog/light_stack.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint32_t input[WIDTH*HEIGHT], output[WIDTH*HEIGHT];

static void moving_bar(LightStack *s, unsigned depth)
{
    light_stack_reset(s,depth);
    for(unsigned t=0;t<depth+10;++t) {
        int left=64+4*t;
        for(int y=0;y<HEIGHT;++y) for(int x=0;x<WIDTH;++x) {
            input[y*WIDTH+x]=(x>=left && x<left+32 && y>=64 && y<128)
                ? 0xffeeeeeeu : 0xff101010u;
        }
        light_stack_add(s,input,output);
        if(t+1<depth) continue;
        int i=96*WIDTH+left;
        /* Four pixels per field. After two fields the leading edge
         * should be bright and the trailing edge should have cleared. */
        assert((output[i+25]&255)>210);
        assert((output[i-7]&255)<45);
        assert(output[i+60]==0xff101010u);
    }
}

static void confidence(LightStack *s)
{
    const int centre=100*WIDTH+100;
    for(int test=0;test<4;++test) {
        light_stack_reset(s,15);
        for(int t=0;t<15;++t) {
            /* The last pair cancels, keeping the patch stationary except
             * in test 3 where surrounding pixels move together. */
            int sign=t==0 ? 0 : (t%2 ? 1 : -1);
            int neighbour=100;
            if(test==1) neighbour+=35*sign; /* too close in variance */
            if(test==2) neighbour=240; /* opposite side of an edge */
            if(test==3) neighbour=t<13 ? 20 : 235;
            for(int j=0;j<WIDTH*HEIGHT;++j)
                input[j]=0xff000000u+neighbour*0x010101u;
            int pixel=test==3 ? (t<13 ? 80 : 110) : 110+45*sign;
            input[centre]=0xff000000u+pixel*0x010101u;
            light_stack_add(s,input,output);
        }
        if(test==0) {
            assert((output[centre]&255)<110 && (output[centre]&255)>=100);
            assert(output[centre+1]==0xff646464u);
        } else if(test==3) {
            assert(output[centre]==0xff545454u); /* exact mean 84 */
            assert(output[centre+1]==0xffebebebu);
        } else assert(output[centre]==0xff6e6e6eu);
    }
}

int main(void)
{
    LightStack *s=calloc(1,sizeof *s);
    assert(s);
    for(unsigned depth=1;depth<=FMATV_STACK_MAX;++depth) {
        light_stack_reset(s,depth);
        for(unsigned i=0;i<depth+3;++i) {
            unsigned n=i<depth?i+1:depth;
            uint32_t colour=0xff0000ffu | (i*7<<16) | ((255-i*5)<<8);
            input[0]=input[WIDTH*HEIGHT-1]=colour;
            light_stack_add(s,input,output);
            assert(s->count==n);
            unsigned sum=n*(2*i+1-n)/2;
            uint32_t expected=0xff0000ffu | ((7*sum+n/2)/n<<16) | ((255*n-5*sum+n/2)/n<<8);
            assert(output[0]==expected && output[WIDTH*HEIGHT-1]==expected);
        }
    }
    light_stack_reset(s,0);
    assert(s->depth==6 && !s->count);
    confidence(s);
    moving_bar(s,15);
    moving_bar(s,30);
    free(s);
    puts("ATV rolling average, 1 to 30 fields OK");
}
