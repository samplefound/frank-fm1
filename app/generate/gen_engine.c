/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* Generate's engine, from Generate for MPC 1.1.0 (vst/generate_vst.c). Every function keeps the
 * plugin's name and logic, so the two can be read side by side. What changed is only how the
 * numbers are written, never what they are:
 *
 * - No floating literals. The firmware build passes -cl-single-precision-constant, which makes
 *   every unsuffixed constant such as 0.16 a float. Each is written as a ratio of integers in
 *   double arithmetic instead, which rounds to the same double the literal names.
 * - No libm, since the FM-1's libc has none. gen_noise() reads its 512 values from gen_noise.h,
 *   computed with the plugin's own expression and libm, and lround and ceilf are written out
 *   below for the ranges they see.
 * - The groove name draws its adjective first, then its noun. C leaves the order of the two
 *   draws in the plugin's single snprintf call unspecified; this is the order its shipped armhf
 *   build uses, read from the binary on 2026-10-22.
 * - The take search's kept takes and Density's candidates live in gen_t, off the stack.
 * - The statistics come packed from gen_unpack.h, rebuilt bit for bit in RAM, since the FM-1's
 *   flash has no room for gen_stats.h's floats. GEN_REFERENCE_STATS builds from gen_stats.h
 *   itself; tools/parity/run.sh runs both.
 *
 * Double precision is the plugin's and is kept: on the pi32v2 it runs in software, on the
 * control side only. Copyright (C) 2026 Sample Found: LICENSE.md. */
#include "gen_engine.h"
#include <string.h>
#ifdef GEN_REFERENCE_STATS
#include "gen_stats.h"
#else
#include "gen_unpack.h"
#endif
#include "gen_noise.h"

_Static_assert(sizeof(double) == 8 && __DBL_MANT_DIG__ == 53, "Generate needs IEEE double precision");

/* The four drums the per-drum controls act on, as Generate's pads. Hats is whatever keeps time:
 * both hi-hats, and on a ride groove the ride and the pedal hat with them. Ghosts is the ghost
 * kick and ghost snare. A drum only ever touches the pads the groove's set writes (drum_pads). */
static const int DRUM_PADS[GEN_DRUMS][GEN_DRUM_MAXPADS] = {{4, -1, -1, -1}, {5, -1, -1, -1}, {6, 7, 11, 2}, {0, 8, -1, -1}};
const char *const GEN_DRUM_NAME[GEN_DRUMS] = {"Kick", "Snare", "Hats", "Ghosts"};
#define KICK_PAD 4

/* Take k is the k-th candidate that has hits and differs from the Original and every earlier
 * take; the worst groove and drum of all 400 need 39 candidates to find 20. */
#define TAKE_SEARCH 400

/* Density thins or fills the drum's own pattern rather than rolling it again. */
const char *const GEN_DENS_NAME[GEN_DENSITIES] = {"Sparsest", "Sparser", "Sparse", "As played", "Busy", "Busier", "Busiest"};
static const float DENS_KEEP[GEN_DENSITIES] = {0.25f, 0.5f, 0.75f, 1, 1, 1, 1};   /* share of hits kept */
static const float DENS_ADD[GEN_DENSITIES] = {0, 0, 0, 0, 0.25f, 0.5f, 1};        /* hits added, per hit there */

/* Feel is Generate's five stops, each a percent of the library's natural timing spread. */
const char *const GEN_FEEL_NAME[GEN_FEELS] = {"Mechanical", "Rigid", "Loose", "Sloppy", "Drunk"};
static const int FEEL_AMT[GEN_FEELS] = {0, 22, 50, 80, 125};

/* lround for the non-negative values it sees here (velocities to 127): half away from zero.
 * x - r is exact for any double below 2^31. */
static long round_half_away(double x) {
    long r = (long)x;
    return x - r >= (double)1 / 2 ? r + 1 : r;
}

/* ceilf for Density's small non-negative counts. */
static int ceil_count(float x) {
    int i = (int)x;
    return (float)i < x ? i + 1 : i;
}

static uint32_t rng_next(gen_t *g) {
    uint32_t x = g->rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return g->rng = x;
}
static double rand01(gen_t *g) { return (rng_next(g) >> 8) * ((double)1 / 16777216); }

