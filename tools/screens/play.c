/* Draws the FM-1's screens before and after every move on Frank x FM-1's Play page
 * (mockups/tecmo-look/generate-play.html), with the real app/screen.c, through the same engine and
 * hands as screens.c, whose helpers it borrows. It checks nothing of the firmware's: run.sh does.
 *   tools/screens/play.sh [output folder]      default: build/screens/play
 * The kits are the three on the Library mockup's FM-1 list, read from kits/ (gitignored, built by
 * tools/fm1kit), so the screens show their slots: BANK KIT, SDX and CR78. Without them the engine's
 * demo kit stands in, cut to three lengths: it fills all eight slots as they do, so the pictures match. Each step starts from
 * groove 42, Feel Loose, 120 BPM, every take ORIG, every density As played, nothing muted, stopped,
 * and puts back what it moved.
 * It also writes moves.txt beside the pictures: what the firmware was really sent, on which screen, to draw
 * each one ("kit-level k2 left"), and which screen each press left it on ("KIT edit press"). page/test/walk.js (P16)
 * holds the page's moves to page/test/play/moves.txt, a copy of it, so the page can't show a control the
 * firmware doesn't use, or a turn the wrong way. */
#define main screens_main
#include "screens.c"
#undef main

enum { SEQ = 11 };

/* ---- every hand below also notes what it did ---- */
static const char *const button_name[16] = {[OCT_DOWN] = "octm", [OCT_UP] = "octp", [FX] = "fx", [ENV] = "env", [LFO] = "lfo", [EDIT] = "edit",
                                            [SEL] = "sel", [GLO] = "glo", [HOME] = "home", [SAVE] = "save", [ARP] = "arp", [SEQ] = "seq", [PLAY] = "play"};
static const char *const encoder_name[7] = {[SELECT] = "select", [ALGORITHM] = "algorithm", [K1] = "k1", [K2] = "k2", [K3] = "k3", [K4] = "k4", [PRESETS] = "presets"};
static const char *const key_name[27] = {"kick", "mkick", "ghkick", "msnare", "snare", "mhats", "ghsnare", "clhat", "mghosts", "ophat", "hold", "pdhat", "extra",
                                         "fx2", "fx3", "fx4", "fx5", "fx6", "fx7", "fx8", "fx9", "fx10", "fx11", "fx12", "fx13", "fx14", "fx15"};
const uint8_t *sim_state(void);
static int lit(unsigned b) { return sim_state()[168 + b]; }      /* the screen that shows lights its own button */
static FILE *moves;
static char last_move[32];
static void note(const char *control, const char *verb)
{
    static const char *const screens[3] = {"GEN", "KIT", "FX"};
    snprintf(last_move, sizeof last_move, "%s %s", control ? control : "?", verb);
    if (moves) fprintf(moves, "%s %s\n", screens[lit(HOME) ? 0 : lit(EDIT) ? 1 : 2], last_move);
}
static void did_press(unsigned b) { press(b); note(button_name[b], "press"); }
static void did_key(unsigned k) { key(k); note(key_name[k], "press"); }
static void did_turn(unsigned e, int n) { turn(e, n); note(encoder_name[e], n > 0 ? "turn" : "left"); }
static void did_twice(void) { glo_twice(); note("glo", "twice"); }
static void sel_twice(void) { wait_ms(600); press(SEL); press(SEL); wait_ms(100); note("sel", "twice"); }
static void did_shot(const char *name) { shot(name); if (moves) fprintf(moves, "%s %s\n", name, last_move); }
#define press did_press
#define key did_key
#define turn did_turn
#define glo_twice did_twice
#define shot did_shot
static const char *const kit_paths[3] = {"kits/Empire Breaks - Bank Kit.fm1s", "kits/Dusty Machines - SDX.fm1s",
                                         "kits/8_bit Machines - CR78.fm1s"};
static uint8_t kit_file[3][GROOVE_SAMPLE_BYTES];

