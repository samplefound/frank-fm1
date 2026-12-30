/* Generate playing live on the FM-1: see gen_play.h. Integer arithmetic only, apart from reading
 * the engine's hit times once per rebuild. Positions are ticks, GEN_TICKS_PER_QUARTER to the
 * quarter, counted from one loop before transport start so that a loop position is pos % LOOP
 * and an absolute time is never zero.
 *
 * Build.ps1 compiles this file at -O2, which inlines and unrolls a control-side player to twice
 * its size. The helpers stay out of line and no loop is unrolled: measured 2026-10-23 on an ARM
 * proxy, 2,746 bytes down to 1,828. */
#include "gen_play.h"
#include "instrument.h"
#include "drum808.h"

enum { LOOP = GEN_STEPS * GEN_STEP_TICKS, GATE = GEN_STEP_TICKS / 2, GHOST_KICK_PAD = 0, KICK_PAD = 4, SNARE_PAD = 5,
       HAT_PADS = 1 << 2 | 1 << 6 | 1 << 7 | 1 << 11,       /* pedal, closed and open hat, and the ride */
       NONE = 255, DESTS = D8_NUM, LOAD = 1, BUILD = 2, EVENTS = 4, SETTLE_MS = 120, BAR = LOOP / 2,
       QUARTER = GEN_TICKS_PER_QUARTER };
/* A destination is one 808 drum or one kit slot: what two hits merge on, and what a note-off ends. */
_Static_assert(GEN_SLOTS <= DESTS, "kit slots fit the destinations");

/* Generate's pads to the 808's drums, settled 2026-10-23: kick and ghost kick to BD, snare and
 * ghost snare to SD, both closed hats to CH, open hat to OH, rim to RS, crash and ride to CY,
 * cowbell to CB; shaker and perc 1-4 stay silent. */
static const uint8_t DRUM_OF_PAD[GEN_PADS] = {D8_BD, D8_RS, D8_CH, D8_CY, D8_BD, D8_SD, D8_CH, D8_OH,
                                              D8_SD, D8_CB, NONE, D8_CY, NONE, NONE, NONE, NONE};
/* Generate's pads to the kit's slots, beta 3: ghost kick, pedal hat, kick, snare, closed hat,
 * open hat and ghost snare each to its own slot; every other pad stays silent. */
static const uint8_t SLOT_OF_PAD[GEN_PADS] = {GEN_SLOT_GHOST_KICK, NONE, GEN_SLOT_PEDAL_HAT, NONE,
    GEN_SLOT_KICK, GEN_SLOT_SNARE, GEN_SLOT_CLOSED_HAT, GEN_SLOT_OPEN_HAT, GEN_SLOT_GHOST_SNARE,
    NONE, NONE, NONE, NONE, NONE, NONE, NONE};
static const uint8_t FALLBACK[GEN_SLOTS] = {NONE, NONE, GEN_SLOT_SNARE, GEN_SLOT_KICK,
                                            GEN_SLOT_CLOSED_HAT, NONE, NONE, NONE};
/* Each instrument pans and sends as one track; the hats share one so the closed hat chokes. */
const uint8_t GEN_SLOT_TRACK[GEN_SLOTS] = {GEN_TRACK_KICK, GEN_TRACK_SNARE, GEN_TRACK_SNARE,
    GEN_TRACK_KICK, GEN_TRACK_HATS, GEN_TRACK_EXTRA, GEN_TRACK_HATS, GEN_TRACK_HATS};
static const int8_t LOW[GEN_PLAY_CONTROLS] = {0, 0, -40};
static const int8_t HIGH[GEN_PLAY_CONTROLS] = {GEN_GROOVES - 1, GEN_FEELS - 1, 40,
    GEN_TAKES - 1, GEN_TAKES - 1, GEN_TAKES - 1, GEN_TAKES - 1,
    GEN_DENSITIES - 1, GEN_DENSITIES - 1, GEN_DENSITIES - 1, GEN_DENSITIES - 1, 1, 1, 1, 1};