/* Generate's genNoise: a fixed per-hit jitter, so the same groove keeps the same feel. */
static double gen_noise(int i, int s) {
    double x;
    memcpy(&x, &GEN_NOISE_BITS[i][s], sizeof x);
    return x;
}

static int pad_has_hits(const gen_groove_t *gr, int pad) {
    for (int s = 0; s < GEN_STEPS; s++)
        if (gr->vel[pad][s]) return 1;
    return 0;
}

/* Generate's genPadRow: one pad's row in gr from set S, conditioned on gr's pads flagged in ctx. */
static void gen_pad_row(gen_t *g, gen_groove_t *gr, int idx, const int ctx[16], const genset_t *S) {
    uint8_t row[GEN_STEPS] = {0};
    for (int s = 0; s < GEN_STEPS; s++) {
        double p = S->base[idx][s];
        for (int b = 0; b < 16; b++)
            if (b != idx && ctx[b] && gr->vel[b][s]) p *= S->lift[idx][b];
        if (p < 0) p = 0;
        if (p > 1) p = 1;
        if (rand01(g) < p) {
            double v = S->vel[idx][s] > 0 ? S->vel[idx][s] : (double)7 / 10;
            v += rand01(g) * ((double)16 / 100) - (double)8 / 100;
            if (v < (double)1 / 10) v = (double)1 / 10;
            if (v > 1) v = 1;
            row[s] = (uint8_t)round_half_away(v * 100);
        }
    }
    memcpy(gr->vel[idx], row, sizeof row);
}

/* "%s_%s" of an adjective and a noun, as the plugin's snprintf writes it, truncated the same way. */
static void random_name(gen_t *g, char *out, size_t len) {
    const char *adj = NAME_ADJ[rng_next(g) % NAME_ADJ_N];
    const char *noun = NAME_NOUN[rng_next(g) % NAME_NOUN_N];
    size_t n = 0;
    for (const char *p = adj; *p && n + 1 < len; p++) out[n++] = *p;
    if (n + 1 < len) out[n++] = '_';
    for (const char *p = noun; *p && n + 1 < len; p++) out[n++] = *p;
    out[n] = 0;
}

/* Generate's pickSet: a style evenly, so funk's many performances do not crowd out soul's few,
 * then that style's hats or ride set by how many performances each was measured from. */
static int pick_set(gen_t *g) {
    int st = (int)(rand01(g) * GEN_STYLES_N), total = 0, last = 0;
    if (st >= GEN_STYLES_N) st = GEN_STYLES_N - 1;
    for (int i = 0; i < GEN_SETS_N; i++)
        if (GEN_SETS[i].style == st) total += GEN_SETS[i].n;
    double r = rand01(g) * total;
    for (int i = 0; i < GEN_SETS_N; i++) {
        if (GEN_SETS[i].style != st) continue;
        last = i;
        r -= GEN_SETS[i].n;
        if (r < 0) return i;
    }
    return last;
}

/* Generate's generateGroove: the whole groove from one set, its pads in its order, each seeing
 * the ones already placed. */
static void generate_groove(gen_t *g) {
    const genset_t *S = &GEN_SETS[g->set];
    int ctx[16] = {0};
    for (int b = 0; b < 16; b++) {
        int writes = 0;
        for (int k = 0; k < S->order_n; k++) writes |= S->order[k] == b;
        ctx[b] = !writes && pad_has_hits(&g->groove, b);
    }
    for (int k = 0; k < S->order_n; k++) {
        gen_pad_row(g, &g->groove, S->order[k], ctx, S);
        ctx[S->order[k]] = 1;
    }
    random_name(g, g->groove.name, sizeof g->groove.name);
}

/* Groove number n, always the same beat: the set and the generator both run from a seed derived
 * from n alone. Changing the statistics, the set choice, the generator or this hash renumbers
 * every groove, on the MPC as much as here. */
void gen_load(gen_t *g, int index) {
    uint32_t x = (uint32_t)(index + 1) * 0x9e3779b1u ^ 0x5346476eu;
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    g->rng = x ? x : 1;
    g->set = pick_set(g);
    memset(&g->groove, 0, sizeof g->groove);
    generate_groove(g);
    g->index = index;
    g->play = g->groove;
}