static void snap(const char *name) { wait_ms(250); shot(name); }      /* after a rebuild settles */
static void rest(void) { wait_ms(1700); }                             /* notices gone */
static void groove_back(void) { gen_play_edit(GEN_PLAY_GROOVE, 41 - (int)gen_play.value[GEN_PLAY_GROOVE]); wait_ms(30); }
static void hold(unsigned k, int down) { sim_control(1, k, down); wait_ms(40); if (down) note(key_name[k], "hold"); }
static void tap(unsigned k) { hold(k, 1); hold(k, 0); note(key_name[k], "press"); }

/* The notes a hand's key sent since `locals` was last cleared: a hand plays at 100. */
static unsigned by_hand(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < locals; ++i) n += (local[i].status & 0xf0) == 0x90 && local[i].b == 100;
    return n;
}

/* The engine's demo bank with every slot cut to `most` 228-byte chunks. */
static unsigned bank_cut(unsigned most, uint8_t *out)
{
    const uint8_t *in = sim_flash() + GROOVE_SAMPLE_OFFSET;
    memcpy(out, in, 512);
    uint32_t *head = (uint32_t *)out, at = 512;
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t *e = head + 8 + i * 7, from = e[0];        /* offset, frames, bytes, name[16] */
        if (e[2] > most * 228) { e[2] = most * 228; e[1] = most * 320; }
        e[0] = at;
        memcpy(out + at, in + from, e[2]);
        at += e[2];
    }
    head[2] = at;
    head[3] = head[4] = 0;
    head[3] = ~groove_crc32(~0U, out, at);
    return at;
}