struct gen_play gen_play;
static gen_event_t events[GEN_MAX_EVENTS];
static struct gen_hit hits[GEN_MAX_EVENTS];
static uint8_t dest_of_pad[GEN_PADS], dest_track[DESTS], dest_note[DESTS];
static unsigned sixteenth;
/* Small, and none with a start value: every byte here comes off the heap. */
static uint8_t dirty, begun, running, stall, roll_style, roll_level;
static uint16_t hit_count, step, routed;        /* routed is route_key's number plus 1, or 0 before the first */
/* Fill and the shapes: as app/punch.c last asked, as last held, which a tap plays out after the key is up,
 * and as the groove is built now. */
static struct punched { uint8_t mask, level, shape; } asked, kept, play;
/* Repeat: its length in ticks (0 for none), and the positions it plays from and to, 16ths both. The start
 * is 0 until the transport runs, and the end EVER while it's on. */
enum { EVER = 0xffffffff };
static uint16_t rep;
static uint32_t rep_from, rep_to;
/* The same two positions for what's kept, and for Roll, whose climb counts from its start. */
static uint32_t kept_from, kept_to, roll_from, roll_to;
static uint32_t changed_ms, polled_ms, anchor_ms, anchor, pos;
/* What sounds on each destination: its pad plus 1, or 0, and the low half of the tick it ends on, which
 * is never more than a few 16ths away. */
static uint8_t sounding[DESTS];
static uint16_t off[DESTS];
/* MIDI out, USB then Bluetooth: the pads each link took a note-on for and hasn't taken the note-off of. */
enum { OUTS = 2 };
_Static_assert(FM1_MIDI_USB == 1 && FM1_MIDI_BLE == 2, "both outputs follow DIN");
static uint16_t held[OUTS];
static uint8_t linked;

/* One pad's note to one link, as 36 plus the pad on channel 1: Frank's map on the MPC. A message a link can't take is
 * dropped if it starts a note, and stays owed if it ends one. */
static __attribute__((noinline)) void out(unsigned port, unsigned pad, unsigned vel)
{
    const uint8_t m[3] = {vel ? 0x90 : 0x80, (uint8_t)(36 + pad), (uint8_t)vel};
    if (fm1_midi_send_port(port + FM1_MIDI_USB, m, sizeof m)) return;
    if (vel) held[port] |= (uint16_t)(1U << pad); else held[port] &= (uint16_t)~(1U << pad);
}

/* Ends every note a link holds that no longer sounds, on every poll until the link takes it. A link that comes
 * back is sent every pad's note-off, since the last ones it took may never have arrived. */
static __attribute__((noinline)) void end_notes(void)
{
    unsigned ready = fm1_midi_ready_ports() >> FM1_MIDI_USB, on = 0;
    #pragma clang loop unroll(disable)
    for (unsigned d = 0; d < DESTS; ++d) on |= 1U << sounding[d];
    on >>= 1;
    #pragma clang loop unroll(disable)
    for (unsigned p = 0; p < OUTS; ++p) {
        if (!(ready >> p & 1U)) continue;
        if (!(linked >> p & 1U)) held[p] = 0xffff;
        #pragma clang loop unroll(disable)
        for (unsigned pad = 0; pad < GEN_PADS; ++pad)
            if ((held[p] & ~on) >> pad & 1U) out(p, pad, 0);
    }
    linked = (uint8_t)ready;
}

static __attribute__((noinline)) void send(unsigned dest, unsigned vel)
{
    uint8_t m[3] = {(uint8_t)((vel ? 0x90 : 0x80) | groove_midi_input_channel(dest_track[dest])),
                    dest_note[dest], (uint8_t)vel};
    (void)groove_midi_local(m, sizeof m);
}

/* Every sounding hit ends: a stop, a jump, or a change of what plays. */
static __attribute__((noinline)) void release_all(void)
{
    #pragma clang loop unroll(disable)
    for (unsigned d = 0; d < DESTS; ++d)
        if (sounding[d]) { send(d, 0); sounding[d] = 0; }
}

/* A hit: a retrigger ends the one before it first, here and on each link. */
static __attribute__((noinline)) void hit(unsigned dest, unsigned pad, unsigned vel, uint32_t at)
{
    if (sounding[dest]) send(dest, 0);
    send(dest, vel);
    sounding[dest] = (uint8_t)(pad + 1);
    off[dest] = (uint16_t)(at + GATE);
    #pragma clang loop unroll(disable)
    for (unsigned p = 0; p < OUTS; ++p) {
        if (held[p] >> pad & 1U) out(p, pad, 0);
        if (!(held[p] >> pad & 1U)) out(p, pad, vel);   /* never twice, when the link refused the end */
    }
}

