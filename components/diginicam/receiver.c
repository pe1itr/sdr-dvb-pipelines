#include "internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SPS 4
#define PHASES 64
#define CLOCK_BLOCK 512
static double norm2(float complex x) { return crealf(x) * crealf(x) + cimagf(x) * cimagf(x); }
static int clamp(int x, int max) { return x < 0 ? 0 : x > max ? max : x; }

// Sample a matched filter on a four-samples-per-symbol grid. Polyphase
// taps allow arbitrary input rates without a separate IQ resampling pass.
static bool filter(const float complex *iq, int count, float complex *z, int nz, double step,
                   bool dx) {
    double sps = step * SPS;
    int radius = (int)ceil((dx ? 5 : 8) * sps), len = radius * 2 + 1;
    float *bank = malloc((size_t)PHASES * len * sizeof(float));
    if (!bank)
        return false;
    for (int p = 0; p < PHASES; p++)
        for (int j = -radius; j <= radius; j++) {
            double t = (j - p / (double)PHASES) / sps, cutoff = fmin(.88, sps * .48);
            bank[p * len + j + radius] =
                dx ? (fabs(t) < 1e-10 ? 2 * cutoff : sin(2 * PI * cutoff * t) / (PI * t)) *
                         (.54 + .46 * cos(PI * j / radius))
                   : pzn_rrc(t);
        }
    for (int i = 0; i < nz; i++) {
        double pos = i * step;
        int offset = (int)pos, p = (int)((pos - offset) * PHASES);
        const float *tap = bank + p * len;
        int start = offset - radius;
        float complex acc = 0;
        for (int j = start < 0 ? -start : 0; j < len && start + j < count; j++)
            acc += iq[start + j] * tap[j];
        z[i] = acc;
    }
    free(bank);
    return true;
}
static float complex fourth(float complex x) {
    x *= x;
    return x * x;
}
static void mer_finish(PznMer *mer, double power) {
    double error = mer->error_sum / PZN_MER_SYMBOLS;
    double db = NAN;
    if (power > 0)
        db = error == 0 ? INFINITY : 10 * log10(power / error);
    *mer = (PznMer){.db = db};
}

void pzn_mer_dx(PznMer *mer, double level, int symbol) {
    double ideal = 2 * symbol - 3;
    double error = level - ideal;
    mer->dx_power_sum += ideal * ideal;
    mer->error_sum += error * error;
    if (++mer->count == PZN_MER_SYMBOLS)
        mer_finish(mer, mer->dx_power_sum / PZN_MER_SYMBOLS);
}

/* Combine the two absolute axis values with the previous symbols using
 * the pooled-variance update. error_sum is the sum of squared axis errors
 * about the common mean, including the difference between I and Q. */
void pzn_mer_qpsk(PznMer *mer, float complex point) {
    double i = fabs(crealf(point)), q = fabs(cimagf(point));
    double mean = (i + q) / 2;
    double delta = mean - mer->amplitude;
    mer->amplitude += delta / ++mer->count;
    mer->error_sum += (i - q) * (i - q) / 2 + 2 * delta * (mean - mer->amplitude);
    if (mer->count == PZN_MER_SYMBOLS)
        mer_finish(mer, 2 * mer->amplitude * mer->amplitude);
}

