#ifndef AMATV_VSB_H
#define AMATV_VSB_H
#include "../fmatv/analog/atv.h"
IFFilter *amatv_vsb_create(double rate,double bandwidth,double video_limit);
#endif
