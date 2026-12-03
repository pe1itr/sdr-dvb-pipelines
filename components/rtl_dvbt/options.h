#ifndef RTL_DVBT_OPTIONS_H
#define RTL_DVBT_OPTIONS_H
/* The option order also indexes the Linux DVB property values in receiver.c. */
static const struct {
    const char *key, *label;
    const char *values[8];
} rtl_dvbt_options[] = {
    {"tm", "FFT", {"auto", "2k", "8k"}},
    {"mod", "Modulation", {"auto", "qpsk", "qam16", "qam64"}},
    {"code-rate", "Code rate", {"auto", "1/2", "2/3", "3/4", "5/6", "7/8"}},
    {"guard", "Guard interval", {"auto", "1/4", "1/8", "1/16", "1/32"}}
};
#endif