static void qpsk_decisions(float complex *s, int n, uint8_t *symbols, PznConstellation *plot,
                           PznMer *mer, int skip) {
    // Fourth power removes the data modulation. Estimate frequency first,
    // then track the residual phase in a moving window.
    double complex delta = 0;
    for (int i = 1; i < n; i++) {
        float complex v = s[i] * conjf(s[i - 1]);
        if (cabsf(v) > 0)
            delta += fourth(v / cabsf(v));
    }
    double freq = carg(delta) / 4;
    float complex rot = 1, advance = cos(freq) - I * sin(freq);
    for (int i = 0; i < n; i++) {
        if (i % 256 == 0)
            rot = cos(i * freq) - I * sin(i * freq);
        s[i] *= rot;
        rot *= advance;
    }
    double complex sum = 0;
    for (int i = 0; i < 30 && i < n; i++)
        sum += fourth(s[i]);
    double last = 0, phase = 0, power = 0;
    int stride = n / PZN_PLOT_POINTS;
    int next = stride / 2;
    unsigned count = 0;
    for (int i = 0; i < n; i++) {
        if (i + 30 < n)
            sum += fourth(s[i + 30]);
        if (i > 30)
            sum -= fourth(s[i - 31]);
        double a = carg(sum);
        phase += remainder(a - last, 2 * PI) / 4;
        last = a;
        /* Diagonal QPSK reference, retaining amplitude and residual phase error. */
        double angle = PI / 4 - phase;
        float complex point = s[i] * (cos(angle) + I * sin(angle));
        if (i >= skip)
            pzn_mer_qpsk(mer, point);
        symbols[i] = (int)lrint((cargf(s[i]) - phase) * 2 / PI) & 3;
        if (plot && i == next && count < PZN_PLOT_POINTS) {
            plot->iq[2*count] = crealf(point);
            plot->iq[2*count+1] = cimagf(point);
            power += norm2(point);
            count++;
            next += stride;
        }
    }
    if (plot && power > 0) {
        float gain = sqrt(count / power);
        for (unsigned i = 0; i < 2*count; i++) plot->iq[i] *= gain;
        plot->count = count;
    }
}
// Fit DC, main-symbol gain and the interference from both neighbors.
static bool solve(double a[4][5], double *x) {
    for (int i = 0; i < 4; i++) {
        int pivot = i;
        for (int j = i + 1; j < 4; j++)
            if (fabs(a[j][i]) > fabs(a[pivot][i]))
                pivot = j;
        if (fabs(a[pivot][i]) < 1e-10)
            return false;
        for (int k = i; k < 5; k++) {
            double v = a[i][k];
            a[i][k] = a[pivot][k];
            a[pivot][k] = v;
        }
        double scale = a[i][i];
        for (int k = i; k < 5; k++)
            a[i][k] /= scale;
        for (int j = 0; j < 4; j++)
            if (j != i) {
                double factor = a[j][i];
                for (int k = i; k < 5; k++)
                    a[j][k] -= factor * a[i][k];
            }
    }
    for (int i = 0; i < 4; i++)
        x[i] = a[i][4];
    return true;
}
static void dx_decisions(const float complex *s, int n, uint8_t *symbols, float *levels,
                         PznMer *mer, int skip) {
    double dc = 0;
    for (int i = 0; i < n; i++)
        dc += crealf(s[i]);
    double fit[] = {dc / n, 0, PI / (3 * SPS), 0};
    for (int pass = 0; pass < 5; pass++) {
        int before = 0;
        for (int i = 0; i < n; i++) {
            int after = pass && i + 1 < n ? 2 * symbols[i + 1] - 3 : 0;
            double level = (crealf(s[i]) - fit[0] - fit[1] * before - fit[3] * after) / fit[2];
            levels[i] = level;
            before = pass ? 2 * symbols[i] - 3 : 0;
            symbols[i] = clamp(lrint((level + 3) / 2), 3);
        }
        if (pass == 4)
            break;
        double a[4][5] = {0};
        for (int i = 1; i < n - 1; i += 3) {
            double row[] = {1, 2 * symbols[i - 1] - 3, 2 * symbols[i] - 3, 2 * symbols[i + 1] - 3,
                            crealf(s[i])};
            for (int j = 0; j < 4; j++)
                for (int k = 0; k < 5; k++)
                    a[j][k] += row[j] * row[k];
        }
        if (!solve(a, fit) || fabs(fit[2]) < 1e-8)
            break;
    }
    for (int i = skip; i < n; i++)
        pzn_mer_dx(mer, levels[i], symbols[i]);
}
static bool decisions(const float complex *iq, int samples, int rate, const PznMode *m,
                      uint8_t *symbols, int n, float *levels, PznConstellation *plot, PznMer *mer, int skip) {
    int nz = n * SPS;
    float complex *grid = calloc(nz, sizeof(*grid)), *s = malloc(n * sizeof(*s));
    int blocks = (n + CLOCK_BLOCK - 1) / CLOCK_BLOCK;
    double *clock = malloc(blocks * sizeof(*clock));
    bool ok = grid && s && clock &&
              filter(iq, samples, grid, nz, rate / (500. * m->symbols * SPS), m->dx);
    if (!ok)
        goto done;
    if (m->dx) {
        for (int i = 0; i < nz - 1; i++)
            grid[i] = cargf(grid[i + 1] * conjf(grid[i]));
        grid[nz - 1] = grid[nz - 2];
        // Smooth discriminator noise before timing recovery.
        float prev = crealf(grid[0]);
        for (int i = 0; i < nz - 1; i++) {
            float cur = crealf(grid[i]);
            grid[i] = .20f * prev + .60f * cur + .20f * crealf(grid[i + 1]);
            prev = cur;
        }
    }
    for (int b = 0; b < blocks; b++) {
        double energy[SPS] = {0};
        for (int i = b * CLOCK_BLOCK * SPS; i < nz && i < (b + 1) * CLOCK_BLOCK * SPS; i++) {
            float complex v = grid[i];
            if (m->dx && i)
                v -= grid[i - 1];
            energy[i % SPS] += norm2(v);
        }
        double phase = atan2(energy[1] - energy[3], energy[0] - energy[2]) * SPS / (2 * PI);
        if (m->dx)
            phase += SPS * .5;
        clock[b] = b ? clock[b - 1] + remainder(phase - clock[b - 1], SPS) : remainder(phase, SPS);
    }
    for (int i = 0; i < n; i++) {
        double f = fmax(0, fmin(blocks - 1, (i + .5) / CLOCK_BLOCK - .5));
        int b = (int)f;
        double p = clock[b] + (b + 1 < blocks ? (f - b) * (clock[b + 1] - clock[b]) : 0);
        double t = fmax(0, fmin(nz - 1, i * SPS + p));
        int j = (int)t;
        s[i] = grid[j] + (t - j) * (grid[clamp(j + 1, nz - 1)] - grid[j]);
    }
    if (m->dx)
        dx_decisions(s, n, symbols, levels, mer, skip);
    else
        qpsk_decisions(s, n, symbols, plot, mer, skip);
done:
    free(clock);
    free(s);
    free(grid);
    return ok;
}
static int align(uint8_t *symbols, int n, const PznMode *m, float *levels) {
    static const int q[] = {0, 2, 3, 1}, d[] = {3, 2, 0, 1};
    int best = 2, start = -1;
    uint8_t best_map[4] = {0};
    for (int v = 0; v < (m->dx ? 2 : 8); v++) {
        uint8_t map[4];
        int counts[PZN_MAX_SYMBOLS] = {0};
        for (int j = 0; j < 4; j++)
            map[j] = m->dx ? d[v ? 3 - j : j] : q[((v >= 4 ? -j : j) + v + 4) % 4];
        uint32_t shift = 0;
        for (int i = 0; i < n; i++) {
            shift = (shift << 2) | map[symbols[i]];
            if (i >= 15 && shift == pzn_sync_word) {
                int offset = (i - 15) % m->symbols;
                if (++counts[offset] > best) {
                    best = counts[offset];
                    start = offset;
                    memcpy(best_map, map, 4);
                }
            }
        }
    }
    if (start >= 0)
        for (int i = 0; i < n; i++) {
            symbols[i] = best_map[symbols[i]];
            if (m->dx && best_map[0] != d[0])
                levels[i] = -levels[i];
        }
    return start;
}

