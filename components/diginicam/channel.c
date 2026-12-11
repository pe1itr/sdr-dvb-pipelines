#include "internal.h"
#include <string.h>
#include <math.h>
#include <limits.h>
#include <stdlib.h>

const PznMode pzn_modes[] = {
    {"pzn-80-qpsk", 80, 193, 12, 291, false},  {"pzn-80-dx", 80, 193, 12, 291, true},
    {"pzn-112-qpsk", 112, 161, 0, 387, false}, {"pzn-112-dx", 112, 161, 0, 387, true},
    {"pzn-192-qpsk", 192, 25, 8, 627, false},  {"pzn-192-dx", 192, 25, 8, 627, true},
    {"pzn-256-qpsk", 256, 713, 4, 819, false}};
const uint32_t pzn_sync_word = 0x24f94ac7;
#define MAX_BITS (PZN_MAX_FRAME_BYTES * 8)
static int parity(int x) { return __builtin_parity((unsigned)x); }
static int triple(int edge) {
    return 4 * parity((edge >> 1) & 0117) + 2 * parity((edge >> 1) & 0155) + parity(edge & 0117);
}
static void scramble(uint8_t *bits, int n) {
    int reg = 511;
    for (int i = 0; i < n; i++) {
        int next = ((reg >> 8) ^ (reg >> 3)) & 1;
        reg = ((reg << 1) | next) & 511;
        bits[i] ^= next;
    }
}
void pzn_channel_encode(const PznMode *m, const uint8_t *frame, uint8_t *symbols) {
    int n = m->bitrate * 4 + 40;
    uint8_t bits[MAX_BITS + 6] = {0};
    for (int i = 0; i < n; i++)
        bits[i * m->stride % n] = (frame[i / 8] >> (7 - i % 8)) & 1;
    scramble(bits, n);
    for (int i = 0; i < 16; i++)
        symbols[i] = (pzn_sync_word >> (30 - 2 * i)) & 3;
    int state = 0, pos = 32;
    memset(symbols + 16, 0, m->symbols - 16);
    for (int i = 0; i < n + 6; i += 2) {
        int edge = state * 4 + 2 * bits[i] + bits[i + 1];
        int code = triple(edge);
        state = edge & 63;
        for (int j = 2; j >= 0; j--, pos++)
            symbols[pos / 2] |= ((code >> j) & 1) << (1 - pos % 2);
    }
}
// Signed max-log bit costs, in units of 1/32 squared level spacing units.
// Dibits 11, 10, 00, 01 correspond to levels -3, -1, +1, +3.
static int dx_bit_cost(float level, int lsb) {
    float x = fmaxf(-8, fminf(8, level));
    float a = fabsf(x);
    float difference = lsb ? 4 * (a - 2) : -x * 4 - copysignf(4 * fmaxf(0, a - 2), x);
    return (int)lrintf(32 * difference);
}
static void branch_costs(int cost[8], int t, uint8_t hard, const float *levels) {
    int weight[3];
    for (int j = 0; j < 3; j++) {
        int b = 3 * t + j;
        weight[j] = levels ? dx_bit_cost(levels[b / 2], b % 2) : ((hard >> (2 - j)) & 1) * 2 - 1;
    }
    for (int c = 0; c < 8; c++) {
        cost[c] = 0;
        for (int j = 0; j < 3; j++)
            if (((c >> (2 - j)) & 1) != (weight[j] > 0))
                cost[c] += abs(weight[j]);
    }
}
#define UNREACHABLE (INT_MAX / 4)
static void viterbi(const uint8_t *codes, int steps, uint8_t *bits, const float *levels,
                    PznSoftSymbol *points, int (*forward)[64]) {
    uint8_t prev[(MAX_BITS + 6) / 2][64];
    int metric[64] = {0}, next[64], table[256];
    for (int s = 1; s < 64; s++)
        metric[s] = UNREACHABLE;
    for (int e = 0; e < 256; e++)
        table[e] = triple(e);
    for (int t = 0; t < steps; t++) {
        int branch[8];
        branch_costs(branch, t, codes[t], levels);
        if (points)
            memcpy(forward[t], metric, sizeof(metric));
        for (int s = 0; s < 64; s++) {
            int best = INT_MAX;
            for (int e = s; e < 256; e += 64) {
                int cost = metric[e >> 2] + branch[table[e]];
                if (cost < best) {
                    best = cost;
                    prev[t][s] = e >> 2;
                }
            }
            next[s] = best;
        }
        memcpy(metric, next, sizeof(metric));
    }
    int s = 0;
    for (int t = steps - 1; t >= 0; t--) {
        bits[2 * t] = s >> 1 & 1;
        bits[2 * t + 1] = s & 1;
        s = prev[t][s];
    }
    if (!points)
        return;
    // Backward costs start in the required all-zero terminal state. Combine
    // both directions at each edge to compare complete paths for each coded bit.
    for (int k = 0; k < 64; k++)
        metric[k] = k ? UNREACHABLE : 0;
    for (int t = steps - 1; t >= 0; t--) {
        int branch[8], best[8];
        branch_costs(branch, t, codes[t], levels);
        for (int c = 0; c < 8; c++)
            best[c] = INT_MAX;
        for (int k = 0; k < 64; k++) {
            next[k] = INT_MAX;
            for (int e = 4 * k; e < 4 * k + 4; e++) {
                int c = table[e], suffix = branch[c] + metric[e & 63];
                if (suffix < next[k])
                    next[k] = suffix;
                int total = forward[t][k] + suffix;
                if (total < best[c])
                    best[c] = total;
            }
        }
        memcpy(metric, next, sizeof(metric));
        if (t >= steps - 3)
            continue;
        for (int j = 0; j < 3; j++) {
            int minima[2] = {INT_MAX, INT_MAX};
            for (int c = 0; c < 8; c++) {
                int bit = (c >> (2 - j)) & 1;
                if (best[c] < minima[bit])
                    minima[bit] = best[c];
            }
            int b = 3 * t + j;
            float value = (minima[0] - minima[1]) / 32.f;
            if (b % 2)
                points[b / 2].lsb = value;
            else
                points[b / 2].msb = value;
        }
    }
}
void pzn_channel_decode_metrics(const PznMode *m, const uint8_t *symbols, const float *levels,
                                uint8_t *frame, PznSoftSymbol *points, int (*forward)[64]) {
    int n = m->bitrate * 4 + 40, steps = (n + 6) / 2, state = 0;
    uint8_t bits[MAX_BITS + 6], codes[(MAX_BITS + 6) / 2] = {0};
    bool clean = true;
    for (int t = 0; t < steps; t++) {
        int code = 0;
        for (int j = 0; j < 3; j++) {
            int b = 3 * t + j;
            code = code * 2 + ((symbols[16 + b / 2] >> (1 - b % 2)) & 1);
        }
        codes[t] = code;
        // A0 and A1 uniquely determine the inputs given a clean prefix.
        int first = (code >> 2) ^ parity((state << 1) & 0117);
        int half = state * 2 + first;
        int second = (code & 1) ^ parity((half << 1) & 0117);
        int edge = half * 2 + second;
        if (triple(edge) != code)
            clean = false;
        bits[2 * t] = first;
        bits[2 * t + 1] = second;
        state = edge & 63;
    }
    if (!clean || state || points)
        viterbi(codes, steps, bits, levels, points, forward);
    scramble(bits, n);
    memset(frame, 0, (unsigned)n / 8);
    for (int i = 0; i < n; i++)
        frame[i / 8] |= bits[i * m->stride % n] << (7 - i % 8);
}

void pzn_channel_decode(const PznMode *m, const uint8_t *symbols, uint8_t *frame) {
    pzn_channel_decode_metrics(m, symbols, NULL, frame, NULL, NULL);
}
