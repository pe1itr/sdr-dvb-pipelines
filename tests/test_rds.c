// Independent biphase MPX generator; no receiver code is used to encode blocks.
#include "../components/rds/rds.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RdsDecoder *rx;
static uint32_t noise=1;
static unsigned phase,ticks;
static int polarity=1;
static double carrier;
static uint32_t random_bits(void) { noise=noise*1664525u+1013904223u; return noise; }
static void bit(int value) {
    if (value) polarity=-polarity;
    do {
        double sample=.05*polarity*(phase<240000 ? 1 : -1)*sin(carrier);
        sample+=.16*sin(ticks*.062)+.01*((double)random_bits()/2147483648.-1.);
        rds_sample(rx,sample);
        carrier+=6.283185307179586*57003/RDS_MPX_RATE;
        phase+=2375; ticks++;
    } while (phase<480000);
    phase-=480000;
}
static void block(unsigned payload,unsigned offset,unsigned damage) {
    unsigned check=0;
    for (int i=15;i>=0;i--) {
        unsigned feedback=((payload>>i)^(check>>9))&1;
        check=((check<<1)&1023)^(feedback ? 0x1b9 : 0);
    }
    unsigned word=((payload<<10)|(check^offset))^damage;
    for (int i=25;i>=0;i--) bit((word>>i)&1);
}
static void group(unsigned pi,unsigned b,unsigned c,unsigned d) {
    block(pi,0xfc,0); block(b,0x198,0);
    block(c,b&0x800 ? 0x350 : 0x168,0);
    block(d,0x1b4,0);
}
static RdsInfo info(void) { RdsInfo r; rds_snapshot(rx,&r); return r; }

int main(void) {
    rx=rds_create(); assert(rx);
    for (int i=0;i<200;i++) bit(random_bits()>>31);
    // Changing PI on every A and damaged checkwords in C' cannot confirm an ID.
    for (unsigned i=0;i<20;i++) {
        block(0x8000+i,0xfc,0); block(0x0800,0x198,0);
        block(0x8000+i,0x350,4); block(0x4141,0x1b4,0);
    }
    assert(info().pi==0 && info().detected);
    // Two distinct PI observations within one B group suffice.
    block(0x8203,0xfc,0); block(0x0800,0x198,0);
    assert(!info().pi);
    block(0x8203,0x350,0); block(0x4458,0x1b4,0);
    assert(info().pi==0x8203);
    const char ps[]="FM DX 01";
    for (int cycle=0;cycle<3;cycle++)
        for (int a=0;a<4;a++) group(0x8203,a,0,(ps[2*a]<<8)|ps[2*a+1]);
    group(0x8203,0x2001,0x6f0d,0x2020);
    group(0x8203,0x2000,0x4865,0x6c6c);
    group(0x8203,0,0,0x464d);
    RdsInfo r=info();
    assert(r.ps_length==8 && !memcmp(r.ps,ps,8));
    assert(r.rt_length==5 && !memcmp(r.rt,"Hello",5));
    group(0x8203,0x2810,0x8203,0x4232);
    group(0x8203,0x2811,0x8203,0x0d20);
    group(0x8203,0,0,0x464d);
    r=info(); assert(r.rt_length==2 && !memcmp(r.rt,"B2",2));
    group(0xcafe,0,0,0x4141);
    assert(info().pi==0x8203);
    group(0x8203,0,0,0x464d);
    group(0xcafe,0,0,0x4141);
    assert(info().pi==0x8203);
    group(0xcafe,0,0,0x4141);
    r=info(); assert(r.pi==0xcafe && !r.ps_length && !r.rt_length);
    for (unsigned i=0;i<RDS_MPX_RATE;i++) rds_sample(rx,0);
    r=info(); assert(!r.detected && r.pi==0xcafe && r.pi_age_ms>=1000);
    rds_reset(rx); assert(!info().pi);
    for (unsigned i=0;i<10*RDS_MPX_RATE;i++) {
        rds_sample(rx,(int32_t)random_bits()/2147483648.);
        if (i%2400==0) assert(!info().pi);
    }
    rds_destroy(rx);
    puts("RDS PI confirmation, competing PI, PS, RT 2A/2B, fade and noise passed");
}
