#include <unistd.h>
#include <cassert>
#include <random>
#include "leansdr/framework.h"
#include "leansdr/generic.h"
#include "leansdr/dsp.h"
#include "leansdr/sdr.h"
#include "leansdr/dvb.h"

int main() {
#ifdef LEANSDR_DVBS_SSE2
    if (!__builtin_cpu_supports("sse2")) return 0;
    using V = leansdr::viterbi_sync;
    V::trellis_46 trellis;
    trellis.init_convolutional(leansdr::polys_fec46);
    V::dvb_dec_46 reference(&trellis);
    V::dvb_dec_46_sse2 candidate(&trellis);
    std::mt19937 rng(31);
    for (unsigned step=0; step<4096; ++step) {
        uint8_t symbol=rng()%64;
        int32_t cost=0;
        if (step>=128) cost=-int32_t(rng()%(step<2048 ? 4 : 65536));
        int32_t q1, q2;
        auto r1=reference.update(symbol,cost,&q1);
        auto r2=candidate.update(symbol,cost,&q2);
        assert(r1==r2 && q1==q2);
        for (int s=0; s<64; ++s) {
            assert((*reference.states)[s].cost==(*candidate.states)[s].cost);
            assert((*reference.states)[s].path.val==(*candidate.states)[s].path.val);
        }
    }
#endif
}
