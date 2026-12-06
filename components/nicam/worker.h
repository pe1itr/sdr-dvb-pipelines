#ifndef NICAM_WORKER_H
#define NICAM_WORKER_H
enum { NICAM_BANDWIDTH = 510000, NICAM_MIN_RATE = 600000, NICAM_MAX_RATE = 64000000 };
int nicam_worker(int argc, char **argv);
#endif