static uint32_t mix32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x ? x : 1;
}

/* The drum's pads that the groove's set writes, in the order it writes them. */
static int drum_pads(const gen_t *g, int drum, int out[GEN_DRUM_MAXPADS]) {
    const genset_t *S = &GEN_SETS[g->set];
    int n = 0;
    for (int k = 0; k < S->order_n; k++)
        for (int j = 0; j < GEN_DRUM_MAXPADS; j++)
            if (DRUM_PADS[drum][j] == S->order[k]) out[n++] = S->order[k];
    return n;
}

/* A take: the drum's pads written again from a seed of groove, drum and take alone, against the
 * groove's original other drums, each pad seeing the ones already rewritten, as Generate does. */
static void write_candidate(gen_t *g, int drum, int seed, uint8_t out[GEN_DRUM_MAXPADS][GEN_STEPS]) {
    gen_groove_t t = g->groove;
    int pads[GEN_DRUM_MAXPADS], np = drum_pads(g, drum, pads), ctx[16];
    for (int k = 0; k < np; k++) memset(t.vel[pads[k]], 0, GEN_STEPS);
    for (int b = 0; b < 16; b++) ctx[b] = pad_has_hits(&t, b);
    g->rng = mix32((uint32_t)(g->index + 1) * 0x9e3779b1u ^ (uint32_t)(drum + 1) * 0x85ebca6bu ^
                   (uint32_t)seed * 0xc2b2ae35u ^ 0x5346476eu);
    memset(out, 0, GEN_DRUM_MAXPADS * GEN_STEPS);
    for (int k = 0; k < np; k++) {
        gen_pad_row(g, &t, pads[k], ctx, &GEN_SETS[g->set]);
        ctx[pads[k]] = 1;
        memcpy(out[k], t.vel[pads[k]], GEN_STEPS);
    }
}

/* Take `take` of a drum: the take-th candidate that has hits and differs from the Original and
 * from every take before it, so every take is audible and new. */
static void apply_take(gen_t *g, int drum, int take) {
    uint8_t orig[GEN_DRUM_MAXPADS][GEN_STEPS] = {{0}}, cand[GEN_DRUM_MAXPADS][GEN_STEPS];
    int pads[GEN_DRUM_MAXPADS], np = drum_pads(g, drum, pads);
    for (int k = 0; k < np; k++) memcpy(orig[k], g->groove.vel[pads[k]], GEN_STEPS);
    int found = 0;
    for (int seed = 1; seed <= TAKE_SEARCH && found < take; seed++) {
        write_candidate(g, drum, seed, cand);
        int any = 0;
        for (int k = 0; k < np; k++) for (int s = 0; s < GEN_STEPS; s++) any |= cand[k][s];
        if (!any || !memcmp(cand, orig, sizeof cand)) continue;
        int dup = 0;
        for (int f = 0; f < found && !dup; f++) dup = !memcmp(cand, g->kept[f], sizeof cand);
        if (dup) continue;
        memcpy(g->kept[found++], cand, sizeof cand);
    }
    if (!found) return;   /* never measured to happen; the Original stays */
    for (int k = 0; k < np; k++) memcpy(g->play.vel[pads[k]], g->kept[found - 1][k], GEN_STEPS);
}

/* Density: thin by dropping the drum's least typical hits first, or fill by adding hits where the
 * library says the drum most often plays, never two of its pads on one step. No randomness, so a
 * zone always gives the same pattern. */
