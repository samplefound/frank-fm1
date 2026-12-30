/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* Generate, Sample Found's groove engine, for the FM-1.
 *
 * Lifted from Generate for MPC 1.1.0 (vst/generate_vst.c, now Frank for MPC) so that a groove
 * number plays the same beat here as on the MPC: the same statistics (gen_stats.h, copied from
 * that repo unchanged), the same seeds and generator, the same takes, densities and Feel.
 * tools/parity/run.sh checks it against the plugin's own source for every groove, take and
 * density. What changed is only how the numbers are written; see gen_engine.c.
 *
 * Control side only: nothing here is safe to call from the audio interrupt. A groove change runs
 * the take search, which writes up to TAKE_SEARCH candidates in software double precision.
 *
 * Copyright (C) 2026 Sample Found. This copy is under the GPL with M-VAVE's linking exception, as
 * the rest of this firmware is: LICENSE.md. The statistics are measured from Google's Groove MIDI
 * Dataset (CC BY 4.0) and a notebook of written drum patterns: THIRD_PARTY.md. */
#ifndef GEN_ENGINE_H
#define GEN_ENGINE_H
#include <stdint.h>

enum {
    GEN_PADS = 16,              /* Generate's fixed pad layout */
    GEN_STEPS = 32,             /* two bars of 16ths */
    GEN_STEP_TICKS = 240,
    GEN_TICKS_PER_QUARTER = 960,
    GEN_GROOVES = 100,          /* never shrink: a groove number is what a project saves */
    GEN_DRUMS = 4,              /* Kick, Snare, Hats, Ghosts: what Take, Density and Mute act on */
    GEN_DRUM_MAXPADS = 4,
    GEN_TAKES = 21,             /* 0 is the groove's own part */
    GEN_DENSITIES = 7,
    GEN_DENS_PLAYED = 3,        /* "As played" */
    GEN_FEELS = 5,
    GEN_MAX_EVENTS = GEN_PADS * GEN_STEPS
};

typedef struct { uint8_t vel[GEN_PADS][GEN_STEPS]; char name[32]; } gen_groove_t;   /* vel 0 = rest, else 1..100 */

/* One hit: ticks from the loop start with Feel applied, Generate's pad, MIDI velocity 1..127. */
typedef struct { double tick; uint8_t pad, vel; } gen_event_t;

typedef struct {
    gen_groove_t groove;        /* groove number `index` as Generate writes it */
    gen_groove_t play;          /* after the takes and densities: what plays */
    int index, set;             /* set: the GEN_SETS entry the groove came from */
    uint32_t rng;
    /* scratch for the take search and Density, kept off the control task's stack */
    uint8_t kept[GEN_TAKES][GEN_DRUM_MAXPADS][GEN_STEPS];
    struct { int pad, step; float score; } cand[GEN_DRUM_MAXPADS * GEN_STEPS];
} gen_t;

extern const char *const GEN_DRUM_NAME[GEN_DRUMS];
extern const char *const GEN_FEEL_NAME[GEN_FEELS];
extern const char *const GEN_DENS_NAME[GEN_DENSITIES];

/* Groove n (0..GEN_GROOVES-1), always the same beat. Leaves play as the groove itself. */
void gen_load(gen_t *g, int groove);
/* What plays: the groove, each drum's take (0..GEN_TAKES-1), then each drum's density
 * (0..GEN_DENSITIES-1). */
void gen_build(gen_t *g, const int take[GEN_DRUMS], const int density[GEN_DRUMS]);
/* play's hits with Feel stop `feel` (0..GEN_FEELS-1) applied and muted drums left out, pad by
 * pad, each pad in step order. Returns how many were written to out. */
int gen_events(const gen_t *g, int feel, const int mute[GEN_DRUMS], gen_event_t out[GEN_MAX_EVENTS]);
/* The style the groove's set was measured from: funk, hiphop, soul or notebook. */
const char *gen_style(const gen_t *g);
#endif