unsigned gen_play_slot(unsigned slot)
{
    if (slot >= GEN_SLOTS) return GEN_SLOTS;
    if (!groove_samples_frames(slot)) slot = FALLBACK[slot];
    return slot < GEN_SLOTS && groove_samples_frames(slot) ? slot : GEN_SLOTS;
}

/* What plays, as a number that changes whenever a destination would: bit 0 the kit, then which
 * of its slots hold a sample; 512 when neither the kit nor the 808 sits on its track. A bank
 * with no sample in it is no kit. */
static __attribute__((noinline)) unsigned route_key(void)
{
    unsigned key = 0;
    if (gen_play.sound == GEN_SOUND_KIT && groove_samples_status() == 2) {
        #pragma clang loop unroll(disable)
        for (unsigned s = 0; s < GEN_SLOTS; ++s)
            if (groove_samples_frames(s)) key |= 2U << s;
        #pragma clang loop unroll(disable)
        for (unsigned t = GEN_TRACK_KICK; t < GEN_KIT_TRACKS; ++t)
            if (groove_source_type(t) != GROOVE_SAMPLE) key = 0;
    }
    if (key) key |= 1;
    else if (groove_source_type(GEN_TRACK_808) != GROOVE_808) key = 512;
    return key;
}

/* Where each pad's hits go: an 808 drum on the 808's track, or a kit slot on its sampler track. */
static __attribute__((noinline)) void route(void)
{
    #pragma clang loop unroll(disable)
    for (unsigned pad = 0; pad < GEN_PADS; ++pad) {
        unsigned d = routed == 512 + 1 ? NONE : !gen_play.kit ? DRUM_OF_PAD[pad]
                   : SLOT_OF_PAD[pad] == NONE ? NONE : gen_play_slot(SLOT_OF_PAD[pad]);
        if (gen_play.kit && d == GEN_SLOTS) d = NONE;
        unsigned track = d == NONE ? GEN_TRACK_808 : gen_play.kit ? GEN_SLOT_TRACK[d] : GEN_TRACK_808,
                 note = d == NONE ? 128 : groove_pad_note(track, d);
        dest_of_pad[pad] = note < 128 ? (uint8_t)d : NONE;
        if (note < 128) { dest_track[d] = (uint8_t)track; dest_note[d] = (uint8_t)note; }
    }
}

static __attribute__((noinline)) void reset_drums(void)
{
    #pragma clang loop unroll(disable)
    for (int d = 0; d < GEN_DRUMS; ++d) {
        gen_play.value[GEN_PLAY_TAKE + d] = 0;
        gen_play.value[GEN_PLAY_DENSITY + d] = GEN_DENS_PLAYED;
        gen_play.value[GEN_PLAY_MUTE + d] = 0;
    }
}

__attribute__((cold, minsize)) void gen_play_begin(const int values[GEN_PLAY_CONTROLS], unsigned seed)
{
    #pragma clang loop unroll(disable)
    for (unsigned c = 0; c < GEN_PLAY_CONTROLS; ++c) {
        int v = values ? values[c] : 0;
        gen_play.value[c] = v < LOW[c] ? LOW[c] : v > HIGH[c] ? HIGH[c] : v;
    }
    if (!values) {              /* a random first groove, as on a new plugin */
        gen_play.value[GEN_PLAY_GROOVE] = (int)(seed % GEN_GROOVES);
        reset_drums();
    }
    begun = 1;
    dirty = LOAD;
    changed_ms = fm1_millis() - SETTLE_MS;
}

void gen_play_stalled(void) { stall = 1; }

/* The 16th a key's press or release waits for, and where what it lets go of ends: a 16th after its start at
 * least, so a tap plays one, as on the MPC. */
static uint32_t next_16th(void) { return running ? (pos / GEN_STEP_TICKS + 1) * GEN_STEP_TICKS : 0; }
static __attribute__((noinline)) uint32_t ending(uint32_t from)
{
    uint32_t edge = next_16th();
    return running && edge < from + GEN_STEP_TICKS ? from + GEN_STEP_TICKS : edge;
}

