#ifndef LIGHT_STACK_H
#define LIGHT_STACK_H
#include "atv.h"
#include "../fmatv.h"
#define LIGHT_STACK_ADAPTIVE 15
typedef struct {
    uint32_t history[FMATV_STACK_MAX][WIDTH*HEIGHT];
    uint16_t sum[WIDTH*HEIGHT][3];
    uint32_t luma_square[WIDTH*HEIGHT];
    uint16_t luma_sum[WIDTH*HEIGHT];
    float mean[WIDTH*HEIGHT], variance[WIDTH*HEIGHT], difference[WIDTH*HEIGHT];
    uint8_t motion_hold[HEIGHT/8][WIDTH/8];
    unsigned count,next,depth;
} LightStack;
/* Reset counters only; stale pixels are never included after a reset. */
void light_stack_reset(LightStack *s, unsigned depth);
/* From 15 fields, use local motion and noise estimates on the rolling average. */
void light_stack_add(LightStack *s,const uint32_t *pixels,uint32_t *output);
#endif
