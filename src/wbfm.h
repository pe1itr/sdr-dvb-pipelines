#ifndef LINRAD_WBFM_H
#define LINRAD_WBFM_H

#define WBFM_BANDWIDTH 200000
#define WBFM_MIN_FILTER_HZ 50000
#define WBFM_MIN_RATE 240000
#define WBFM_MAX_RATE 61440000
int wbfm_worker(int argc, char **argv);
#endif