void gen_play_punch(unsigned mask, unsigned level, unsigned roll, unsigned style, unsigned level_roll)
{
    asked.mask = mask & 15U;
    asked.level = level < GEN_DENSITIES ? level : GEN_DENSITIES - 1;
    if (roll) {
        if (roll_to != EVER) roll_from = next_16th();
        roll_to = EVER;
        roll_style = (uint8_t)(style < GEN_ROLL_STYLES ? style : GEN_ROLL_SNARE16);
        roll_level = (uint8_t)(level_roll > 100 ? 100 : level_roll);
    } else if (roll_to == EVER) roll_to = ending(roll_from);
}

void gen_play_shape(unsigned next)
{
    if (next >= GEN_SHAPES) next = GEN_SHAPE_NONE;
    if (next == asked.shape) return;
    /* From one Repeat to the other it keeps its start. */
    if (next == GEN_SHAPE_REPEAT4 || next == GEN_SHAPE_REPEAT8) {
        if (rep_to != EVER) rep_from = next_16th();
        rep_to = EVER;
        rep = next == GEN_SHAPE_REPEAT4 ? QUARTER : QUARTER / 2;
    } else if (rep_to == EVER) rep_to = ending(rep_from);
    if (!running && next != GEN_SHAPE_REPEAT4 && next != GEN_SHAPE_REPEAT8) rep = 0;
    asked.shape = (uint8_t)next;
}

/* Fill and the shapes start and end on a 16th, as on the MPC; a choice turned while the key is down is taken
 * up at once. The groove is rebuilt with them, so the change is made by `ahead`, just before that 16th's
 * first hit can fall. */
static __attribute__((noinline)) void take_up(uint32_t ahead)
{
    static const struct punched none;
    unsigned on = asked.mask || asked.shape;
    if (on) kept = asked;
    if (!running) { kept_from = 0; kept_to = on ? EVER : 0; }
    else if (on && kept_to != EVER) { kept_from = next_16th(); kept_to = EVER; }
    else if (!on && kept_to == EVER) kept_to = ending(kept_from);
    if (ahead < kept_from) return;
    struct punched next = ahead < kept_to ? kept : none;
    /* Fill and Strip rebuild the groove, Half-time its hits; Drop and Cut only hold hits back. */
    unsigned change = 0;
    if (next.mask != play.mask || (next.mask && next.level != play.level) ||
        (next.shape == GEN_SHAPE_STRIP) != (play.shape == GEN_SHAPE_STRIP)) change = BUILD;
    if ((next.shape == GEN_SHAPE_HALF) != (play.shape == GEN_SHAPE_HALF)) change |= EVENTS;
    play = next;
    if (change) { dirty |= (uint8_t)change; changed_ms = fm1_millis() - SETTLE_MS; }
}

void gen_play_edit(unsigned control, int delta)
{
    if (!delta || control >= GEN_PLAY_CONTROLS) return;
    int *v = &gen_play.value[control], next = control >= GEN_PLAY_MUTE ? !*v : *v + delta;
    if (control == GEN_PLAY_GROOVE) next = (next % GEN_GROOVES + GEN_GROOVES) % GEN_GROOVES;    /* round at either end */
    if (next < LOW[control]) next = LOW[control];
    if (next > HIGH[control]) next = HIGH[control];
    if (next == *v) return;
    *v = next;
    if (control == GEN_PLAY_GROOVE) { reset_drums(); dirty |= LOAD; }
    else if (control >= GEN_PLAY_TAKE && control < GEN_PLAY_MUTE) dirty |= BUILD;
    else if (control != GEN_PLAY_TIMING) dirty |= EVENTS;
    changed_ms = fm1_millis();
}

/* The groove's hits in events, in whole ticks, stretched for Half-time: a hit belongs to the bar of its
 * nearest 32nd, and one in a bar's second half goes. */
