// Original implementation of the IEC 62106 stream-0 modulation and group format.
#include "rds.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { PHASES=8, WIDTH=26, A=0, B, C, D, CP, INVALID };
static const unsigned offsets[]={0x0fc,0x198,0x168,0x1b4,0x350};
typedef struct { float i,q; } Complex;
typedef struct {
    uint32_t word, preceding[WIDTH];
    unsigned cursor,bits;
    Complex last;
} Lane;

struct RdsDecoder {
    float sine[80];
    unsigned carrier, clock, phase;
    Complex low1,low2,bucket,history[PHASES];
    Lane lanes[PHASES];
    int selected;
    unsigned until_block, expected, failures, good, valid;
    uint16_t group[4], candidate, ps_candidate[4];
    unsigned ps_seen, ps_valid, rt_seen, rt_format;
    int rt_complete;
    uint8_t transmitted_rt[64];
    uint64_t samples,last_block,last_pi,last_candidate;
    RdsInfo info;
};

void rds_reset(RdsDecoder *d) {
    memset(d,0,sizeof(*d));
    d->selected=-1;
    for (unsigned i=0;i<80;i++) d->sine[i]=sinf(6.283185307179586*i/80);
}
RdsDecoder *rds_create(void) {
    RdsDecoder *d=malloc(sizeof(*d));
    if (d) rds_reset(d);
    return d;
}
void rds_destroy(RdsDecoder *d) { free(d); }

static unsigned block_type(uint32_t word) {
    uint32_t rem=word;
    for (int bit=25;bit>=10;bit--)
        if (rem & (1u<<bit)) rem^=0x5b9u<<(bit-10);
    for (unsigned k=A;k<=CP;k++) if (rem==offsets[k]) return k;
    return INVALID;
}
static unsigned position(unsigned type) { return type==CP ? C : type; }

static void identify(RdsDecoder *d,uint16_t pi) {
    if (!pi) { d->candidate=0; return; }
    if (pi==d->candidate && d->samples-d->last_candidate<RDS_MPX_RATE/2) {
        if (d->info.pi!=pi) {
            memset(&d->info,0,sizeof(d->info));
            d->ps_seen=d->ps_valid=d->rt_seen=0;
            d->rt_complete=0;
            d->info.pi=pi;
        }
        d->last_pi=d->samples;
    }
    d->candidate=pi;
    d->last_candidate=d->samples;
}

static void programme_service(RdsDecoder *d,unsigned addr,uint16_t pair) {
    unsigned mask=1u<<addr;
    if ((d->ps_seen & mask) && d->ps_candidate[addr]==pair) {
        if ((d->ps_valid & mask) && (d->info.ps[2*addr]!=pair>>8 ||
            d->info.ps[2*addr+1]!=(uint8_t)pair)) {
            memset(d->info.ps,0,sizeof(d->info.ps));
            d->ps_seen=d->ps_valid=0;
        }
        d->info.ps[2*addr]=pair>>8;
        d->info.ps[2*addr+1]=pair;
        d->ps_valid|=mask;
        d->info.ps_length=8;
    }
    d->ps_seen|=mask;
    d->ps_candidate[addr]=pair;
}

static void radiotext(RdsDecoder *d,unsigned header) {
    unsigned format=(header>>4)&1;
    unsigned short_rt=(header>>11)&1;
    format|=short_rt<<1;
    unsigned addr=header&15, size=short_rt ? 2 : 4;
    uint8_t segment[4];
    if (!short_rt && !(d->valid & (1<<C))) return;
    for (unsigned i=0;i<size;i++) {
        unsigned word=d->group[D-(size-1-i)/2];
        segment[i]=i%2 ? word : word>>8;
    }
    if (format!=d->rt_format || ((d->rt_seen & (1u<<addr)) &&
        memcmp(d->transmitted_rt+addr*size,segment,size))) d->rt_seen=0;
    d->rt_format=format;
    d->rt_seen|=1u<<addr;
    memcpy(d->transmitted_rt+addr*size,segment,size);
    unsigned n=0;
    while (n<16*size && (d->rt_seen & (1u<<(n/size))) && d->transmitted_rt[n]!=13) n++;
    memcpy(d->info.rt,d->transmitted_rt,n);
    d->info.rt_length=n;
    d->rt_complete = n==16*size || ((d->rt_seen & (1u<<(n/size))) && d->transmitted_rt[n]==13);
}

static void accept_block(RdsDecoder *d,unsigned type,uint32_t word) {
    unsigned pos=position(type);
    uint16_t data=word>>10;
    if (pos==A) d->valid=0;
    d->valid|=1u<<pos;
    d->group[pos]=data;
    if (d->good<3) d->good++;
    if (d->good>=3) d->last_block=d->samples;
    if (type==A) identify(d,data);
    if (type==CP && (d->valid & (1<<B)) && (d->group[B]&0x800)) {
        if ((d->valid & 1) && d->group[A]!=data) d->valid=0;
        identify(d,data);
    }
    if (pos!=D || (d->valid & 3)!=3 || !d->info.pi || d->group[A]!=d->info.pi) return;
    unsigned header=d->group[B];
    if ((header>>12)==0) programme_service(d,header&3,data);
    if ((header>>12)==2) radiotext(d,header);
}

