#ifndef LINRAD_RDS_H
#define LINRAD_RDS_H
#include <stdint.h>

// Classical RDS on the FM multiplex. Feed real discriminator samples at 240 kHz.
// Text is the received G0 byte sequence; missing PS characters are zero.
enum { RDS_MPX_RATE = 240000 };
typedef struct {
    uint16_t pi;
    uint8_t detected, ps_length, rt_length;
    uint8_t ps[8], rt[64];
    uint32_t pi_age_ms;
} RdsInfo;
typedef struct RdsDecoder RdsDecoder;
RdsDecoder *rds_create(void);
void rds_reset(RdsDecoder *d);
void rds_destroy(RdsDecoder *d);
void rds_sample(RdsDecoder *d, float multiplex);
uint32_t rds_character(uint8_t byte);
int rds_complete_ps(const RdsDecoder *d);
int rds_complete_rt(const RdsDecoder *d);
void rds_snapshot(const RdsDecoder *d, RdsInfo *info);
#endif
