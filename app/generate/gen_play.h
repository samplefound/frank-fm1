/* Generate playing live on the FM-1, since beta 3.
 *
 * Generate owns the project: Worn PK's kit on four sampler tracks, kick, snare, hats and extra,
 * and the 808 on the last track, where M-VAVE's default project and betas 1-2 had it, on MIDI
 * channel 10 (app/screen.c sets them up and keeps their own steps empty). Generate sends its hits
 * into those tracks the way the keys do, each at its own velocity and time, locked to the 808
 * track's transport. The kit plays when it is chosen and the sample bank is ready with at least
 * one sample in it, and the 808 otherwise. Control task only: gen_play_poll() runs from
 * groove_screen_control as often as it is called.
 *
 * Every hit also leaves on USB and Bluetooth MIDI, on channel 1 as 36 plus its pad, Frank's map on
 * the MPC, whatever sound plays here. The keys played by hand send nothing. */
#ifndef GEN_PLAY_H
#define GEN_PLAY_H
#include "gen_engine.h"

enum {
    GEN_PLAY_GROOVE,                            /* 0..GEN_GROOVES-1 */
    GEN_PLAY_FEEL,                              /* Feel stop 0..GEN_FEELS-1 */
    GEN_PLAY_TIMING,                            /* -40..40 ms, every drum but the kick */
    GEN_PLAY_TAKE,                              /* then each drum's take, */
    GEN_PLAY_DENSITY = GEN_PLAY_TAKE + GEN_DRUMS,       /* density */
    GEN_PLAY_MUTE = GEN_PLAY_DENSITY + GEN_DRUMS,       /* and mute */
    GEN_PLAY_CONTROLS = GEN_PLAY_MUTE + GEN_DRUMS
};
enum { GEN_SOUND_808, GEN_SOUND_KIT };
/* The tracks Generate plays, 0-based: the kit's four, then three Off, then the 808. */
enum { GEN_TRACK_KICK, GEN_TRACK_SNARE, GEN_TRACK_HATS, GEN_TRACK_EXTRA, GEN_KIT_TRACKS,
       GEN_TRACK_808 = 7 };
/* The kit's eight slots as tools/fm1kit writes them. */
enum { GEN_SLOT_KICK, GEN_SLOT_SNARE, GEN_SLOT_GHOST_SNARE, GEN_SLOT_GHOST_KICK, GEN_SLOT_PEDAL_HAT,
       GEN_SLOT_EXTRA, GEN_SLOT_CLOSED_HAT, GEN_SLOT_OPEN_HAT, GEN_SLOTS };
extern const uint8_t GEN_SLOT_TRACK[GEN_SLOTS];   /* the sampler track each slot plays on */

struct gen_hit { uint16_t tick; uint8_t pad, vel; };
struct gen_play {
    int value[GEN_PLAY_CONTROLS];
    unsigned sound;             /* GEN_SOUND_*, chosen on the KIT screen */
    unsigned kit;               /* the kit is what plays: sound KIT with the bank ready */
    int step;                   /* the 16th sounding within Generate's 32, -1 when stopped */
    /* For the screen: every hit of the groove with Feel, muted drums included, in ticks, and a
     * revision that moves on every rebuild. */
    unsigned revision, shown_count;
    struct gen_hit shown[GEN_MAX_EVENTS];
    /* beta diagnostics, in ms: longest gap between polls since the transport started, leaving
     * out rebuilds and SAVE, last rebuild, and the running mean gap between polls, which
     * gap_4096 keeps in 4096ths of a ms */
    uint32_t longest_ms, build_ms, average_ms, gap_4096;
    uint32_t tick;              /* where the loop is, in ticks from its start, as of the last poll */
    gen_t gen;                  /* the groove: gen.groove.name, gen_style(&gen) */
};
extern struct gen_play gen_play;

/* Nothing plays until this: the controls a saved record held, or with values NULL groove
 * seed % GEN_GROOVES with its own takes, as on a new plugin. */
void gen_play_begin(const int values[GEN_PLAY_CONTROLS], unsigned seed);
/* Turn a control by delta; a mute toggles on any delta, and the groove goes round past 1 and 100. A new groove starts clean: takes to
 * the groove's own, densities to As played, mutes off, as on the MPC. */
void gen_play_edit(unsigned control, int delta);
void gen_play_poll(void);
/* The control loop stops on purpose (SAVE's flash write): POLL MAX leaves the next gap out. */
void gen_play_stalled(void);
/* The punch-in groove effects (app/punch.c), on while each is set. Fill pushes the drums in fill_mask
 * (bit 0 kick, 1 snare, 2 hats, 3 ghosts; 0 for off) up to the density fill_level, or keeps their own
 * where that's busier. Roll adds the snare or kick in its style, building from 50 to
 * full over a bar, at roll_level percent. Each starts and ends on the next 16th while the transport runs, and
 * a tap plays one 16th, as on the MPC and the OP-1 Field (Worn PK, 2026-12-28). Both go where Generate's own hits go, MIDI out included.
 * Half-time held #2 until 1.3 beta 4 and Trap Hats in beta 4 (Worn PK, 2026-11-01); Delay has it
 * from beta 5.
 * Flam, Strip, Drop, Cut, Half-time and the Repeats are the ones Frank has on the MPC and the OP-1 Field, so every
 * version can do the same (Worn PK, 2026-12-28). Flam is a style of Roll: each snare gets a grace hit
 * 25 ms ahead at 45% of its velocity, times roll_level. The rest are shapes the whole groove takes,
 * set apart from Fill's drums, one at a time. */
enum { GEN_ROLL_SNARE16, GEN_ROLL_SPEEDUP, GEN_ROLL_KICK16, GEN_ROLL_FLAM, GEN_ROLL_STYLES };
enum { GEN_SHAPE_NONE,
       GEN_SHAPE_STRIP,         /* every drum at its sparsest */
       GEN_SHAPE_DROP,          /* no kick, no ghost kick, no kick roll */
       GEN_SHAPE_CUT,           /* nothing plays */
       GEN_SHAPE_HALF,          /* the hats keep time; each bar's first half stretches across it, so
                                 * the snare on 2 lands on 3 */
       GEN_SHAPE_REPEAT4,       /* the quarter note from the 16th it starts on, over and over */
       GEN_SHAPE_REPEAT8,       /* the same with an 8th */
       GEN_SHAPES };
void gen_play_shape(unsigned shape);
void gen_play_punch(unsigned fill_mask, unsigned fill_level, unsigned roll, unsigned style, unsigned roll_level);
/* From app/punch.c: an 8th has started, just before its hits go out, for Spin's stutter to catch. */
void punch_eighth(void);
/* The slot that sounds for a kit slot: itself, or when it is empty the one it falls back to
 * (ghost kick to kick, ghost snare to snare, pedal hat to closed hat); GEN_SLOTS when that one
 * is empty too or no bank is ready. */
unsigned gen_play_slot(unsigned slot);
#endif
