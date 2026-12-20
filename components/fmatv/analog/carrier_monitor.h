#ifndef FMATV_CARRIER_MONITOR_H
#define FMATV_CARRIER_MONITOR_H
#include "sound.h"
typedef struct CarrierMonitor CarrierMonitor;
CarrierMonitor *carrier_monitor_create(double rate, int stereo, int source, SoundOutput output, void *opaque);
void carrier_monitor_feed(void *monitor, const float *samples, size_t count);
unsigned carrier_monitor_detected(CarrierMonitor *monitor);
int carrier_monitor_frames(CarrierMonitor *monitor,unsigned *good,unsigned *bad);
void carrier_monitor_destroy(CarrierMonitor *monitor);
#endif