static void receiver_reset(PznReceiver *rx) {
    PznReceiver clean = {.metadata=rx->metadata, .metadata_context=rx->metadata_context};
    if (rx->lock && rx->metadata) rx->metadata(rx->metadata_context, 0, NULL, 0);
    *rx = clean;
}

/* Strip the start and discriminator bits, then consume 13 bits MSB first.
 * A zero CRC residual validates the complete packet including its two CRC bytes. */
static void info_word(PznReceiver *rx, unsigned word) {
    if (word & 0x8000) {
        rx->assembling = true;
        rx->packet_bits = 0;
    }
    unsigned data = (word & 15) | ((word >> 1) & 0x7f0) | ((word >> 2) & 0x1800);
    for (int bit=12; bit>=0 && rx->assembling; --bit) {
        unsigned pos=rx->packet_bits++;
        uint8_t *byte=&rx->packet[pos/8];
        if (!(pos%8)) *byte=0;
        *byte |= ((data >> bit) & 1) << (7-pos%8);
        if (rx->packet_bits<32 || rx->packet_bits!=8u*(4u+rx->packet[1])) continue;
        rx->assembling=false;
        uint16_t crc=0xffff;
        for (unsigned i=0; i<rx->packet_bits/8; ++i) {
            crc ^= rx->packet[i]<<8;
            for (int k=0; k<8; ++k)
                crc=(crc<<1) ^ ((crc & 0x8000) ? 0x1021 : 0);
        }
        unsigned type=rx->packet[0];
        if (!crc && type>=1 && type<=4 && rx->metadata)
            rx->metadata(rx->metadata_context,type,rx->packet+2,rx->packet[1]);
    }
}

