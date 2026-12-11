#ifndef NICAM_WORKER_H
#define NICAM_WORKER_H
enum { NICAM_BANDWIDTH = 510000, NICAM_MIN_RATE = 600000, NICAM_MAX_RATE = 64000000 };
enum { PZN_MODES = 8 };
extern const char *const pzn_labels[PZN_MODES];
int nicam_worker(int argc, char **argv);
#endif