static void receive_bit(RdsDecoder *d,unsigned phase,unsigned bit) {
    Lane *lane=&d->lanes[phase];
    uint32_t word=lane->word=((lane->word<<1)|bit)&0x3ffffff;
    uint32_t prior=lane->preceding[lane->cursor];
    lane->preceding[lane->cursor]=word;
    lane->cursor=(lane->cursor+1)%WIDTH;
    if (lane->bits<2*WIDTH) { lane->bits++; return; }
    if (d->selected<0) {
        unsigned type=block_type(word);
        if (type==INVALID) return;
        unsigned previous=block_type(prior);
        if (previous==INVALID || position(type)!=(position(previous)+1)%4) return;
        if (previous==B && ((type==CP)!=!!((prior>>10)&0x800))) return;
        d->selected=phase;
        d->valid=d->failures=d->good=0;
        d->candidate=0;
        accept_block(d,previous,prior);
        accept_block(d,type,word);
        d->expected=(position(type)+1)%4;
        d->until_block=WIDTH;
        return;
    }
    if ((unsigned)d->selected!=phase || --d->until_block) return;
    d->until_block=WIDTH;
    unsigned type=block_type(word);
    if (d->expected==A) d->valid=0;
    if (position(type)==d->expected && !(d->expected==C && (d->valid & (1<<B)) &&
        ((type==CP)!=!!(d->group[B]&0x800)))) {
        accept_block(d,type,word);
        d->failures=0;
    } else if (++d->failures>=4) {
        d->selected=-1;
    }
    d->expected=(d->expected+1)%4;
}

void rds_sample(RdsDecoder *d,float m) {
    d->samples++;
    // 57 kHz is exactly 19/80 of the input rate. Complex differential
    // decisions tolerate arbitrary carrier phase, including mono broadcasts.
    unsigned k=d->carrier;
    d->carrier=(k+19)%80;
    const float alpha=.0634f; // two baseband low-pass sections near 2.5 kHz
    d->low1.i+=alpha*(m*d->sine[k]-d->low1.i);
    d->low1.q+=alpha*(m*d->sine[(k+20)%80]-d->low1.q);
    d->low2.i+=alpha*(d->low1.i-d->low2.i);
    d->low2.q+=alpha*(d->low1.q-d->low2.q);
    d->bucket.i+=d->low2.i; d->bucket.q+=d->low2.q;
    d->clock+=9500; // eight timing hypotheses per 1187.5 bit/s
    if (d->clock<RDS_MPX_RATE) return;
    d->clock-=RDS_MPX_RATE;
    unsigned phase=d->phase;
    d->history[phase]=d->bucket;
    d->bucket=(Complex){0};
    Complex symbol={0};
    for (unsigned j=0;j<8;j++) {
        Complex bin=d->history[(phase-j)&7];
        float sign=j<4 ? 1.f : -1.f;
        symbol.i+=sign*bin.i; symbol.q+=sign*bin.q;
    }
    Complex prev=d->lanes[phase].last;
    d->lanes[phase].last=symbol;
    receive_bit(d,phase,symbol.i*prev.i+symbol.q*prev.q<0);
    d->phase=(phase+1)&7;
}
int rds_complete_ps(const RdsDecoder *d) { return d->ps_valid==15; }
int rds_complete_rt(const RdsDecoder *d) { return d->rt_complete; }
void rds_snapshot(const RdsDecoder *d,RdsInfo *info) {
    *info=d->info;
    info->detected=d->last_block && d->samples-d->last_block<RDS_MPX_RATE/2;
    uint64_t age=(d->samples-d->last_pi)/(RDS_MPX_RATE/1000);
    info->pi_age_ms=age>UINT32_MAX ? UINT32_MAX : (uint32_t)age;
}

// Basic G0 codes (IEC 62106-4). Return Unicode scalars for safe plain-text UI.
uint32_t rds_character(uint8_t c) {
    static const uint16_t extended[128]={
        0x00e1,0x00e0,0x00e9,0x00e8,0x00ed,0x00ec,0x00f3,0x00f2,0x00fa,0x00f9,0x00d1,0x00c7,0x015e,0x00df,0x00a1,0x0132,
        0x00e2,0x00e4,0x00ea,0x00eb,0x00ee,0x00ef,0x00f4,0x00f6,0x00fb,0x00fc,0x00f1,0x00e7,0x015f,0x011f,0x0131,0x0133,
        0x00aa,0x03b1,0x00a9,0x2030,0x011e,0x011b,0x0148,0x0151,0x03c0,0x20ac,0x00a3,0x0024,0x2190,0x2191,0x2192,0x2193,
        0x00ba,0x00b9,0x00b2,0x00b3,0x00b1,0x0130,0x0144,0x0171,0x00b5,0x00bf,0x00f7,0x00b0,0x00bc,0x00bd,0x00be,0x00a7,
        0x00c1,0x00c0,0x00c9,0x00c8,0x00cd,0x00cc,0x00d3,0x00d2,0x00da,0x00d9,0x0158,0x010c,0x0160,0x017d,0x0110,0x0141,
        0x00c2,0x00c4,0x00ca,0x00cb,0x00ce,0x00cf,0x00d4,0x00d6,0x00db,0x00dc,0x0159,0x010d,0x0161,0x017e,0x0111,0x0142,
        0x00c3,0x00c5,0x00c6,0x0152,0x0177,0x00dd,0x00d5,0x00d8,0x00de,0x014a,0x0154,0x0106,0x015a,0x0179,0x0166,0x00f0,
        0x00e3,0x00e5,0x00e6,0x0153,0x0175,0x00fd,0x00f5,0x00f8,0x00fe,0x014b,0x0155,0x0107,0x015b,0x017a,0x0167,0xfffd,
    };
    if (c>=128) return extended[c-128];
    switch (c) {
    case 0: return 0xb7;
    case 10: return ' ';
    case 0x24: return 0xa4;
    case 0x5e: return 0x2015;
    case 0x60: return 0x2016;
    case 0x7e: return 0xaf;
    case 0x7f: return 0x20;
    default: return c>=32 ? c : 0xfffd;
    }
}
