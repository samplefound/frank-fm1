/* Generate's statistics for the firmware. gen_stats.h's float tables take 21 KB, more than the
 * FM-1's flash has room for, so gen_stats_packed.h holds them as the exact integers they are and
 * gen_sets() rebuilds the floats in RAM on first use, about 21 KB of BSS. Each rebuilt float is
 * the nearest float to its exact decimal, found with integer arithmetic only, which is the float
 * the literal in gen_stats.h names. tools/parity/run.sh compares every field bit for bit and runs
 * every case on both copies. gen_engine.c reads GEN_SETS the same way through either one. */
#pragma once
#include <string.h>
#include "gen_stats_packed.h"

/* The bits of the float nearest to k / den, ties to even, for 0 <= k / den < 2^24. */
static uint32_t gen_unpack_bits(uint32_t k, uint32_t den) {
    if (!k) return 0;
    uint64_t num = k, low = (uint64_t)den << 23;
    int shift = 0;
    while (num < low) { num <<= 1; shift++; }   /* now 2^23 <= num / den < 2^24 */
    uint32_t q = (uint32_t)(num / den), r = (uint32_t)(num % den);
    if (2 * (uint64_t)r > den || (2 * (uint64_t)r == den && (q & 1))) q++;
    if (q >> 24) { q >>= 1; shift--; }
    return (uint32_t)(150 - shift) << 23 | (q & 0x7FFFFF);
}

static float gen_unpack_float(int32_t k, uint32_t den) {
    uint32_t bits = gen_unpack_bits(k < 0 ? (uint32_t)-k : (uint32_t)k, den) | (k < 0 ? 0x80000000u : 0);
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

/* One row of base, vel or lift: a zero where the bitmap's bit is clear, the next value where set. */
static void gen_unpack_row(float *row, int len, const uint8_t *mask, int *bit, const uint16_t **next) {
    for (int i = 0; i < len; i++, (*bit)++)
        row[i] = (mask[*bit >> 3] >> (*bit & 7)) & 1 ? gen_unpack_float(*(*next)++, 10000) : 0;
}

static genset_t gen_sets_ram[GEN_SETS_N];
static int gen_sets_ready;

static const genset_t *gen_sets(void) {
    if (gen_sets_ready) return gen_sets_ram;
    const uint16_t *next = GEN_PACKED_VALUE;
    for (int i = 0; i < GEN_SETS_N; i++) {
        genset_t *S = &gen_sets_ram[i];
        int bit = 0;
        S->id = GEN_PACKED_HEAD[i].id;
        S->style = GEN_PACKED_HEAD[i].style;
        S->n = GEN_PACKED_HEAD[i].n;
        S->order_n = GEN_PACKED_HEAD[i].order_n;
        for (int j = 0; j < 16; j++) S->order[j] = GEN_PACKED_HEAD[i].order[j];
        for (int p = 0; p < 16; p++) gen_unpack_row(S->base[p], 32, GEN_PACKED_NONZERO[i], &bit, &next);
        for (int p = 0; p < 16; p++) gen_unpack_row(S->vel[p], 32, GEN_PACKED_NONZERO[i], &bit, &next);
        for (int p = 0; p < 16; p++) gen_unpack_row(S->lift[p], 16, GEN_PACKED_NONZERO[i], &bit, &next);
        for (int p = 0; p < 16; p++) {
            S->offstd[p] = gen_unpack_float(GEN_PACKED_OFF[i][p], 10);
            S->offmean[p] = gen_unpack_float(GEN_PACKED_OFF[i][16 + p], 10);
        }
    }
    gen_sets_ready = 1;
    return gen_sets_ram;
}
#define GEN_SETS (gen_sets())
