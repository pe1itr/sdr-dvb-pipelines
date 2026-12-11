#include <unistd.h>
#include <cassert>
#include <random>
#include "leansdr/framework.h"
#include "leansdr/generic.h"
#include "leansdr/dsp.h"
#include "leansdr/sdr.h"
#include "leansdr/dvb.h"

#ifdef LEANSDR_DVBS_SSE2
template<class Trellis, class Scalar, class Candidate, unsigned Labels>
void compare(const uint16_t *polys) {
    Trellis trellis;
    trellis.init_convolutional(polys);
    Scalar reference(&trellis);
    Candidate candidate(&trellis);
    std::mt19937 rng(31);
    for (unsigned step=0; step<4096; ++step) {
        uint8_t symbol=rng()%Labels;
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
}
#endif

int main() {
#ifdef LEANSDR_DVBS_SSE2
    using V = leansdr::viterbi_sync;
    if (__builtin_cpu_supports("sse2"))
        compare<V::trellis_46,V::dvb_dec_46,V::dvb_dec_46_sse2,64>(leansdr::polys_fec46);
    if (__builtin_cpu_supports("sse2")) {
        compare<V::trellis_12,V::dvb_dec_12,V::half_rate_sse2,4>(leansdr::polys_fec12);
        compare<V::trellis_34,V::dvb_dec_34,V::high_rate_sse2<V::dvb_dec_34,8,16>,16>(leansdr::polys_fec34);
        compare<V::trellis_56,V::dvb_dec_56,V::high_rate_sse2<V::dvb_dec_56,32,64>,64>(leansdr::polys_fec56);
        compare<V::trellis_78,V::dvb_dec_78,V::high_rate_sse2<V::dvb_dec_78,64,256>,256>(leansdr::polys_fec78);
    }
    if (__builtin_cpu_supports("avx2")) {
        compare<V::trellis_12,V::dvb_dec_12,V::half_rate_avx2,4>(leansdr::polys_fec12);
        compare<V::trellis_34,V::dvb_dec_34,V::high_rate_avx2<V::dvb_dec_34,8,16>,16>(leansdr::polys_fec34);
        compare<V::trellis_56,V::dvb_dec_56,V::high_rate_avx2<V::dvb_dec_56,32,64>,64>(leansdr::polys_fec56);
        compare<V::trellis_78,V::dvb_dec_78,V::high_rate_avx2<V::dvb_dec_78,64,256>,256>(leansdr::polys_fec78);
    }
#endif
}