static __attribute__((noinline, cold)) unsigned gather(const int mute[GEN_DRUMS], struct gen_hit *out)
{
    unsigned n = (unsigned)gen_events(&gen_play.gen, gen_play.value[GEN_PLAY_FEEL], mute, events), kept = 0;
    #pragma clang loop unroll(disable)
    for (unsigned k = 0; k < n; ++k) {
        unsigned tick = (unsigned)(events[k].tick * 2 + 1) / 2;
        if (play.shape == GEN_SHAPE_HALF && !(HAT_PADS >> events[k].pad & 1)) {
            unsigned bar = (tick + QUARTER / 16) / BAR * BAR;
            int into = (int)tick - (int)bar;
            if (into >= BAR / 2 - QUARTER / 16) continue;
            tick = (unsigned)((int)bar + 2 * into) % LOOP;
        }
        out[kept].tick = (uint16_t)tick;
        out[kept].pad = events[k].pad;
        out[kept++].vel = events[k].vel;
    }
    return kept;
}

/* The take search can take a while in software doubles, so it waits for the knobs to settle. */
static __attribute__((noinline, cold)) void rebuild(void)
{
    static const int open[GEN_DRUMS];
    uint32_t start = fm1_millis();
    const int *v = gen_play.value;
    /* Fill: its drums up to its level, or their own density where that's busier (a builder's call, open
     * to review: the audition pushes them up from As played). */
    int dens[GEN_DRUMS];
    #pragma clang loop unroll(disable)
    for (unsigned d = 0; d < GEN_DRUMS; ++d) {
        int own = v[GEN_PLAY_DENSITY + d];
        dens[d] = play.shape == GEN_SHAPE_STRIP ? 0 : play.mask >> d & 1U && (int)play.level > own ? (int)play.level : own;
    }
    if (dirty & LOAD) gen_load(&gen_play.gen, v[GEN_PLAY_GROOVE]);
    if (dirty & (LOAD | BUILD)) gen_build(&gen_play.gen, v + GEN_PLAY_TAKE, dens);
    /* The screen draws every drum, a muted one dim, so it gets the groove with nothing muted.
     * Playback below asks again with the mutes, exactly as before. */
    gen_play.shown_count = gather(open, gen_play.shown);
    ++gen_play.revision;
    route();
    /* In place: a hit is only ever written at or before the one it's read from. */
    unsigned n = gather(v + GEN_PLAY_MUTE, hits);
    hit_count = 0;
    #pragma clang loop unroll(disable)
    for (unsigned k = 0; k < n; ++k) {
        struct gen_hit h = hits[k];
        unsigned dest = dest_of_pad[h.pad], tick = h.tick, i;
        if (dest == NONE) continue;
        /* Two hits on one destination in one 16th: the louder plays, at its own time. */
        #pragma clang loop unroll(disable)
        for (i = 0; i < hit_count; ++i)
            if ((hits[i].tick + GATE) / GEN_STEP_TICKS == (tick + GATE) / GEN_STEP_TICKS && dest_of_pad[hits[i].pad] == dest) break;
        if (i == hit_count) { hits[i].vel = 0; ++hit_count; }
        if (h.vel > hits[i].vel) hits[i] = h;
    }
    dirty = 0;
    gen_play.build_ms = fm1_millis() - start;
    polled_ms = fm1_millis();   /* POLL MAX measures the control loop, not this rebuild */
}

