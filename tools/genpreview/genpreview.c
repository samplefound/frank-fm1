/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* KB × FM-1's preview grooves, from the FM-1's own Generate: app/generate/gen_engine.c for the
 * grooves and app/generate/gen_play.c, included here whole, for what the player makes of them. See
 * run.sh.
 *
 *   genpreview grooves    page/grooves.js on stdout: four grooves, one from each of the statistics'
 *                         four sets, as the player holds them before it routes them to the kit
 *   genpreview routes     JSON on stdout: for each of those grooves and each way of filling the
 *                         kit's eight slots, the hits the player sends, after its fallbacks and its
 *                         merge of two hits on one slot in one 16th. page/test/banks.js holds the
 *                         page's own routing to it.
 *
 * Each groove plays as a new FM-1 starts Generate (gen_play_begin with no saved record): the groove's
 * own takes, every density As played, Feel at its first stop, Timing 0, nothing muted. A set's groove
 * is the lowest groove number from that set that hits every pad the set writes in any of the 100
 * grooves, so the ghost notes, and the funk set's pedal hat, are all heard. */
#include <stdio.h>
#include <string.h>
#include "../../app/generate/gen_play.c"

/* ---- The FM-1 calls the player makes, stubbed: a kit on tracks 1 to 4, never playing ---- */
static unsigned frames[GEN_SLOTS];
static const uint8_t NOTE_SLOT[GEN_SLOTS] = {36, 38, 37, 41, 47, 48, 42, 46};
uint32_t fm1_millis(void) { return 1000000U; }
unsigned groove_source_type(unsigned t) { return t < GEN_KIT_TRACKS ? GROOVE_SAMPLE : GROOVE_808; }
unsigned groove_midi_input_channel(unsigned t) { return t < GROOVE_TRACKS ? t : 16; }
unsigned groove_pad_note(unsigned t, unsigned pad)
{
    if (t < GEN_KIT_TRACKS) return pad < GEN_SLOTS ? NOTE_SLOT[pad] : 128;
    return pad < D8_NUM ? 36 + pad : 128;
}
unsigned groove_samples_status(void) { return 2; }
unsigned groove_samples_frames(unsigned slot) { return slot < GEN_SLOTS ? frames[slot] : 0; }
void groove_get_view(unsigned t, unsigned s, struct groove_view *v) { (void)t; (void)s; memset(v, 0, sizeof *v); v->tempo = 120; }
/* No port is up, so the player's notes go nowhere. */
unsigned fm1_midi_ready_ports(void) { return 0; }
int fm1_midi_send_port(unsigned port, const uint8_t *m, size_t n) { (void)port; (void)m; (void)n; return 0; }
int groove_midi_local(const uint8_t *m, size_t n) { (void)m; (void)n; return 0; }
/* The punch-in effects' hooks, which this tool never plays (app/punch.c). */
void punch_eighth(void) {}

enum { SETS = 4 };

/* The player as a new FM-1 starts it, on groove n, with the kit's slots filled as `fill` says. */
static void play_groove(int n, unsigned fill)
{
    int values[GEN_PLAY_CONTROLS] = {0};
    values[GEN_PLAY_GROOVE] = n;
    for (int d = 0; d < GEN_DRUMS; ++d) values[GEN_PLAY_DENSITY + d] = GEN_DENS_PLAYED;
    for (unsigned s = 0; s < GEN_SLOTS; ++s) frames[s] = fill >> s & 1U ? 320U : 0U;
    gen_play.sound = GEN_SOUND_KIT;
    gen_play_begin(values, 0);
    routed = 0xffff;
    gen_play_poll();            /* routes the kit, then rebuilds, since the knobs count as settled */
}
static unsigned pads_hit(void)
{
    unsigned pads = 0;
    for (unsigned k = 0; k < gen_play.shown_count; ++k) pads |= 1U << gen_play.shown[k].pad;
    return pads;
}
/* The groove picked for each set, and which pads each set writes across all the grooves. */
static int chosen[SETS];
static unsigned set_pads[SETS];
static int choose(void)
{
    for (int n = 0; n < GEN_GROOVES; ++n) {
        play_groove(n, 0xff);
        set_pads[gen_play.gen.set] |= pads_hit();
    }
    for (int s = 0; s < SETS; ++s) {
        chosen[s] = -1;
        for (int n = 0; n < GEN_GROOVES && chosen[s] < 0; ++n) {
            play_groove(n, 0xff);
            if (gen_play.gen.set == s && (pads_hit() & set_pads[s]) == set_pads[s]) chosen[s] = n;
        }
        if (chosen[s] < 0) {
            fprintf(stderr, "genpreview: no groove from set %d hits every pad the set writes\n", s);
            return 1;
        }
    }
    return 0;
}

static void grooves(void)
{
    const char *feel = GEN_FEEL_NAME[0];
    printf("/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception\n"
           " * KB × FM-1's preview grooves, written by tools/genpreview/run.sh from app/generate, the\n"
           " * FM-1's own Generate engine. Don't edit it here: run that again after any change to app/generate.\n"
           " * page/test/run.sh regenerates it and fails on any difference.\n"
           " *\n"
           " * One groove from each of the statistics' four sets, the lowest groove number from that set\n"
           " * that hits every pad the set writes, so the ghost notes and the funk set's pedal hat are heard.\n"
           " * Each plays as a new FM-1 starts Generate: the groove's own takes, every density As played, Feel\n"
           " * %s, Timing 0, at 120 BPM. hits holds the player's hits before it routes them to the kit, as\n"
           " * tick, Generate pad, MIDI velocity, in the player's order; ticks are %d to the quarter, from\n"
           " * the start of the %d-tick loop. Statistics from the Groove MIDI Dataset (Google LLC, CC BY 4.0). */\n",
           feel, GEN_TICKS_PER_QUARTER, LOOP);
    printf("globalThis.FM1Grooves = {tempo: 120, ticksPerQuarter: %d, loop: %d, feel: '%s', grooves: [\n",
           GEN_TICKS_PER_QUARTER, LOOP, feel);
    for (int s = 0; s < SETS; ++s) {
        play_groove(chosen[s], 0xff);
        printf("  {number: %d, name: '%s', style: '%s', hits: [", chosen[s] + 1, gen_play.gen.groove.name,
               gen_style(&gen_play.gen));
        for (unsigned k = 0; k < gen_play.shown_count; ++k)
            printf("%s%u,%u,%u", k ? ", " : "", gen_play.shown[k].tick, gen_play.shown[k].pad, gen_play.shown[k].vel);
        printf("]}%s\n", s + 1 < SETS ? "," : "");
    }
    printf("]};\n");
}

static void routes(void)
{
    printf("{\"grooves\": [");
    for (int s = 0; s < SETS; ++s) {
        printf("%s\n {\"number\": %d, \"fills\": [", s ? "," : "", chosen[s] + 1);
        for (unsigned fill = 1; fill < 256; ++fill) {
            play_groove(chosen[s], fill);
            printf("%s\n  [", fill > 1 ? "," : "");
            for (unsigned i = 0; i < hit_count; ++i)
                printf("%s%u,%u,%u", i ? "," : "", hits[i].tick, dest_of_pad[hits[i].pad], hits[i].vel);
            printf("]");
        }
        printf("]}");
    }
    printf("\n]}\n");
}

int main(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "grooves") && strcmp(argv[1], "routes"))) {
        fprintf(stderr, "usage: genpreview grooves|routes\n");
        return 2;
    }
    if (choose()) return 1;
    if (!strcmp(argv[1], "grooves")) grooves();
    else routes();
    return 0;
}