int main(int argc, char **argv)
{
    folder = argc > 1 ? argv[1] : ".";
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320U ^ c >> 1 : c >> 1;
        crc_table[i] = c;
    }
    boot(1);
    for (unsigned k = 0; k < 3; ++k) {
        FILE *f = fopen(kit_paths[k], "rb");
        size_t n = f ? fread(kit_file[k], 1, sizeof kit_file[k], f) : bank_cut(20 + k, kit_file[k]);
        if (f) fclose(f);
        printf("     %s: %zu bytes\n", f ? kit_paths[k] : "the demo kit, cut", n);
    }
    wait_ms(1000);
    const uint8_t *kits[3] = {kit_file[0], kit_file[1], kit_file[2]};
    const char *names[3] = {"BANK KIT", "SDX", "CR78"};
    unsigned total = library_build(kits, 3, names);
    check(total <= GROOVE_SAMPLE_LIMIT && load_library(total) == 0 && groove_samples_kits() == 3, "three kits load");

    /* ---- the starting point ---- */
    press(HOME);
    press(EDIT);
    turn(PRESETS, -20);             /* the first kit */
    press(HOME);
    turn(PRESETS, 41 - gen_play.value[GEN_PLAY_GROOVE]);
    turn(ALGORITHM, 2 - gen_play.value[GEN_PLAY_FEEL]);
    groove_tempo_edit(120 - (int)groove_tempo_current());
    rest();
    int clean = gen_play.value[GEN_PLAY_GROOVE] == 41 && gen_play.value[GEN_PLAY_FEEL] == 2 && groove_tempo_current() == 120 &&
                gen_play.sound == GEN_SOUND_KIT && groove_samples_kit() == 0;
    for (unsigned d = 0; d < GEN_DRUMS; ++d)
        clean &= !gen_play.value[GEN_PLAY_TAKE + d] && gen_play.value[GEN_PLAY_DENSITY + d] == GEN_DENS_PLAYED &&
                 !gen_play.value[GEN_PLAY_MUTE + d];
    check(clean, "groove 42, Loose, 120, ORIG, As played, nothing muted, BANK KIT");
    char where[512];
    snprintf(where, sizeof where, "%s/moves.txt", folder);
    moves = fopen(where, "w");
    check(!!moves, "moves.txt opens");
    press(HOME); rest();
    shot("gen");

    /* ---- GEN ---- */
    turn(PRESETS, 1); snap("gen-groove"); turn(PRESETS, -1); rest();
    press(LFO); snap("gen-jump");
    check(gen_play.value[GEN_PLAY_GROOVE] == 51, "LFO: 10 grooves on");
    press(ENV); rest(); shot("gen");
    check(gen_play.value[GEN_PLAY_GROOVE] == 41, "ENV: 10 back");
    press(ARP); snap("gen-random");             /* another groove, the engine's own dice */
    check(gen_play.value[GEN_PLAY_GROOVE] != 41, "ARP: another groove");
    groove_back(); rest();
    turn(ALGORITHM, 1); snap("gen-feel"); turn(ALGORITHM, -1); rest();
    turn(SELECT, 1); snap("gen-tempo"); turn(SELECT, -1); rest();
    static const unsigned knobs[4] = {K1, K2, K3, K4};
    char name[32];
    for (unsigned d = 0; d < 4; ++d) { turn(knobs[d], 1); snprintf(name, sizeof name, "gen-take%u", d + 1); snap(name); }
    check(gen_play.value[GEN_PLAY_TAKE] == 1 && gen_play.value[GEN_PLAY_TAKE + 3] == 1, "every take T1");
    for (unsigned d = 0; d < 4; ++d) turn(knobs[d], -1);
    rest();
    press(OCT_UP); snap("gen-dens0");
    for (unsigned d = 0; d < 4; ++d) { turn(knobs[d], 1); snprintf(name, sizeof name, "gen-dens%u", d + 1); snap(name); }
    check(gen_play.value[GEN_PLAY_DENSITY] == GEN_DENS_PLAYED + 1, "every density Busy");
    for (unsigned d = 0; d < 4; ++d) turn(knobs[d], -1);
    press(OCT_DOWN); rest();
    for (unsigned d = 0; d < 4; ++d) { key(mute_keys[d]); snprintf(name, sizeof name, "gen-mute%u", d + 1); snap(name); }
    check(gen_play.value[GEN_PLAY_MUTE] && gen_play.value[GEN_PLAY_MUTE + 3], "every drum muted");
    for (unsigned d = 0; d < 4; ++d) key(mute_keys[d]);
    check(!gen_play.value[GEN_PLAY_MUTE] && !gen_play.value[GEN_PLAY_MUTE + 3], "and back");
    rest();

    /* ---- KIT ---- */
    press(EDIT); press(OCT_DOWN);
    turn(PRESETS, 1); rest(); shot("kit-sdx");
    turn(PRESETS, 1); snap("kit-cr78");
    check(groove_samples_kit() == 2, "PRESETS: SDX, then CR78");
    turn(PRESETS, -2); rest();
    key(4); rest(); shot("kit-snare");          /* the SNARE key picks its row */
    turn(SELECT, 1); snap("kit-ghsnare");
    turn(K1, 1); snap("kit-tune");
    turn(K2, -1); snap("kit-level");
    turn(K3, -1); snap("kit-len");
    turn(K4, 1); snap("kit-pan");
    rest();
    press(OCT_UP); snap("kit-sends");
    turn(K1, 1); snap("kit-rev");
    turn(K2, 1); snap("kit-dly");
    turn(K3, 1); snap("kit-choke");
    press(OCT_DOWN); rest(); shot("kit-edited");
    glo_twice(); shot("kit-reset");
    rest();

    /* ---- FX ---- */
    press(FX); rest(); shot("fx");
    static const char *const fx_shots[4] = {"fx-rev", "fx-dly", "fx-fdbk", "fx-return"};
    for (unsigned d = 0; d < 4; ++d) { turn(knobs[d], 1); snap(fx_shots[d]); }
    for (unsigned d = 0; d < 4; ++d) turn(knobs[d], -1);
    rest();
    turn(SELECT, -1); snap("fx-sync"); turn(SELECT, 1); rest();     /* ON is the top stop */
    turn(ALGORITHM, 1); snap("fx-clock"); turn(ALGORITHM, -1); snap("fx"); rest();
    turn(PRESETS, 1); snap("fx-timing"); turn(PRESETS, -1); rest();

    /* ---- every screen ---- */
    press(HOME); rest(); shot("gen-stopped");
    press(PLAY);
    for (unsigned i = 0; i < 2000 && gen_play.step != 16; ++i) wait_ms(3);
    shot("gen-playing");
    press(HOME); key(mute_keys[0]);             /* his kick muted, and one played by hand */
    for (unsigned i = 0; i < 2000 && gen_play.step != 15; ++i) wait_ms(3);
    for (unsigned i = 0; i < 2000 && gen_play.step != 16; ++i) wait_ms(3);
    note(key_name[mute_keys[0]], "press"); shot("gen-own");
    check(gen_play.value[GEN_PLAY_MUTE], "his kick is muted");
    locals = 0; key(0);
    check(gen_play.step >= 0 && by_hand() == 1, "KICK sounds by hand while his kick is muted");
    key(mute_keys[0]);
    rest();
    for (unsigned i = 0; i < 2000 && gen_play.step != 16; ++i) wait_ms(3);
    note(key_name[mute_keys[0]], "press"); shot("gen-playing");
    check(!gen_play.value[GEN_PLAY_MUTE], "and unmuted again");
    press(PLAY); rest(); shot("gen-stopped");
    locals = 0; key(0); key(7); key(4);                     /* stopped: KICK, CL HAT and SNARE still play */
    check(gen_play.step < 0 && by_hand() == 3, "stopped, the keys still play");
    for (unsigned i = 0; i < 4; ++i) { sim_control(0, SEQ, 1); sim_control(0, SEQ, 0); wait_ms(600); }
    wait_ms(1); note("seq", "tap"); shot("gen-tap");
    printf("     tapped to %u BPM\n", groove_tempo_current());
    groove_tempo_edit(120 - (int)groove_tempo_current());
    rest(); shot("gen-unsaved");
    press(SAVE); snap("gen-saved");
    rest();
    press(EDIT); key(12); rest(); shot("kit-keys");     /* EXTRA picked, so the first key moves it */
    static const unsigned parts[8] = {0, 2, 4, 6, 7, 9, 11, 12};
    for (unsigned p = 0; p < 8; ++p) { key(parts[p]); snprintf(name, sizeof name, "kit-key%u", p + 1); snap(name); }
    rest();

    /* ---- punch-in ---- */
    press(HOME); rest(); shot("gen-fx");
    for (unsigned e = 0; e < 14; ++e) {
        hold(13 + e, 1); wait_ms(400);
        snprintf(name, sizeof name, "gen-fx%02u", e + 2); shot(name);
        hold(13 + e, 0); wait_ms(600);
    }
    hold(10, 1);                                /* Hold down, then Phaser, Cassette and Echo: three stacked */
    tap(23); tap(21); tap(18);
    hold(10, 0); snap("gen-stacked");
    key(10); rest();                                                         /* Hold alone clears them */
    hold(22, 1); turn(K4, 1); wait_ms(60); shot("gen-crush"); hold(22, 0); rest();
    hold(16, 1); turn(K3, 1); wait_ms(60); shot("gen-spin"); hold(16, 0); rest();
    press(FX); rest(); shot("fx-wet");
    glo_twice(); shot("fx-wet-reset");
    rest();
    press(HOME); rest();
    int was = gen_play.value[GEN_PLAY_GROOVE];
    sel_twice(); snap("gen-over");
    check(gen_play.value[GEN_PLAY_GROOVE] != was && !gen_play.value[GEN_PLAY_FEEL] && !gen_play.value[GEN_PLAY_TAKE], "SEL twice: another groove, from the start");
    fclose(moves);
    printf("%s\n", failures ? "FAILED" : "all drawn");
    return failures != 0;
}
