/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* Punch-in effects, 1.1 beta 1. Settled 2026-10-27 by Worn PK, by ear, in the audition that
 * tools/punchin builds: fourteen effects on the keys Generate leaves free,
 * #2 to #15 on keys 13 to 26 (F#4 to G5), and #1, key 10 (D#4), a hold key that latches them so
 * they stack. They work on every screen, and the only thing they show is each active effect's key
 * lit. tools/punchin/dsp.js and hold.js are the prototypes this ports; tools/punchfx holds it to
 * them on the Mac.
 *
 * Four kinds, by where they run:
 *   loop      Loop 1/8 and Tape stop play back audio from one 48 KB buffer, in the audio interrupt;
 *             the newest one held plays, and each starts on the next 16th
 *   tone      Low-pass, High-pass, Bitcrush, Cassette, Phaser, Echo and Delay shape the mix as it
 *             passes, in the audio interrupt, and stack; Echo and Delay share one line, so the one
 *             pressed last holds it
 *   spin      Spin stutters each 8th's start and turns the mix around the listener, last in the
 *             audio interrupt (1.3 beta 4, on #5)
 *   groove    Roll and Fill change Generate's hits (app/generate/gen_play.c), so they reach MIDI
 *             out; Pitch down and up step the kit's own tune a semitone at a time
 * In 1.3 beta 4 (Worn PK, 2026-11-01, after the audition) Spin took #5 from Loop 1/16; in beta 5
 * Delay took #2 (Worn PK, 2026-11-02), and K3 and K4 set every effect while it's held.
 * The audio interrupt's part runs from RAM and calls nothing in flash: integer arithmetic only, no
 * division, every table in RAM. The control task works out anything that needs more and hands it
 * over each pass. */
#ifndef PUNCH_H
#define PUNCH_H
#include "fm1.h"

enum { PUNCH_HOLD_KEY = 10, PUNCH_FIRST_KEY = 13 };
/* The effects in key order: effect e sits on key PUNCH_FIRST_KEY + e and is #(e + 2). */
enum { PUNCH_DELAY, PUNCH_LOOP8, PUNCH_ROLL, PUNCH_SPIN, PUNCH_LP, PUNCH_ECHO, PUNCH_FILL, PUNCH_HP,
       PUNCH_CASSETTE, PUNCH_CRUSH, PUNCH_PHASER, PUNCH_TAPE, PUNCH_PDOWN, PUNCH_PUP, PUNCH_COUNT };
#define PUNCH_KEYS ((1U << PUNCH_HOLD_KEY) | (((1U << PUNCH_COUNT) - 1U) << PUNCH_FIRST_KEY))
/* The effects this build plays, a bit each. 1.1 beta 2 played Bitcrush alone, with the hold key
 * (Worn PK, 2026-10-30): beta 1 hung at boot, and its 136 KB of effect buffers are the lead, so the
 * buffers and code of every effect left out are left out of the build too. Beta 2 booted, and beta 3
 * adds the nine that need little or no RAM (Worn PK, 2026-10-30): Half-time, Roll, Fill, Low-pass,
 * High-pass, Phaser, Cassette with its 4 KB line, and Pitch down and up. Loop 1/8, Loop 1/16, Tape
 * stop and Echo held 128 KB at 16 bits; at 8 bits (Worn PK, 2026-11-01) they come back one step at a
 * time: Echo's 16 KB line in 1.3 beta 1, Loop 1/16 on a 24 KB buffer in beta 2, then Loop 1/8 and
 * Tape stop growing that buffer to 48 KB in beta 3, so every effect is in. Beta 4's Spin adds a 4 KB
 * buffer of its own; beta 5's Delay shares Echo's line. A build that leaves one out leaves its key doing nothing. tools/punchfx builds
 * every effect to hold them to the audition. */
#ifndef PUNCH_ENABLED
#define PUNCH_ENABLED ((1U << PUNCH_COUNT) - 1U)
#endif
#ifdef FM1_HOST_TEST
/* The 8-bit codec of the echo and the loops, for tools/punchfx: a Q23 sample to its code, and a code
 * back to Q23. */
uint8_t punch_to8(int32_t x);
int32_t punch_from8(uint32_t code);
/* Spin's stutter alone, on a state of its own, for tools/punchfx: one Q23 frame in, out; start begins
 * an 8th's catch, slice is a 1/64 in frames. */
int32_t punch_spin_repeat(int32_t x, unsigned start, uint32_t slice);
/* Tape Delay's saturation, x - x^3 / 3 up to full scale and 2/3 past it, for tools/punchfx. */
int32_t punch_soft_clip(int32_t x);
#endif

/* Control task. Boot: nothing on, nothing latched, every effect key's light off, every wet amount at
 * its default. */
void punch_reset(void);
/* The keys this pass: down are newly pressed and not blocked, up are newly let go; bits as
 * fm1_controls.keys has them. Only PUNCH_KEYS count. */
void punch_keys(uint32_t down, uint32_t up);
/* Every pass, after the keys: hands the audio interrupt its work, steps the pitch keys' tune, tells
 * the player its groove effects and lights the keys. Returns 1 when a pitch key went down with no
 * kit playing, for the notice line. */
unsigned punch_poll(uint32_t now);
/* Before anything that keeps or replaces the kit's values (SAVE, a kit switch, a kit reset): the
 * tune back to where the pitch keys found it, so nothing keeps a shifted tune. A pitch key still
 * active carries on from the values the kit then holds. */
void punch_pitch_neutral(void);
/* After a project arrives over USB (an import or a slot load): the tune the pitch keys kept belongs
 * to the project that left, so it's dropped unedited, and a pitch key still active starts again from
 * the new project's tune. */
void punch_pitch_forget(void);
/* Moves on every Tune edit the pitch keys make, so the KIT screen knows to read the tune again. */
uint32_t punch_tune_moves(void);
/* The effects on, held or latched, a bit each. */
uint32_t punch_active(void);

/* K3 and K4 while an effect's key is down (Worn PK, 2026-11-01: "make K4 the wet and K3 options for all
 * FX"; tools/punchin/dsp.js's PUNCH_K3 and PUNCH_K4 are the audition he settled them in, 2026-11-02).
 * Each effect keeps a K3 choice, an index into its options, and a K4 amount, in its own units:
 *   percent, 0 to 100 in steps of 5, for the tone and loop effects' wet and Roll's level; Echo's and
 *     Delay's is how much of the mix feeds their repeats, and Cassette's how deep it goes, as in 1.1
 *     beta 4; 100% is how each sounded before, and Bitcrush starts at 75%;
 *   for Fill, how busy: Generate's density index, 4 (Busy) to 6 (Busiest);
 *   for Pitch down and up, how far, 1 to 12 semitones;
 *   for Tape stop, none: it always plays at 100% (Worn PK, 2026-11-02), and K4 only says so.
 * The options, in order (the first is the default unless named):
 *   Delay       Tape, Dub, Ping-pong, Lo-fi, taken at the press (see punch.c's line)
 *   Loop 1/8    1/8, 1/16, 1/4, taken at the press
 *   Roll        Snare 16ths, Speeding up, Kick 16ths, Flam (gen_play.h's GEN_ROLL_*)
 *   Spin        a turn once a 1/4, 8th, 16th (the default), 32nd, 64th
 *   Low-pass and High-pass  Soft, Peaky, Screaming: Q 1.2, 3 and 8
 *   Echo        Dotted 1/8, 1/8, 1/4, taken at the press
 *   Fill        every drum, all but the hats, the hats alone; then Strip, Drop, Cut, Half-time, Repeat 1/4 and 1/8
 *               (gen_play.h's GEN_SHAPE_*), which go by their own names and have no amount
 *   Cassette    Tape, Seasick, Flutter
 *   Bitcrush    Light, Medium (the default), Heavy
 *   Phaser      once a bar, a beat, 2 bars
 *   Tape stop   1 bar, 2 bars (the default), taken at the press
 *   Pitch down and up  over 1 bar, 2 bars (the default), 4 bars
 * Generate's record keeps them through SAVE (screen.c). */
struct punch_knobs { uint8_t k3[PUNCH_COUNT], k4[PUNCH_COUNT]; };
extern const struct punch_knobs PUNCH_KNOBS_DEFAULT;
void punch_knobs_get(struct punch_knobs *k);
void punch_knobs_put(const struct punch_knobs *k);         /* each out of its range takes its default */
unsigned punch_knobs_valid(const struct punch_knobs *k);   /* 1 when every one is in its range */
/* The six wet amounts 1.1 beta 4 to 1.3 beta 4 kept, in their order, as effects: Bitcrush, Cassette,
 * Low-pass, High-pass, Phaser, Echo. The record keeps them where that firmware reads them. */
enum { PUNCH_WETS = 6 };
extern const uint8_t PUNCH_WET_EFFECT[PUNCH_WETS];
/* K3's or K4's detents turned this pass, and the line the notice shows for them, 22 characters at
 * most. While an effect's key is down they go to the one whose key was pressed last, and the caller
 * gives the knob nothing else: returns 1 then, 0 when no effect key is down. K3 steps the choice,
 * stopping at either end ("DELAY DUB", "LOW-PASS SCREAMING"); K4 the amount ("SPIN 80%", "FILL BUSIER",
 * "PITCH UP 7 ST", and "TAPE STOP ALWAYS 100%"). A latched effect's key held while either turns stays
 * latched when it's let go. */
unsigned punch_k3_turn(int detents, char notice[32]);
unsigned punch_k4_turn(int detents, char notice[32]);

/* Audio interrupt, once per block, before the master gain: the instrument's Q23 stereo block in
 * place. */
FM1_AUDIO_CODE void punch_audio(int32_t *output);
#endif