static void apply_density(gen_t *g, int drum, int zone) {
    const genset_t *S = &GEN_SETS[g->set];
    int pads[GEN_DRUM_MAXPADS], np = drum_pads(g, drum, pads), n = 0, hits = 0;
    for (int k = 0; k < np; k++)
        for (int s = 0; s < GEN_STEPS; s++) hits += g->play.vel[pads[k]][s] > 0;
    if (zone < GEN_DENS_PLAYED) {
        int keep = ceil_count(hits * DENS_KEEP[zone]);
        for (int k = 0; k < np; k++) {
            int p = pads[k];
            for (int s = 0; s < GEN_STEPS; s++)
                if (g->play.vel[p][s]) { g->cand[n].pad = p; g->cand[n].step = s; g->cand[n].score = S->base[p][s]; n++; }
        }
        while (n > keep) {   /* drop the weakest, the later step on a tie */
            int w = 0;
            for (int i = 1; i < n; i++)
                if (g->cand[i].score < g->cand[w].score ||
                    (g->cand[i].score == g->cand[w].score && g->cand[i].step > g->cand[w].step)) w = i;
            g->play.vel[g->cand[w].pad][g->cand[w].step] = 0;
            g->cand[w] = g->cand[--n];
        }
    } else if (zone > GEN_DENS_PLAYED) {
        int add = ceil_count((hits > 2 ? hits : 2) * DENS_ADD[zone]);
        for (int s = 0; s < GEN_STEPS; s++) {
            int taken = 0;
            for (int k = 0; k < np; k++) taken |= g->play.vel[pads[k]][s] > 0;
            if (taken) continue;
            for (int k = 0; k < np; k++) {
                int p = pads[k];
                if (S->base[p][s] > 0) { g->cand[n].pad = p; g->cand[n].step = s; g->cand[n].score = S->base[p][s]; n++; }
            }
        }
        for (int a = 0; a < add && n > 0; a++) {   /* the strongest, the earlier step on a tie */
            int w = 0;
            for (int i = 1; i < n; i++)
                if (g->cand[i].score > g->cand[w].score ||
                    (g->cand[i].score == g->cand[w].score && g->cand[i].step < g->cand[w].step)) w = i;
            int p = g->cand[w].pad, s = g->cand[w].step;
            double v = S->vel[p][s] > 0 ? S->vel[p][s] : (double)7 / 10;
            g->play.vel[p][s] = (uint8_t)round_half_away(v * 100);
            for (int i = 0; i < n;)   /* one pad of a drum per step */
                if (g->cand[i].step == s) g->cand[i] = g->cand[--n];
                else i++;
        }
    }
}

void gen_build(gen_t *g, const int take[GEN_DRUMS], const int density[GEN_DRUMS]) {
    g->play = g->groove;
    for (int d = 0; d < GEN_DRUMS; d++)
        if (take[d]) apply_take(g, d, take[d]);
    for (int d = 0; d < GEN_DRUMS; d++)
        if (density[d] != GEN_DENS_PLAYED) apply_density(g, d, density[d]);
}

static uint8_t vel_to_midi(int v) {
    long m = round_half_away(v * (double)127 / 100);
    return (uint8_t)(m < 1 ? 1 : m > 127 ? 127 : m);
}

static int pad_muted(const int mute[GEN_DRUMS], int pad) {
    for (int d = 0; d < GEN_DRUMS; d++)
        if (mute[d]) for (int j = 0; j < GEN_DRUM_MAXPADS; j++) if (DRUM_PADS[d][j] == pad) return 1;
    return 0;
}

/* Generate's activeEvents: Feel moves each hit by its pad's measured timing spread, and by where
 * that pad sits against the kick in its set. The set's whole-band lean against the click is left
 * out, as the page leaves it out. */
int gen_events(const gen_t *g, int feel, const int mute[GEN_DRUMS], gen_event_t out[GEN_MAX_EVENTS]) {
    const genset_t *S = &GEN_SETS[g->set];
    double amt = FEEL_AMT[feel] / (double)100;
    int n = 0;
    for (int pad = 0; pad < GEN_PADS; pad++)
        for (int s = 0; s < GEN_STEPS; s++) {
            if (pad_muted(mute, pad)) break;
            int v = g->play.vel[pad][s];
            if (!v) continue;
            double tick = s * (double)GEN_STEP_TICKS;
            if (amt > 0) {
                tick += gen_noise(pad, s) * S->offstd[pad] * amt + (S->offmean[pad] - S->offmean[KICK_PAD]) * amt;
                if (tick < 0) tick = 0;
            }
            out[n].tick = tick;
            out[n].pad = (uint8_t)pad;
            out[n].vel = vel_to_midi(v);
            n++;
        }
    return n;
}

const char *gen_style(const gen_t *g) { return GEN_STYLE_NAME[GEN_SETS[g->set].style]; }