/* A PS word carries one indexed character of the eight-byte station name. */
static void station_id_feed(PznReceiver *rx, unsigned word) {
    unsigned position = word >> 13;
    unsigned ch = (word >> 5) & 255;
    unsigned mask = 1u << position;
    if (ch < 32 || ch > 126) {
        rx->id_positions = 0;
        return;
    }
    if ((rx->id_positions & mask) && rx->station_id[position] != (char)ch) {
        if (rx->metadata) rx->metadata(rx->metadata_context,0,NULL,0);
        rx->assembling=false;
        rx->id_positions = 0;
    }
    unsigned old=rx->id_positions;
    rx->station_id[position] = (char)ch;
    rx->id_positions |= mask;
    if (old!=255 && rx->id_positions==255 && rx->metadata)
        rx->metadata(rx->metadata_context,5,(const uint8_t *)rx->station_id,8);
}

int pzn_receive_s16_window(PznReceiver *rx, const PznMode *selected, const int16_t *raw, int samples,
                       int rate, int overlap, bool final, uint8_t *pcm, PznWindowInfo *info, PznConstellation *plot) {
    if (plot) plot->count = 0;
    *info = (PznWindowInfo){.mer_db = NAN};
    if (!rx || !raw || !pcm || rate < 600000 || rate % 500 || samples < 6 * (rate / 500) ||
        samples > 72 * (rate / 500) || overlap < 0 || overlap > samples / (rate / 500))
        return -1;
    float complex *iq = malloc((size_t)samples * sizeof(*iq));
    uint8_t *symbols = malloc((size_t)((long long)samples * PZN_MAX_SYMBOLS / (rate / 500)) + 1);
    float *levels = NULL;
    int (*forward)[64] = NULL;
    PznSoftSymbol points[PZN_MAX_SYMBOLS];
    int written = 0;
    PznMer synced_mer = {.db = NAN};
    if (!iq || !symbols) {
        written = -1;
        goto done;
    }
    double re = 0, im = 0;
    for (int i = 0; i < samples; i++) {
        re += raw[2 * i];
        im += raw[2 * i + 1];
    }
    re /= samples;
    im /= samples;
    for (int i = 0; i < samples; i++)
        iq[i] = ((raw[2 * i] - re) + I * (raw[2 * i + 1] - im)) / 256.;
    for (int attempt = -1; attempt < 7; attempt++) {
        const PznMode *m = attempt < 0 ? rx->lock : &pzn_modes[attempt];
        if (!m || (selected && m != selected) || (attempt >= 0 && m == rx->lock))
            continue;
        int n = (long long)samples * m->symbols / (rate / 500);
        if (plot) plot->count = 0;
        if (m->dx && !levels)
            levels = malloc((size_t)((long long)samples * PZN_MAX_SYMBOLS / (rate / 500)) * sizeof(*levels));
        PznMer mer = rx->mer_mode == m ? rx->mer : (PznMer){.db = NAN};
        if ((m->dx && !levels) || !decisions(iq, samples, rate, m, symbols, n, levels, plot, &mer, overlap * m->symbols)) {
            written = -1;
            goto done;
        }
        int start = align(symbols, n, m, levels);
        if (start < 0)
            continue;
        info->sync = m;
        synced_mer = mer;
        info->mer_db = mer.db;
        int frames = (n - start) / m->symbols;
        uint8_t frame[PZN_MAX_FRAME_BYTES];
        PznCoefficients decoded;
        bool valid = false;
        for (int i = frames / 2; i < frames && i < frames / 2 + 4; i++) {
            int offset = start + i * m->symbols;
            pzn_channel_decode_metrics(m, symbols + offset, m->dx ? levels + offset + 16 : NULL, frame, NULL, NULL);
            if ((frame[0] & 15) == m->header && pzn_decode_audio(m, frame, decoded)) {
                valid = true;
                break;
            }
        }
        if (!valid)
            continue;
        int first = overlap > 2 ? overlap - 2 : 0;
        if (overlap && rx->lock == m) {
            for (int i = 0; i < frames && i < overlap + 2; i++) {
                int offset = start + i * m->symbols;
                pzn_channel_decode_metrics(m, symbols + offset, m->dx ? levels + offset + 16 : NULL, frame, NULL, NULL);
                if ((frame[0] >> 4) == ((rx->previous + 1) & 15)) {
                    first = i;
                    break;
                }
            }
        }
        if (rx->lock != m)
            receiver_reset(rx);
        rx->lock = m;
        /* Sample one emitted frame per display update. Only this frame needs
         * the extra backward pass for the MSB/LSB reliability measurements. */
        int display_frame = first + (frames - !final - first) / 2;
        if (plot && m->dx) {
            forward = malloc((m->bitrate * 4 + 46) / 2 * sizeof(*forward));
            if (!forward) { written = -1; goto done; }
        }
        for (int i = first; i < frames - !final; i++) {
            int offset = start + i * m->symbols;
            bool report = forward && i == display_frame;
            pzn_channel_decode_metrics(m, symbols + offset, m->dx ? levels + offset + 16 : NULL,
                                       frame, report ? points : NULL, forward);
            if (report) {
                unsigned payload = (m->bitrate * 4 + 40) * 3 / 4;
                for (unsigned j = 0; j < PZN_PLOT_POINTS; j++) {
                    unsigned k = j * payload / PZN_PLOT_POINTS;
                    plot->iq[2*j] = points[k].msb;
                    plot->iq[2*j+1] = points[k].lsb;
                }
                plot->count = PZN_PLOT_POINTS;
            }
            if (pzn_decode_audio(m, frame, decoded)) {
                memcpy(rx->last, decoded, sizeof(decoded));
                info->good++;
                info->sequence = frame[0] >> 4;
                info->header_data = frame[1] * 256u + frame[2];
                if (info->sequence!=(unsigned)((rx->previous+1)&15)) rx->assembling=false;
                if ((info->header_data & 0x1010)==0x1010) info_word(rx,info->header_data);
                else if (!(info->header_data & 0x10)) station_id_feed(rx,info->header_data);
            } else {
                rx->assembling=false;
                info->bad++;
                for (int h = 0; h < 2; h++)
                    for (int c = 0; c < 2; c++)
                        for (int k = 0; k < 32; k++)
                            rx->last[h][c][k] *= .5;
            }
            pzn_synthesize(rx->last, rx->tail, pcm + written);
            written += 256;
            rx->previous = frame[0] >> 4;
        }
        goto done;
    }
    receiver_reset(rx);
    if (plot) plot->count = 0;
done:
    rx->mer_mode = info->sync;
    rx->mer = synced_mer;
    free(forward);
    free(levels);
    free(iq);
    free(symbols);
    return written;
}
