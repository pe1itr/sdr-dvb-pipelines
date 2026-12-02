#ifndef LINRAD_AMATV_H
#define LINRAD_AMATV_H
enum { AM_ENVELOPE, AM_SYNCHRONOUS, AM_HYBRID };
extern const char *const amatv_detector_ids[3];
int amatv_worker(int argc,char **argv);
unsigned amatv_detectors(double rate,double bandwidth,int sound_hz);
#endif