void gen_play_poll(void)
{
    uint32_t now = fm1_millis(), since = now - polled_ms;
    struct groove_view v = {0};
    groove_get_view(GEN_TRACK_808, 0, &v);
    if (stall) stall = 0;
    else if (since > gen_play.longest_ms) gen_play.longest_ms = since;
    /* The mean gap weighs roughly the last 64 polls, a third of a second, with no counter and no
     * division. It is kept in 4096ths of a ms, so the shift's truncation biases it by under
     * 0.02 ms. The shown value is the rounded mean, taken once a second so a mean near a half
     * doesn't repaint the page on every poll. Two polls a control pass average half its period.
     * The first poll's gap is the time since boot, so a gap counts for at most a second. */
    static uint32_t shown_at;
    gen_play.gap_4096 += ((since > 1000U ? 1000U : since) << 6) - (gen_play.gap_4096 >> 6);
    if (now - shown_at >= 1000U) { gen_play.average_ms = (gen_play.gap_4096 + 2048U) >> 12; shown_at = now; }
    polled_ms = now;
    end_notes();
    if (!begun) { gen_play.step = -1; return; }
    /* Switching sound, a bank arriving or going, or a slot filling releases everything first. */
    unsigned key = route_key();
    if (key + 1 != routed) {
        release_all();
        routed = (uint16_t)(key + 1);
        gen_play.kit = key & 1U;
        dirty |= EVENTS;
        changed_ms = now - SETTLE_MS;
    }
    unsigned length = v.sequence_length ? v.sequence_length : GEN_STEPS, rate = v.tempo * 16U; /* ticks a second */
    /* Timing as generate.html has it: milliseconds at the current tempo, every drum but the kick, then
     * held inside the loop. */
    int lean = gen_play.value[GEN_PLAY_TIMING] * (int)v.tempo * 16 / 1000;
    /* Feel plays a 16th's hits up to half a 32nd early and Timing up to 40 ms more: what's held changes
     * before them, and after the last 16th's. */
    unsigned lead = GEN_STEP_TICKS / 4 + (lean < 0 ? (unsigned)-lean : 0);
    if (running && !v.playing) { release_all(); running = 0; }
    take_up(pos + since * rate / 1000U + (lead > GEN_STEP_TICKS * 3 / 4 ? GEN_STEP_TICKS * 3 / 4 : lead));
    if (dirty && now - changed_ms >= SETTLE_MS) rebuild();
    unsigned moved = (v.play_step + length - step) % length;
    /* A stall (a rebuild, a flash write) long enough to explain the steps moved restarts the clock
     * but keeps Generate's bar; a stop or a real jump starts over from the transport's step. */
    unsigned stalled = running && v.playing && moved > 2 &&
                       moved * GEN_STEP_TICKS <= since * rate / 1000U + 2 * GEN_STEP_TICKS;
    if (running && moved > 2) { release_all(); running = 0; }
    if (!v.playing) { gen_play.step = -1; return; }
    if (!running) {
        running = 1;
        if (!stalled) gen_play.longest_ms = 0;  /* POLL MAX counts from the transport's start */
        sixteenth = stalled ? sixteenth + moved : GEN_STEPS + v.play_step % GEN_STEPS;
        step = (uint16_t)v.play_step;
        anchor = sixteenth * GEN_STEP_TICKS;
        anchor_ms = now;
        pos = anchor - 1;
        if (!stalled && rep_to != EVER) rep = 0;
        if (!stalled || !rep_from) rep_from = anchor;
        if (!stalled) {         /* what's still held starts here, and what was let go is over */
            if (kept_to != EVER) kept_to = 0;
            if (roll_to != EVER) roll_to = 0;
            kept_from = roll_from = anchor;
            if (!kept_to) kept_from = 0;
        }
    } else if (moved) {
        sixteenth += moved;
        step = (uint16_t)v.play_step;
        /* Lock to even sixteenths only: the FM-1's swing moves the odd ones, and Feel is Generate's
         * swing. The step began after the last poll, so the clock is pulled into that window and
         * otherwise left alone: anchoring at the late poll would add a poll gap to every hit. */
        if (!(sixteenth & 1)) {
            uint32_t edge = sixteenth * GEN_STEP_TICKS, at = anchor + (now - anchor_ms) * rate / 1000U,
                     latest = edge + since * rate / 1000U;
            anchor = at < edge ? edge : at > latest ? latest : at;
            anchor_ms = now;
        }
    }
    uint32_t to = anchor + (now - anchor_ms) * rate / 1000U, cap = (sixteenth + 2) * GEN_STEP_TICKS;
    if (to > cap) to = cap;
    if (to > pos) {
        if (to / (QUARTER / 2) != pos / (QUARTER / 2)) punch_eighth();   /* before its hits, so Spin catches them whole */
        #pragma clang loop unroll(disable)
        for (unsigned d = 0; d < DESTS; ++d)
            if (sounding[d] && (uint16_t)(to - off[d]) < 0x8000U) { send(d, 0); sounding[d] = 0; }
        uint32_t base = pos - pos % LOOP;
        /* Flam's grace, 25 ms ahead at the current tempo, for the snares of the 16ths it's on for. A press
         * inside those 25 ms misses it, as on the MPC. */
        unsigned grace = roll_to && roll_style == GEN_ROLL_FLAM ? v.tempo * 2U / 5U : 0;
        #pragma clang loop unroll(disable)
        for (unsigned i = 0; i < hit_count; ++i) {
            int tick = hits[i].tick, own = (tick + GEN_STEP_TICKS / 4) / (GEN_STEP_TICKS / 2) * (GEN_STEP_TICKS / 2);
            if (play.shape == GEN_SHAPE_CUT) break;
            if (play.shape == GEN_SHAPE_DROP && (hits[i].pad == KICK_PAD || hits[i].pad == GHOST_KICK_PAD)) continue;
            tick += hits[i].pad == KICK_PAD ? 0 : lean;
            tick = tick < 0 ? 0 : tick >= LOOP ? LOOP - 1 : tick;
            unsigned dest = dest_of_pad[hits[i].pad], flam = grace && hits[i].pad == SNARE_PAD;
            /* A hit belongs to the 32nd nearest it (own), whatever Feel and Timing do to it. Repeat plays
             * the 32nds from its start to its end and the groove every other: first the hit's place in
             * the groove, a loop apart, then its place in the Repeat, a Repeat apart. */
            #pragma clang loop unroll(disable)
            for (unsigned again = 0; again <= !!rep; ++again) {
                uint32_t every = again ? rep : LOOP, first = base + (uint32_t)tick;
                if (again) {
                    uint32_t into = (uint32_t)(own + LOOP - (int)(rep_from % LOOP)) % LOOP;
                    if (into >= rep) break;
                    first = rep_from + into + (uint32_t)(tick - own);
                    if (first <= pos) first += (pos - first) / rep * rep;
                }
                #pragma clang loop unroll(disable)
                for (unsigned full = !flam; full < 2; ++full) {        /* Flam's grace, then the hit */
                    uint32_t early = full ? 0 : grace, at = first - early;
                    unsigned vel = full ? hits[i].vel : (hits[i].vel * 45U * roll_level + 5000U) / 10000U;
                    while (at <= pos) at += every;      /* twice when a grace falls in the loop before */
                    uint32_t slot = at + early + (uint32_t)(own - tick);
                    if (at > to || !vel || (rep && slot >= rep_from && slot < rep_to) != again) continue;
                    if (!full && (slot < roll_from || slot >= roll_to)) continue;
                    hit(dest, hits[i].pad, vel, at);
                }
            }
        }
        /* Roll, in the style K3 picked (Worn PK's three, 2026-11-01): the snare on every 16th, as Roll
         * always was; the snare speeding up from its start, 8ths for two beats, 16ths for one, then
         * 32nds, building over a bar as the audition's does; or the kick on every 16th;
         * each hit at K4's level. Timing moves the snare's, as it moves the snare (in review,
         * 2026-10-27), never the kick's. */
        unsigned kick = roll_style == GEN_ROLL_KICK16, roll = dest_of_pad[kick ? KICK_PAD : SNARE_PAD];
        int shift = kick ? 0 : lean;
        if (roll_to && !grace && play.shape != GEN_SHAPE_CUT && !(kick && play.shape == GEN_SHAPE_DROP) && roll != NONE && !gen_play.value[GEN_PLAY_MUTE + (kick ? 0 : 1)]) {
            #pragma clang loop unroll(disable)
            for (uint32_t t = ((pos - shift) / (GEN_STEP_TICKS / 2) + 1) * (GEN_STEP_TICKS / 2), at = t + shift; at <= to;
                 t += GEN_STEP_TICKS / 2, at = t + shift) {
                unsigned vel, e = t - roll_from, count = e / GEN_STEP_TICKS;
                if (t < roll_from || t >= roll_to) continue;
                if (roll_style == GEN_ROLL_SPEEDUP) {
                    uint32_t grid = e < 2 * QUARTER ? QUARTER / 2 : e < 3 * QUARTER ? QUARTER / 4 : QUARTER / 8;
                    if (t % grid) continue;
                    vel = 50 + (77 * (e < BAR ? e : BAR) + BAR / 2) / BAR;
                } else {
                    if (t % GEN_STEP_TICKS) continue;
                    vel = 50 + (77 * (count < 16 ? count : 16) + 8) / 16;    /* rounded, as the audition's */
                }
                vel = (vel * roll_level + 50U) / 100U;
                if (!vel) continue;
                hit(roll, kick ? KICK_PAD : SNARE_PAD, vel, at);
            }
        }
        pos = to;
    }
    gen_play.step = (int)((pos + 1) / GEN_STEP_TICKS % GEN_STEPS);
    gen_play.tick = pos % LOOP;
}
