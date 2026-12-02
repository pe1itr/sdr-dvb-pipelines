#ifndef AMATV_SECAM_H
#define AMATV_SECAM_H
#include <stdint.h>
typedef struct Secam Secam;
Secam *secam_create(double rate);
void secam_sample(void *context,float sample,uint64_t tick,uint64_t line,int have_line);
uint32_t secam_pixel(void *context,unsigned x);
uint64_t secam_last_ident(const Secam *s);
#endif
