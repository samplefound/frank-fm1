/* Drives the browser engine (web/engine/Simulator.c) through Frank × FM-1's screens the way
 * hands would on the unit, writes each screen as a PNG at 1x and 3x, and checks what the
 * firmware does along the way: see run.sh. The groove is the beta 3 mockup's: groove 42, snare
 * take 3 at Busy, Feel Loose, Ghosts muted. Exits 1 if any check fails. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "instrument.h"
#include "gen_play.h"
#include "drum808.h"
#include "punch.h"

const float *sim_render(void);
const uint16_t *sim_pixels(void);
uint8_t *sim_flash(void);
uint8_t *sim_file(void);
uint32_t sim_flash_revision(void);
void sim_midi_capture(unsigned enable);
void sim_midi_ports(unsigned ready, unsigned busy);
unsigned sim_midi_output(void);
void sim_boot(unsigned clear);
void sim_control(unsigned kind, unsigned index, int value);
int sim_sample_bank(unsigned bytes);
int sim_export(void);
int sim_import(unsigned bytes);
void groove_screen_web_fine(unsigned fine);
int groove_screen_web_notice(unsigned i);
const char *groove_screen_web_notice_text(void);
unsigned groove_screen_web_fit(const char **last, unsigned i);

enum { OCT_DOWN, OCT_UP, FX, SEL, EDIT = 6, GLO = 7, HOME = 8, SAVE = 9, ENV = 4, LFO = 5, ARP = 10, PLAY = 12 };
enum { SELECT, ALGORITHM, K1, K2, K3, K4, PRESETS };
enum { INK = 0xf79f, BG = 0x0842, ROW = 0x3148, RECORD_B = GROOVE_LIBRARY_OFFSET + 4096,
       KICK = 0xfbed, SNARE = 0x957f, HATS = 0xa70d, GHOSTS = 0xe4de, PLUM = 0x3087, COILS = 0xe4de,
       SF_GROUND = 0x3185, SF_PAPER = 0xef7c, SF_PAD = 0xfc36, SF_QUIET = 0xb5d6, SF_HAIR = 0x632c };
static const char *folder;
static int failures;

/* ---- What the firmware asks of the engine, counted on the way through ---- */
void sim_real_pause(void);
int sim_real_midi_post(const uint8_t *data, size_t bytes);
void sim_real_ble_get_status(struct fm1_ble_status *value);
int sim_real_flash_write(uint32_t at, const void *data, size_t bytes);
int sim_real_flash_read(uint32_t at, void *data, size_t bytes);
int sim_real_flash_erase(uint32_t at);
int sim_real_role_set(unsigned t, unsigned role);
int sim_real_source_set(unsigned t, unsigned type);
int sim_real_midi_local(const uint8_t *m, size_t n);
static unsigned long gate_takes, cc10_posts, cc10_local, role_sets, normal_off_tracks, source_sets;
static uint8_t cc10_value[16];      /* the last pan posted on each channel */
static unsigned ble_linked, flash_fails, flash_writes;
static uint32_t read_fails_at = ~0U, read_busy_at = ~0U;     /* busy once, then reads */
static uint32_t erase_busy_at = ~0U;                         /* busy once, then erases */
static unsigned erase_counting, erases, erases_outside;      /* erases while counting, and those past the bank */
static unsigned kits_write_fails;
static struct { uint8_t status, a, b; } local[4096];
static unsigned locals;
void fm1_web_pause(void) { ++gate_takes; sim_real_pause(); }
int fm1_midi_post(const uint8_t *m, size_t n)
{
    if (n == 3 && (m[0] & 0xf0) == 0xb0 && m[1] == 10) { ++cc10_posts; cc10_value[m[0] & 15] = m[2]; }
    return sim_real_midi_post(m, n);
}
int groove_midi_local(const uint8_t *m, size_t n)
{
    if (n == 3 && (m[0] & 0xf0) == 0xb0 && m[1] == 10) ++cc10_local;
    if (locals < 4096) { local[locals].status = m[0]; local[locals].a = n > 1 ? m[1] : 0; local[locals++].b = n > 2 ? m[2] : 0; }
    return sim_real_midi_local(m, n);
}
void fm1_ble_get_status(struct fm1_ble_status *value)
{
    sim_real_ble_get_status(value);
    if (ble_linked) value->state = FM1_BLE_READY;
}
int fm1_flash_write(uint32_t at, const void *data, size_t bytes)
{
    ++flash_writes;
    if (flash_fails && at >= GROOVE_LIBRARY_OFFSET && at < GROOVE_TUNING_OFFSET) return FM1_FLASH_IO;
    if (kits_write_fails && at >= GROOVE_LIBRARY_OFFSET + 2 * 4096 && at < GROOVE_TUNING_OFFSET) return FM1_FLASH_IO;
    return sim_real_flash_write(at, data, bytes);
}
int fm1_flash_read(uint32_t at, void *data, size_t bytes)
{
    if (at == read_busy_at) { read_busy_at = ~0U; return FM1_FLASH_BUSY; }
    return at == read_fails_at ? FM1_FLASH_IO : sim_real_flash_read(at, data, bytes);
}
int fm1_flash_erase(uint32_t at)
{
    if (at == erase_busy_at) { erase_busy_at = ~0U; return FM1_FLASH_BUSY; }
    if (erase_counting) {
        ++erases;
        if (at < GROOVE_SAMPLE_OFFSET || at >= GROOVE_SAMPLE_OFFSET + GROOVE_SAMPLE_LIMIT) ++erases_outside;
    }
    return sim_real_flash_erase(at);
}
int groove_track_role_set(unsigned t, unsigned role)
{
    unsigned before = groove_track_role(t);
    int r = sim_real_role_set(t, role);
    if (before != role) {
        ++role_sets;
        if (role == GROOVE_TRACK_NORMAL && t >= 4 && t <= 6) normal_off_tracks |= 1U << t;
    }
    return r;
}
int groove_source_set(unsigned t, unsigned type)
{
    if (groove_source_type(t) != type) ++source_sets;
    return sim_real_source_set(t, type);
}

/* ---- Hands ---- */
/* One block is 128 frames at 44.1 kHz; the engine runs a control pass every 10 ms of them. */
static void wait_ms(unsigned ms) { for (unsigned i = 0; i < ms * 441U / 1280U + 1U; ++i) sim_render(); }
static void press(unsigned button) { sim_control(0, button, 1); sim_control(0, button, 0); wait_ms(30); }
static void key(unsigned k) { sim_control(1, k, 1); wait_ms(20); sim_control(1, k, 0); wait_ms(30); }
static void turn(unsigned encoder, int detents) { sim_control(2, encoder, detents); wait_ms(30); }
static void boot(unsigned clear) { sim_boot(clear); groove_screen_web_fine(1); wait_ms(1500); }

/* ---- PNG ---- */
static uint32_t crc_table[256];
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)
{
    while (n--) c = crc_table[(c ^ *p++) & 255] ^ c >> 8;
    return c;
}
static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n)
{
    uint8_t head[8] = {n >> 24, n >> 16, n >> 8, n, type[0], type[1], type[2], type[3]};
    fwrite(head, 1, 8, f);
    if (n) fwrite(data, 1, n, f);
    uint32_t c = ~crc(crc(~0U, head + 4, 4), data, n);
    uint8_t tail[4] = {c >> 24, c >> 16, c >> 8, c};
    fwrite(tail, 1, 4, f);
}
/* An RGB PNG with stored (uncompressed) deflate blocks: no zlib needed. */
static void png(const char *name, unsigned scale)
{
    const uint16_t *pixels = sim_pixels();
    unsigned w = 240 * scale, row = 1 + 3 * w;
    size_t raw = (size_t)row * w, blocks = (raw + 65534) / 65535;
    uint8_t *image = malloc(raw), *z = malloc(raw + blocks * 5 + 6);
    for (unsigned y = 0; y < w; ++y) {
        image[(size_t)y * row] = 0;
        for (unsigned x = 0; x < w; ++x) {
            uint16_t c = pixels[(y / scale) * 240 + x / scale];
            uint8_t *p = image + (size_t)y * row + 1 + 3 * x;
            p[0] = (uint8_t)((c >> 11) * 255 / 31);
            p[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
            p[2] = (uint8_t)((c & 31) * 255 / 31);
        }
    }
    size_t at = 0, done = 0;
    z[at++] = 0x78; z[at++] = 1;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw; ++i) { a = (a + image[i]) % 65521; b = (b + a) % 65521; }
    while (done < raw) {
        size_t n = raw - done > 65535 ? 65535 : raw - done;
        z[at++] = done + n == raw;
        z[at++] = (uint8_t)n; z[at++] = (uint8_t)(n >> 8);
        z[at++] = (uint8_t)~n; z[at++] = (uint8_t)(~n >> 8);
        memcpy(z + at, image + done, n);
        at += n; done += n;
    }
    uint32_t adler = b << 16 | a;
    z[at++] = adler >> 24; z[at++] = adler >> 16; z[at++] = adler >> 8; z[at++] = adler;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s%s.png", folder, name, scale == 1 ? "" : "@3x");
    FILE *f = fopen(path, "wb");
    if (!f) { printf("FAIL cannot write %s\n", path); ++failures; free(image); free(z); return; }
    static const uint8_t magic[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    uint8_t header[13] = {0, 0, w >> 8, w & 255, 0, 0, w >> 8, w & 255, 8, 2, 0, 0, 0};
    fwrite(magic, 1, 8, f);
    chunk(f, "IHDR", header, 13);
    chunk(f, "IDAT", z, (uint32_t)at);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(image); free(z);
}
static void shot(const char *name)
{
    wait_ms(60);            /* a draw and the bands it damaged */
    png(name, 1);
    png(name, 3);
    printf("     wrote %s/%s.png and @3x\n", folder, name);
}
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}
/* The header's "*": any ink between the transport mark and the tabs. */
static unsigned star_shown(void)
{
    const uint16_t *p = sim_pixels();
    for (unsigned y = 0; y < 28; ++y)
        for (unsigned x = 98; x < 114; ++x)
            if (p[y * 240 + x] != p[0]) return 1;
    return 0;
}

/* ---- KIT values that must never blank ---- */
static unsigned value_samples, value_blanks;
static void one_pass(void) { for (int i = 0; i < 4; ++i) sim_render(); }    /* 11.6 ms: a control pass */
/* Pixels in a box that are neither the page's background nor the selected row's. */
static unsigned ink(unsigned x0, unsigned y0, unsigned x1, unsigned y1)
{
    const uint16_t *p = sim_pixels();
    unsigned n = 0;
    for (unsigned y = y0; y < y1; ++y)
        for (unsigned x = x0; x < x1; ++x) n += p[y * 240 + x] != BG && p[y * 240 + x] != ROW &&
                                                 p[y * 240 + x] != PLUM && p[y * 240 + x] != SF_GROUND;
    return n;
}
/* Whether the whole screen holds nothing but these colors, and how many pixels one of them has. */
static unsigned only_colors(const uint16_t *colors, unsigned n)
{
    const uint16_t *p = sim_pixels();
    for (unsigned i = 0, k; i < 240 * 240; ++i) {
        for (k = 0; k < n && colors[k] != p[i]; ++k) {}
        if (k == n) return 0;
    }
    return 1;
}
static unsigned pixels_of(uint16_t color)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 240 * 240; ++i) n += sim_pixels()[i] == color;
    return n;
}
/* What the LCD shows now for the knob in strip column col: its value there, under the strip's
 * label, and the selected row's cell in the table column of the same order. */
static void values_drawn(unsigned col, unsigned row)
{
    unsigned x = 6 + 58 * col, cell_x = 94 + 36 * col, y = 50 + 17 * row;
    ++value_samples;
    if (!ink(x, 214, x + 58, 236) || !ink(cell_x, y, cell_x + 30, y + 14)) ++value_blanks;
}
/* A steady turn, one detent a pass for ten passes each way, the LCD read after every pass. */
static void knob_sweep(unsigned encoder, unsigned col, unsigned row, int first)
{
    for (int d = 0; d < 20; ++d) {
        sim_control(2, encoder, d < 10 ? first : -first);
        values_drawn(col, row);
        one_pass(); values_drawn(col, row);
        one_pass(); values_drawn(col, row);
    }
}
/* A button pressed on KIT, the LCD read on each of its passes and ten more. */
static void press_watching(unsigned button, unsigned col, unsigned row)
{
    sim_control(0, button, 1); values_drawn(col, row);
    sim_control(0, button, 0); values_drawn(col, row);
    for (int i = 0; i < 10; ++i) { one_pass(); values_drawn(col, row); }
}

/* ---- Flash ---- */
/* Stale pixels: what the passes painted, compared with a full repaint of the same page once
 * notices are gone. A part whose box misses some of what it draws leaves pixels behind that
 * nothing else here sees. The transport must be stopped, or the playhead moves between the two. */
int groove_screen_open(unsigned target);
void groove_screen_snapshot(uint8_t state[8]);
static const unsigned mute_keys[4] = {1, 3, 5, 8};          /* the keys marked OP1 to OP4 */
static unsigned stale_after(const char *where)
{
    static uint16_t painted[240 * 240];
    wait_ms(3000);
    memcpy(painted, sim_pixels(), sizeof painted);
    uint8_t state[8];
    groove_screen_snapshot(state);
    groove_screen_open(state[1]);
    for (int i = 0; i < 20; ++i) one_pass();
    const uint16_t *p = sim_pixels();
    unsigned n = 0, x0 = 240, x1 = 0, y0 = 240, y1 = 0;
    for (unsigned y = 0; y < 240; ++y)
        for (unsigned x = 0; x < 240; ++x)
            if (p[y * 240 + x] != painted[y * 240 + x]) {
                ++n;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (n && where) printf("     (%s: %u stale pixels in x %u..%u, y %u..%u)\n", where, n, x0, x1, y0, y1);
    return n;
}
static uint32_t word(uint32_t at) { uint32_t v; memcpy(&v, sim_flash() + at, 4); return v; }
static int record_groove(uint32_t at) { return (int8_t)sim_flash()[at + 16]; }
static unsigned record_sequence(uint32_t at) { return word(at) == 0x52474d46U ? word(at + 8) : 0; }
/* The demo bank without one slot's sample, rebuilt the way samples.c checks a bank. */
static unsigned bank_without(unsigned slot, uint8_t *out)
{
    const uint8_t *in = sim_flash() + GROOVE_SAMPLE_OFFSET;
    uint32_t total = word(GROOVE_SAMPLE_OFFSET + 8);
    memcpy(out, in, 512);
    uint32_t *head = (uint32_t *)out, cut_at = 0, cut = 0;
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t *e = head + 8 + i * 7;      /* offset, frames, bytes, name[16] */
        if (i == slot) { cut_at = e[0]; cut = e[2]; e[1] = e[2] = 0; memset(e + 3, 0, 16); }
        else if (i > slot) e[0] -= cut;
    }
    memcpy(out + 512, in + 512, cut_at - 512);
    memcpy(out + cut_at, in + cut_at + cut, total - cut_at - cut);
    head[2] = total - cut;
    head[3] = head[4] = 0;
    head[3] = ~groove_crc32(~0U, out, head[2]);
    return head[2];
}
/* A bank with one slot longer by some 228-byte chunks, its own chunks again, rebuilt the same way. */
static unsigned bank_longer(const uint8_t *in, unsigned slot, unsigned extra, uint8_t *out)
{
    memcpy(out, in, 512);
    uint32_t *head = (uint32_t *)out, at = 512;
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t *e = head + 8 + i * 7;      /* offset, frames, bytes, name[16] */
        uint32_t from = e[0], bytes = e[2];
        e[0] = at;
        memcpy(out + at, in + from, bytes);
        at += bytes;
        if (i == slot && bytes) {
            for (unsigned c = 0; c < extra; ++c, at += 228)
                memcpy(out + at, in + from + c % (bytes / 228) * 228, 228);
            e[1] += extra * 320;
            e[2] += extra * 228;
        }
    }
    head[2] = at;
    head[3] = head[4] = 0;
    head[3] = ~groove_crc32(~0U, out, at);
    return at;
}

/* ---- What GLO's reset covers: the kit's eight parts and four tracks, or the 808's drums and track ---- */
static const uint8_t reset_slots[8] = {GEN_SLOT_KICK, GEN_SLOT_GHOST_KICK, GEN_SLOT_SNARE, GEN_SLOT_GHOST_SNARE,
                                       GEN_SLOT_CLOSED_HAT, GEN_SLOT_OPEN_HAT, GEN_SLOT_PEDAL_HAT, GEN_SLOT_EXTRA};
struct sound_state { uint8_t tone[GROOVE_DRUMS + 1][GROOVE_TONE_PARAMS], sends[4][2], volume[4], pan[4]; };
static void sound_state(unsigned kit, struct sound_state *s)
{
    memset(s, 0, sizeof *s);
    for (unsigned i = 0; i < (kit ? 8U : GROOVE_DRUMS + 1U); ++i) {
        unsigned part = kit ? reset_slots[i] : i;
        groove_tone_copy(kit ? GEN_SLOT_TRACK[part] : GEN_TRACK_808, part, s->tone[i]);
    }
    for (unsigned t = 0; t < (kit ? 4U : 1U); ++t) {
        unsigned track = kit ? t : GEN_TRACK_808;
        struct groove_view v = {0};
        groove_get_view(track, 0, &v);
        groove_sends_get(track, s->sends[t]);
        s->volume[t] = v.volume;
        if (kit) s->pan[t] = cc10_value[groove_midi_input_channel(t)];
    }
}
/* ---- The intro's clock: milliseconds since sim_boot started it ---- */
uint32_t fm1_millis(void);
static uint32_t intro_start;
static void intro_until(unsigned t) { while (fm1_millis() - intro_start < t) sim_render(); }
static void intro_boot(void) { sim_boot(2); groove_screen_web_fine(1); intro_start = 0; }
static unsigned pixel(unsigned x, unsigned y) { return sim_pixels()[y * 240 + x]; }
/* The GEN tab's chip, lit on GENERATE's page and on no other. */
static unsigned gen_tab_shown(void) { return pixel(131, 3) == INK; }
/* A part's parameter, found by its name. */
static unsigned param_index(unsigned track, unsigned part, const char *name)
{
    for (unsigned p = 0; p < groove_tone_count(track, part); ++p)
        if (!strcmp(groove_tone_parameter(track, part, p)->name, name)) return p;
    return GROOVE_TONE_PARAMS;
}
/* A double press, clear of any press before it. */
static void glo_twice(void) { wait_ms(600); press(GLO); press(GLO); wait_ms(100); }
/* The six wet amounts 1.2 kept (punch.h's PUNCH_WET_EFFECT), read through the knobs. */
static void punch_wet_get(uint8_t w[PUNCH_WETS])
{
    struct punch_knobs k; punch_knobs_get(&k);
    for (unsigned i = 0; i < PUNCH_WETS; ++i) w[i] = k.k4[PUNCH_WET_EFFECT[i]];
}
static unsigned at_defaults(unsigned kit, const struct sound_state *s)
{
    unsigned ok = 1;
    for (unsigned i = 0; i < (kit ? 8U : GROOVE_DRUMS + 1U); ++i) {
        unsigned part = kit ? reset_slots[i] : i, track = kit ? GEN_SLOT_TRACK[part] : GEN_TRACK_808;
        for (unsigned p = 0; p < groove_tone_count(track, part); ++p) {
            const fm1_param_t *d = groove_tone_parameter(track, part, p);
            unsigned hat_choke = kit && !strcmp(d->name, "Choke") && (part == GEN_SLOT_CLOSED_HAT || part == GEN_SLOT_OPEN_HAT);
            ok &= s->tone[i][p] == (hat_choke ? 1 : d->def);
        }
    }
    for (unsigned t = 0; t < (kit ? 4U : 1U); ++t)
        ok &= !s->sends[t][0] && !s->sends[t][1] && s->volume[t] == 100 && (!kit || s->pan[t] == 64);
    return ok;
}

/* ---- Several kits in one bank: kit 1 an ordinary bank, an index after it, then the others ---- */
static uint8_t library[GROOVE_SAMPLE_BYTES];
static unsigned library_build(const uint8_t *const bank[], unsigned n, const char *const names[])
{
    uint32_t first, first_crc, at;
    memcpy(&first, bank[0] + 8, 4);
    memcpy(&first_crc, bank[0] + 12, 4);
    memcpy(library, bank[0], first);
    uint32_t *index = (uint32_t *)(library + first);
    memset(index, 0, 288);
    at = first + 288;
    for (unsigned k = 0; k < n; ++k) {
        uint32_t bytes;
        memcpy(&bytes, bank[k] + 8, 4);
        if (k) {
            memcpy(library + at, bank[k], bytes);
            index[8 + 4 * k] = at;
            at += bytes;
        }
        strncpy((char *)&index[9 + 4 * k], names[k], 12);
    }
    index[0] = 0x4c314d46U; index[1] = 1; index[2] = at; index[4] = first_crc; index[5] = n;
    index[3] = ~groove_crc32(~0U, index, 288);
    return at;
}
/* The index again after an edit to it: its CRC over itself. */
static void library_reseal(void)
{
    uint32_t first, *index;
    memcpy(&first, library + 8, 4);
    index = (uint32_t *)(library + first);
    index[3] = 0;
    index[3] = ~groove_crc32(~0U, index, 288);
}
static unsigned blank(uint32_t at, unsigned n)
{
    for (unsigned i = 0; i < n; ++i)
        if (sim_flash()[at + i] != 0xff) return 0;
    return 1;
}
static int load_library(unsigned bytes)
{
    memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, library, bytes);
    int r = sim_sample_bank(bytes);
    wait_ms(60);
    return r;
}
/* Through the transfer, as the kit page writes a bank: begin, 128 bytes at a time, finish. */
static int write_bank(const uint8_t *bank, unsigned bytes)
{
    int r = groove_samples_begin(bytes);
    for (unsigned at = 0; !r && at < bytes; at += 128)
        r = groove_samples_write(at, bank + at, bytes - at < 128 ? bytes - at : 128);
    if (!r) r = groove_samples_finish();
    wait_ms(60);
    return r;
}
static unsigned tune_of(unsigned slot)
{
    uint8_t v[GROOVE_TONE_PARAMS];
    groove_tone_copy(GEN_SLOT_TRACK[slot], slot, v);
    return v[param_index(GEN_SLOT_TRACK[slot], slot, "Tune")];
}
static void kit_library(const uint8_t *demo)
{
    printf("-- several kits\n");
    static uint8_t a[GROOVE_SAMPLE_BYTES], b[GROOVE_SAMPLE_BYTES], c[GROOVE_SAMPLE_BYTES], back[GROOVE_SAMPLE_BYTES];
    uint32_t a_bytes;
    memcpy(&a_bytes, demo + 8, 4);
    memcpy(a, demo, a_bytes);
    memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, a, a_bytes);
    sim_sample_bank(a_bytes);
    unsigned b_bytes = bank_without(GEN_SLOT_SNARE, b), c_bytes = bank_without(GEN_SLOT_CLOSED_HAT, c);
    /* The demo bank fills most of the bank, so B and C are cut down to their kick and hats. */
    static const unsigned cut[] = {GEN_SLOT_GHOST_SNARE, GEN_SLOT_GHOST_KICK, GEN_SLOT_PEDAL_HAT, GEN_SLOT_EXTRA, GEN_SLOT_OPEN_HAT};
    for (unsigned i = 0; i < sizeof cut / sizeof cut[0]; ++i) {
        memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, b, b_bytes);
        b_bytes = bank_without(cut[i], b);
        memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, c, c_bytes);
        c_bytes = bank_without(cut[i], c);
    }
    printf("     (kit A %u bytes, B %u, C %u)\n", a_bytes, b_bytes, c_bytes);
    const uint8_t *abc[3] = {a, b, c}, *cab[3] = {c, a, b}, *ac[2] = {a, c};
    const char *names[3] = {"Bank Kit", "909 CLEAN", "ATARI 2600"}, *names_cab[3] = {"ATARI 2600", "Bank Kit", "909 CLEAN"};
    uint32_t id_a, id_b, id_c;
    memcpy(&id_a, a + 12, 4); memcpy(&id_b, b + 12, 4); memcpy(&id_c, c + 12, 4);

    /* Read at boot */
    unsigned total = library_build(abc, 3, names);
    check(total <= GROOVE_SAMPLE_LIMIT && load_library(total) == 0 && groove_samples_kits() == 3 &&
          groove_samples_bytes() == total, "a bank of three kits loads at boot as three kits");
    check(groove_samples_size() == a_bytes && !memcmp(sim_flash() + GROOVE_SAMPLE_OFFSET, a, a_bytes),
          "and M-VAVE's tools see kit 1 alone, an ordinary bank, byte for byte");
    check(groove_samples_kit_id(0) == id_a && groove_samples_kit_id(1) == id_b && groove_samples_kit_id(2) == id_c &&
          !strcmp(groove_samples_kit_name(0), "Bank Kit") && !strcmp(groove_samples_kit_name(2), "ATARI 2600"),
          "each kit goes by its own CRC and its name");

    /* PRESETS through the kits, then the 808 */
    press(HOME);                        /* the intro the last section left running ends, nothing else */
    press(EDIT);
    press(OCT_DOWN);
    turn(PRESETS, -20);
    check(gen_play.sound == GEN_SOUND_KIT && groove_samples_kit() == 0, "PRESETS left: the first kit");
    shot("kit_library_first");      /* SOUND BANK KIT 1/4, the line Frank × FM-1's page quotes */
    turn(PRESETS, 1);
    check(groove_samples_kit() == 1 && !groove_samples_frames(GEN_SLOT_SNARE) && groove_samples_frames(GEN_SLOT_KICK) &&
          gen_play_slot(GEN_SLOT_SNARE) != GEN_SLOT_SNARE, "PRESETS right: the second kit plays, its empty snare falling back");
    shot("kit_library");
    turn(PRESETS, 1);
    unsigned third = groove_samples_kit() == 2 && gen_play.sound == GEN_SOUND_KIT;
    turn(PRESETS, 1);
    unsigned the_808 = gen_play.sound == GEN_SOUND_808 && groove_samples_kit() == 2;
    turn(PRESETS, 3);
    the_808 &= gen_play.sound == GEN_SOUND_808;
    turn(PRESETS, -1);
    check(third && the_808 && gen_play.sound == GEN_SOUND_KIT && groove_samples_kit() == 2,
          "the third kit, then the 808 and no further, then back to the third");
    press(HOME);
    shot("generate_library");
    press(EDIT);
    struct sound_state drums_before, drums_after;
    turn(PRESETS, -5);
    turn(PRESETS, 3);                   /* the 808 */
    groove_tone_edit(GEN_TRACK_808, D8_SD, param_index(GEN_TRACK_808, D8_SD, "Level"), -9);
    wait_ms(60);
    sound_state(0, &drums_before);
    glo_twice();
    turn(PRESETS, -1);                  /* the third kit: a switch */
    turn(PRESETS, 1);
    glo_twice();
    sound_state(0, &drums_after);
    check(!memcmp(&drums_before, &drums_after, sizeof drums_after), "an 808 reset's undo outlasts a kit switch");

    /* Each kit keeps its own values */
    struct sound_state on_a, on_b, now;
    turn(PRESETS, -5);
    groove_tone_edit(GEN_TRACK_SNARE, GEN_SLOT_SNARE, param_index(GEN_TRACK_SNARE, GEN_SLOT_SNARE, "Tune"), 3);
    turn(SELECT, -8);
    turn(K4, -6);                       /* the kick's pan */
    wait_ms(60);
    sound_state(1, &on_a);
    unsigned a_tune = tune_of(GEN_SLOT_SNARE);
    turn(PRESETS, 1);
    sound_state(1, &now);
    check(at_defaults(1, &now), "the second kit, never played before: every value at its default");
    groove_tone_edit(GEN_TRACK_KICK, GEN_SLOT_KICK, param_index(GEN_TRACK_KICK, GEN_SLOT_KICK, "Level"), -10);
    groove_sends_edit(GEN_TRACK_HATS, 1, 5);
    wait_ms(60);
    sound_state(1, &on_b);
    turn(PRESETS, -1);
    sound_state(1, &now);
    check(!memcmp(&on_a, &now, sizeof now) && tune_of(GEN_SLOT_SNARE) == a_tune, "back on the first kit: its own values, pan included");
    turn(PRESETS, 1);
    sound_state(1, &now);
    check(!memcmp(&on_b, &now, sizeof now), "and the second kit's own, kept since it was left");

    /* SAVE, then a boot */
    press(SAVE);
    wait_ms(60);
    check(!star_shown(), "SAVE on the second kit: nothing unsaved");
    boot(0);
    wait_ms(500);
    press(EDIT);
    sound_state(1, &now);
    check(groove_samples_kit() == 1 && !memcmp(&on_b, &now, sizeof now) && !star_shown(),
          "after a boot the second kit plays, with its values, nothing unsaved");
    turn(PRESETS, -1);
    sound_state(1, &now);
    check(!memcmp(&on_a, &now, sizeof now) && star_shown(), "the first kit's values came through the boot too, and a switch is unsaved");
    enum { KITS_A = GROOVE_LIBRARY_OFFSET + 2 * 4096, KITS_B = KITS_A + 4096 };
    press(SAVE);                        /* the newest copy now says the first kit */
    unsigned newest_at = word(KITS_A + 8) > word(KITS_B + 8) ? KITS_A : KITS_B;
    sim_flash()[newest_at + 30] ^= 1;
    boot(0);
    wait_ms(500);
    check(groove_samples_kit() == 1, "the newest copy of the kits' values corrupted: the one before it, the second kit");
    sim_flash()[newest_at + 30] ^= 1;
    boot(0);
    wait_ms(500);
    check(groove_samples_kit() == 0, "whole again: the first kit");
    static uint8_t kept_copies[2 * 4096];
    memcpy(kept_copies, sim_flash() + KITS_A, sizeof kept_copies);
    memset(sim_flash() + KITS_A, 0xff, sizeof kept_copies);
    boot(0);
    wait_ms(500);
    check(groove_samples_kit() == 0 && !star_shown(), "no copy at all, as after an update from beta 6: the first kit, nothing unsaved");
    memcpy(sim_flash() + KITS_A, kept_copies, sizeof kept_copies);
    boot(0);
    wait_ms(500);
    press(EDIT);
    turn(PRESETS, 1);
    groove_tone_edit(GEN_TRACK_KICK, GEN_SLOT_KICK, param_index(GEN_TRACK_KICK, GEN_SLOT_KICK, "Tune"), 2);
    wait_ms(60);
    kits_write_fails = 1;
    press(SAVE);
    kits_write_fails = 0;
    boot(0);
    wait_ms(500);
    sound_state(1, &now);
    check(groove_samples_kit() == 0 && !memcmp(&on_a, &now, sizeof now),
          "a SAVE on the second kit whose kits' write failed: after a boot the first kit plays, with its own values");
    press(HOME);
    turn(ALGORITHM, 2);
    shot("generate_library_name");
    press(EDIT);
    turn(PRESETS, 1);

    /* The page writes the bank again */
    total = library_build(cab, 3, names_cab);
    check(write_bank(library, total) == 0 && groove_samples_kits() == 3, "the same kits written again in a new order, through the transfer");
    wait_ms(60);
    sound_state(1, &now);
    check(groove_samples_kit() == 2 && !memcmp(&on_b, &now, sizeof now), "the kit that played plays on from its new place, its values kept");
    unsigned same = 1;
    for (unsigned at = 0; at < total; at += 64) {
        unsigned n = total - at < 64 ? total - at : 64;
        same &= groove_samples_read(at, back + at, n) == 0;
    }
    check(same && !memcmp(back, library, total), "the whole bank reads back as written");
    total = library_build(ac, 2, names);
    check(write_bank(library, total) == 0 && groove_samples_kits() == 2, "written again without it");
    wait_ms(60);
    sound_state(1, &now);
    check(groove_samples_kit() == 0 && !memcmp(&on_a, &now, sizeof now), "the first kit plays, with its own values");
    total = library_build(cab, 3, names_cab);
    write_bank(library, total);
    wait_ms(60);
    turn(PRESETS, 1);
    sound_state(1, &now);
    check(groove_samples_kit() == 2 && !memcmp(&on_b, &now, sizeof now), "written back in: its values were kept while it was gone");
    check(write_bank(a, a_bytes) == 0 && groove_samples_kits() == 1 && !groove_samples_kit_name(0)[0] &&
          groove_samples_bytes() == a_bytes, "an ordinary one-kit bank still writes, a kit with no name");
    press(SAVE);
    unsigned changed_bytes = bank_without(GEN_SLOT_OPEN_HAT, back);
    check(write_bank(back, changed_bytes) == 0 && groove_samples_kit_id(0) != id_a,
          "the kit that plays written again with a slot cleared, so another CRC");
    sound_state(1, &now);
    check(!memcmp(&on_a, &now, sizeof now), "its values carry over, since that copy has none of its own");
    boot(0);
    wait_ms(500);
    sound_state(1, &now);
    check(!memcmp(&on_a, &now, sizeof now), "and through a boot with no SAVE");
    press(EDIT);

    /* Banks that don't hold */
    uint32_t *index = (uint32_t *)(library + a_bytes);
    total = library_build(abc, 3, names);
    library[total - 100] ^= 1;
    check(load_library(total) == 0 && groove_samples_kits() == 1 && groove_samples_status() == 2,
          "a flipped bit in the last kit: kit 1 plays alone");
    check(write_bank(library, total) != 0 && groove_samples_status() == 4, "and through the transfer it's refused");
    library_build(abc, 3, names);
    library[a_bytes + 288 + b_bytes + 12] ^= 1;
    check(load_library(total) == 0 && groove_samples_kits() == 1,
          "the third kit's own CRC wrong, every byte else whole: kit 1 alone");
    check(write_bank(library, total) != 0 && groove_samples_status() == 4, "and through the transfer it's refused");
    library_build(abc, 3, names);
    memcpy(&index[8 + 4 * 1 + 1], "BANK KIX", 9);
    check(load_library(total) == 0 && groove_samples_kits() == 1, "an index changed after its CRC: kit 1 alone");
    library_build(abc, 3, names);
    memcpy(&index[8 + 4 * 1 + 1], "BANK~KIT", 9);
    library_reseal();
    check(load_library(total) == 0 && groove_samples_kits() == 1, "a name with a character the screen can't draw: kit 1 alone");
    library_build(abc, 3, names);
    read_busy_at = GROOVE_SAMPLE_OFFSET + a_bytes;
    check(load_library(total) == 0 && groove_samples_kits() == 3, "the flash busy as the index is read at boot: read again, three kits");
    read_busy_at = GROOVE_SAMPLE_OFFSET + a_bytes;
    int r = groove_samples_begin(total);
    for (unsigned at = 0; !r && at < total; at += 128)
        r = groove_samples_write(at, library + at, total - at < 128 ? total - at : 128);
    if (!r) r = groove_samples_finish();
    unsigned busy = r == FM1_FLASH_BUSY && groove_samples_status() == 3;
    check(busy && groove_samples_finish() == 0 && groove_samples_kits() == 3,
          "the flash busy at the transfer's finish: nothing committed, and finish again writes three kits");
    wait_ms(60);
    library_build(abc, 3, names);
    index[4] ^= 1;
    library_reseal();
    check(load_library(total) == 0 && groove_samples_kits() == 1, "an index naming another kit 1: kit 1 alone");
    library_build(abc, 3, names);
    memcpy(&index[8 + 4 * 1 + 1], "ELEVEN CHAR", 12);
    library_reseal();
    check(load_library(total) == 0 && groove_samples_kits() == 1, "a name of 11 characters: kit 1 alone");
    library_build(abc, 3, names);
    index[5] = 17;
    library_reseal();
    check(load_library(total) == 0 && groove_samples_kits() == 1, "17 kits: kit 1 alone");
    library_build(abc, 3, names);
    index[8 + 4 * 2] += 228;
    library_reseal();
    check(load_library(total) == 0 && groove_samples_kits() == 1, "a kit out of place: kit 1 alone");

    /* A one-kit write, as M-VAVE's tools make, of the same kit 1 a library began with. Where kit 1
     * ends on a sector's edge, its writes erase none of the old index after it, which names this
     * same kit 1 (found by the release critic, 2026-10-25). */
    total = library_build(ac, 2, names);
    check(write_bank(library, total) == 0 && write_bank(a, a_bytes) == 0 && sim_sample_bank(a_bytes) == 0 &&
          groove_samples_kits() == 1, "the same kit 1 written alone over its library, ending mid-sector: kit 1 alone");
    wait_ms(60);
    static uint8_t edge[GROOVE_SAMPLE_BYTES];
    unsigned edge_bytes = bank_longer(a, GEN_SLOT_KICK, 896 - (a_bytes - 512) / 228, edge);
    const uint8_t *edge_b[2] = {edge, b};
    const char *names_edge[2] = {"LONG KICK", "909 CLEAN"};
    total = library_build(edge_b, 2, names_edge);
    check(edge_bytes == 204800 && write_bank(library, total) == 0 && groove_samples_kits() == 2,
          "a kit 1 of 204,800 bytes, 50 whole sectors, in a library of two");
    erase_counting = 1;
    erases = erases_outside = 0;
    unsigned alone = write_bank(edge, edge_bytes) == 0 && groove_samples_kits() == 1;
    erase_counting = 0;
    unsigned reread = sim_sample_bank(edge_bytes) == 0;
    printf("     (read again: %u kit%s in %u bytes; the write erased %u sectors, %u past the bank)\n",
           groove_samples_kits(), groove_samples_kits() == 1 ? "" : "s", groove_samples_bytes(), erases, erases_outside);
    check(alone && reread && groove_samples_kits() == 1 && groove_samples_bytes() == edge_bytes,
          "that kit 1 written alone over it, then read as at boot: kit 1 alone");
    check(erases == edge_bytes / 4096 + 1 && !erases_outside && blank(GROOVE_SAMPLE_OFFSET + edge_bytes, 4096),
          "and the write erased its 50 sectors and the one after kit 1, all inside the bank");
    check(!memcmp(sim_flash() + GROOVE_SAMPLE_OFFSET, edge, edge_bytes), "kit 1 is an ordinary bank, byte for byte");
    wait_ms(60);
    unsigned again = write_bank(library, total) == 0 && groove_samples_kits() == 2;
    erase_busy_at = GROOVE_SAMPLE_OFFSET + edge_bytes;
    r = groove_samples_begin(edge_bytes);
    for (unsigned at = 0; !r && at < edge_bytes; at += 128)
        r = groove_samples_write(at, edge + at, edge_bytes - at < 128 ? edge_bytes - at : 128);
    if (!r) r = groove_samples_finish();
    busy = r == FM1_FLASH_BUSY && groove_samples_status() == 3 && word(GROOVE_SAMPLE_OFFSET + 16) == ~0U;
    erase_busy_at = ~0U;
    check(again && busy && groove_samples_finish() == 0 && sim_sample_bank(edge_bytes) == 0 && groove_samples_kits() == 1,
          "the flash busy as finish erases after kit 1: nothing committed, and finish again leaves kit 1 alone");
    wait_ms(60);
    /* The only other kit 1 below the cap that ends on a sector's edge, two sectors under it. The
     * sectors past the cap hold Generate's record, the kits' values and the tuning. */
    static uint8_t past_cap[GROOVE_SAMPLE_BYTES - GROOVE_SAMPLE_LIMIT];
    memcpy(past_cap, sim_flash() + GROOVE_LIBRARY_OFFSET, sizeof past_cap);
    edge_bytes = bank_longer(a, GEN_SLOT_KICK, 1920 - (a_bytes - 512) / 228, edge);
    erase_counting = 1;
    erases = erases_outside = 0;
    alone = write_bank(edge, edge_bytes) == 0 && groove_samples_kits() == 1;
    erase_counting = 0;
    check(edge_bytes == GROOVE_SAMPLE_LIMIT - 8192 && alone && erases == edge_bytes / 4096 + 1 && !erases_outside &&
          blank(GROOVE_SAMPLE_OFFSET + edge_bytes, 4096) && !memcmp(past_cap, sim_flash() + GROOVE_LIBRARY_OFFSET, sizeof past_cap),
          "a kit 1 of 438,272 bytes written alone: its sector after erased, below the cap, nothing past it touched");
    wait_ms(60);

    memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, demo, a_bytes);
    sim_sample_bank(a_bytes);
    wait_ms(60);
    turn(PRESETS, -5);
    press(HOME);
}

/* Frank's hits as they leave the FM-1: the far end of USB and of Bluetooth. */
static uint8_t far_on[3][128];
static unsigned far_hits[3], far_wrong;
static void listen(unsigned ms)
{
    for (unsigned i = 0; i < ms; i += 5) {
        wait_ms(5);
        for (unsigned got; (got = sim_midi_output()); ) {
            const uint8_t *m = sim_file();
            unsigned port = got >> 8, n = got & 255, on = m[0] == 0x90;
            if (n != 3 || port < 1 || port > 2 || (m[0] != 0x90 && m[0] != 0x80) || m[1] < 36 || m[1] > 51) { ++far_wrong; continue; }
            far_wrong += on && far_on[port][m[1]];
            far_on[port][m[1]] = (uint8_t)on; far_hits[port] += on;
        }
    }
}
static unsigned far_holds(void) { unsigned n = 0; for (unsigned p = 1; p < 3; ++p) for (unsigned k = 0; k < 128; ++k) n += far_on[p][k]; return n; }
/* What Play says of following a clock: PLAY with none coming in stops by itself, the app's Start and Stop
 * drive him, and ALGORITHM left gives PLAY back. */
static void midi_clock(void)
{
    static const uint8_t start = 0xfa, tick = 0xf8, stop = 0xfc;
    struct groove_view v = {0};
    printf("-- MIDI clock\n");
    press(FX); turn(ALGORITHM, 1); wait_ms(100);
    check(groove_clock_mode() == GROOVE_CLOCK_MIDI, "ALGORITHM right on FX follows a MIDI clock");
    press(PLAY); wait_ms(3500);
    groove_get_view(GEN_TRACK_808, 0, &v);
    check(!v.playing, "PLAY with no clock coming in stops again by itself");
    fm1_app_midi_received(1, &start, 1);
    for (unsigned i = 0; i < 200; ++i) { fm1_app_midi_received(1, &tick, 1); wait_ms(20); }      /* past the 2 s it waits for a clock */
    groove_get_view(GEN_TRACK_808, 0, &v);
    check(v.playing && gen_play.step >= 0, "the app's Start and clock over USB play him, and go on playing him");
    press(PLAY);
    for (unsigned i = 0; i < 5; ++i) { fm1_app_midi_received(1, &tick, 1); wait_ms(20); }
    groove_get_view(GEN_TRACK_808, 0, &v);
    check(!v.playing, "PLAY pressed meanwhile stops him, so it's left alone");
    fm1_app_midi_received(1, &start, 1);
    for (unsigned i = 0; i < 20; ++i) { fm1_app_midi_received(1, &tick, 1); wait_ms(20); }
    groove_get_view(GEN_TRACK_808, 0, &v);
    check(v.playing, "the app's Start plays him again");
    fm1_app_midi_received(1, &stop, 1); wait_ms(100);
    groove_get_view(GEN_TRACK_808, 0, &v);
    check(!v.playing, "and its Stop stops him");
    turn(ALGORITHM, -1); wait_ms(100); press(PLAY); wait_ms(3500);
    groove_get_view(GEN_TRACK_808, 0, &v);
    check(groove_clock_mode() == GROOVE_CLOCK_INTERNAL && v.playing, "ALGORITHM left gives PLAY back");
    press(PLAY); press(HOME); wait_ms(100);
}
static void midi_out(void)
{
    printf("-- MIDI out\n");
    sim_midi_ports(6, 0); sim_midi_capture(1);
    memset(far_on, 0, sizeof far_on); memset(far_hits, 0, sizeof far_hits); far_wrong = 0;
    listen(500);
    check(!far_hits[1] && !far_hits[2], "stopped, Frank sends nothing");
    press(PLAY); listen(4000);
    check(far_hits[1] > 8 && far_hits[1] == far_hits[2] && !far_wrong, "Frank's hits leave on USB and Bluetooth alike, notes 36 to 51 on channel 1 alone");
    printf("     (%u hits in 4 s)\n", far_hits[1]);
    press(PLAY); listen(100);
    check(!far_holds() && !far_wrong, "stopped mid-groove: every note ended");
    unsigned before = far_hits[1];
    sim_control(1, 0, 1); listen(200); sim_control(1, 0, 0); listen(200);
    check(far_hits[1] == before, "a key played by hand sends nothing");
    press(PLAY); listen(700);
    sim_midi_ports(4, 0); listen(1000);
    unsigned usb = far_hits[1], ble = far_hits[2];
    listen(2000);
    check(far_hits[1] == usb && far_hits[2] > ble, "USB pulled out: Bluetooth plays on");
    sim_midi_ports(6, 0); listen(2000);
    check(far_hits[1] > usb, "USB back in: he's on it again, mid-groove");
    press(PLAY); listen(100);
    check(!far_holds() && !far_wrong, "stopped: nothing left on either");
    groove_settings_midi(0, 4, 1);
    unsigned was_on = groove_midi_setting(0, 4);
    check(sim_export() == 0 && sim_import(GROOVE_PROJECT_BYTES) == 0, "a project arrives with Live out left on");
    wait_ms(100);
    check(was_on && !groove_midi_setting(0, 4), "Live out goes off, so nothing doubles his notes");
    sim_midi_capture(0);
}

int main(int argc, char **argv)
{
    folder = argc > 1 ? argv[1] : ".";
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320U ^ c >> 1 : c >> 1;
        crc_table[i] = c;
    }
    static uint8_t demo_bank[GROOVE_SAMPLE_BYTES], edited_bank[GROOVE_SAMPLE_BYTES];

    /* ---- First boot: empty flash and the engine's demo bank ---- */
    printf("-- first boot\n");
    boot(1);
    memcpy(demo_bank, sim_flash() + GROOVE_SAMPLE_OFFSET, sizeof demo_bank);
    wait_ms(1000);          /* the session settings are written 1.5 s after they change */
    check(gen_play.sound == GEN_SOUND_KIT && gen_play.kit, "no record: the kit plays, since a bank is ready");
    unsigned layout = 1;
    for (unsigned t = 0; t < 8; ++t)
        layout &= t < 4 ? groove_track_role(t) == GROOVE_TRACK_NORMAL && groove_source_type(t) == GROOVE_SAMPLE &&
                          groove_midi_input_channel(t) == t
                 : t == 7 ? groove_track_role(t) == GROOVE_TRACK_NORMAL && groove_source_type(t) == GROOVE_808 &&
                            groove_midi_input_channel(t) == 9
                          : groove_track_role(t) == GROOVE_TRACK_OFF;
    check(layout, "layout: the kit on tracks 1-4, 5-7 Off, the 808 on track 8 on channel 10");
    check(cc10_posts == 4 && !cc10_local, "four CC10s at the layout, none through local MIDI's echo");
    printf("     (CC10s posted %lu, through local MIDI %lu)\n", cc10_posts, cc10_local);
    static struct sound_state fresh_kit, fresh_808;     /* the values GLO's reset should match */
    sound_state(1, &fresh_kit);
    sound_state(0, &fresh_808);

    /* ---- GENERATE ---- */
    printf("-- GENERATE\n");
    turn(PRESETS, 41 - gen_play.value[GEN_PLAY_GROOVE]);
    turn(ALGORITHM, 2);
    turn(K2, 3);
    press(OCT_UP);
    turn(K2, 1);
    press(OCT_DOWN);
    key(8);                 /* OP4 mutes Ghosts */
    wait_ms(300);
    check(gen_play.value[GEN_PLAY_GROOVE] == 41 && gen_play.value[GEN_PLAY_MUTE + 3], "groove 42 with Ghosts muted");
    press(PLAY);
    for (unsigned i = 0; i < 2000 && gen_play.step != 16; ++i) wait_ms(3);
    check(gen_play.step == 16, "playhead mid-loop");
    shot("generate_playing");
    unsigned long takes = gate_takes;
    wait_ms(1000);
    check(gate_takes == takes, "GENERATE, playing: no audio gate taken in a steady second");
    printf("     (%lu takes)\n", gate_takes - takes);
    press(OCT_UP);
    turn(K2, -7);           /* the snare to Sparsest: its full name on the notice line */
    check(gen_play.value[GEN_PLAY_DENSITY + 1] == 0, "snare density at Sparsest");
    shot("generate_density_notice");
    wait_ms(1600);
    shot("generate_densities");
    turn(K2, 4);            /* back to Busy */
    press(OCT_DOWN);
    press(PLAY);
    check(gen_play.step < 0, "PLAY stops it mid-loop");
    press(PLAY);            /* again: from the 1, not from where it stopped */
    struct groove_view restarted = {0};
    groove_get_view(GEN_TRACK_808, 0, &restarted);
    check(restarted.playing && restarted.play_step < 2 && gen_play.step >= 0 && gen_play.step < 2,
          "PLAY starts the loop at its 1");
    printf("     (transport step %u, Generate's step %d)\n", restarted.play_step, gen_play.step);
    press(PLAY);

    /* ---- KIT ---- */
    printf("-- KIT\n");
    press(PLAY);
    wait_ms(700);
    unsigned long opening = gate_takes;
    sim_control(0, EDIT, 1);
    unsigned long first_pass = gate_takes - opening;
    values_drawn(1, 0);        /* the first time KIT opens: KICK's LEVEL */
    sim_control(0, EDIT, 0);
    values_drawn(1, 0);
    for (int i = 0; i < 10; ++i) { one_pass(); values_drawn(1, 0); }
    wait_ms(200);
    printf("     opening KIT took %lu audio gates, %lu in its first pass\n", gate_takes - opening, first_pass);
    check(first_pass <= 2, "opening KIT copies two rows a pass at most");
    takes = gate_takes;
    wait_ms(1000);
    check(gate_takes == takes, "KIT on the kit, playing: no audio gate in a steady second");
    turn(SELECT, 3);        /* GH SNARE */
    turn(K2, -20);
    turn(SELECT, 2);        /* OP HAT */
    turn(K3, -37);
    turn(SELECT, -1);       /* CL HAT */
    turn(K4, 16);
    turn(SELECT, -2);       /* SNARE */
    turn(K1, -2);
    unsigned long posts = cc10_posts;
    turn(K4, -8);
    check(cc10_posts == posts + 1, "a pan edit sends one CC10, for its own track");
    knob_sweep(K1, 0, 2, -1);       /* the snare's Tune, Level and Length */
    knob_sweep(K2, 1, 2, -1);
    knob_sweep(K3, 2, 2, -1);
    press(PLAY);
    shot("kit_tune");
    press(OCT_UP);
    knob_sweep(K1, 0, 2, 1);        /* its sends and choke */
    knob_sweep(K2, 1, 2, 1);
    knob_sweep(K3, 2, 2, 1);
    turn(K1, 6);
    turn(K2, 2);
    shot("kit_sends");
    press(OCT_DOWN);
    posts = cc10_posts;
    turn(PRESETS, 1);
    check(gen_play.sound == GEN_SOUND_808 && cc10_posts == posts, "PRESETS picks the 808, with no CC10");
    turn(SELECT, 1);                    /* the 808's snare: every column */
    knob_sweep(K1, 0, 1, 1);
    knob_sweep(K2, 1, 1, -1);
    knob_sweep(K3, 2, 1, -1);
    knob_sweep(K4, 3, 1, 1);
    press(OCT_UP);
    knob_sweep(K1, 0, 1, 1);
    knob_sweep(K2, 1, 1, 1);
    press(OCT_DOWN);
    turn(SELECT, -1);
    press(PLAY);
    wait_ms(700);           /* past the engine's own check of the project, 0.5 s after an edit */
    takes = gate_takes;
    wait_ms(1000);
    check(gate_takes == takes, "KIT on the 808, playing: no audio gate in a steady second");
    printf("     (%lu takes)\n", gate_takes - takes);
    press(PLAY);
    shot("kit_808");
    press(HOME);            /* a pitch key with the 808 playing says it needs a kit; Frank's page quotes it */
    key(26);
    shot("pitch_needs_kit");
    wait_ms(2100);

    /* ---- FX ---- */
    printf("-- FX\n");
    press(FX);
    press(PLAY);
    takes = gate_takes;
    wait_ms(1000);
    check(gate_takes == takes, "FX, playing: no audio gate in a steady second");
    press(PLAY);
    shot("fx");
    /* Continuous knobs accelerate on a fast turn: Timing here, BPM on GENERATE. */
    groove_screen_web_fine(0);
    int timing = gen_play.value[GEN_PLAY_TIMING];
    for (int i = 0; i < 5; ++i) { sim_control(2, PRESETS, 1); wait_ms(10); }
    int sped = gen_play.value[GEN_PLAY_TIMING] - timing;
    turn(PRESETS, -sped);
    press(HOME);
    struct groove_view v808 = {0};
    groove_get_view(GEN_TRACK_808, 0, &v808);
    unsigned tempo = v808.tempo;
    for (int i = 0; i < 5; ++i) { sim_control(2, SELECT, 1); wait_ms(10); }
    groove_get_view(GEN_TRACK_808, 0, &v808);
    int bpm = (int)v808.tempo - (int)tempo;
    check(sped > 5 && bpm > 5, "five quick detents accelerate Timing on FX and BPM on GENERATE");
    printf("     (Timing moved %d ms, BPM %d)\n", sped, bpm);
    turn(SELECT, -bpm);
    groove_screen_web_fine(1);
    press(FX);
    gen_play.longest_ms = 12345; gen_play.average_ms = 678; gen_play.build_ms = 9999;
    wait_ms(60);            /* the longest the diagnostics line can be */

    /* ---- SAVE and the record's two copies ---- */
    printf("-- SAVE and the record\n");
    press(HOME);
    posts = cc10_posts;
    press(SAVE);
    wait_ms(60);
    check(record_sequence(GROOVE_LIBRARY_OFFSET) == 1 && !record_sequence(RECORD_B), "the first SAVE writes copy A, number 1");
    check(cc10_posts == posts && !star_shown(), "SAVE sends no CC10, and the * clears");
    shot("generate_saved");
    uint32_t revision = sim_flash_revision();
    unsigned from = locals;
    sim_control(1, 0, 1); wait_ms(30);      /* a key held through SAVE keeps sounding */
    press(SAVE);
    unsigned kept = locals == from + 1;
    sim_control(1, 0, 0); wait_ms(30);
    check(sim_flash_revision() == revision, "a SAVE with nothing changed writes no flash");
    check(kept && locals == from + 2 && (local[from + 1].status & 0xf0) == 0x80, "a key held through SAVE ends only when released");
    turn(PRESETS, 1); wait_ms(200);
    press(SAVE);
    check(record_sequence(RECORD_B) == 2 && record_groove(RECORD_B) == 42, "the next SAVE writes copy B, number 2");
    turn(PRESETS, 1); wait_ms(200);
    press(SAVE);
    check(record_sequence(GROOVE_LIBRARY_OFFSET) == 3 && record_groove(GROOVE_LIBRARY_OFFSET) == 43,
          "and the next copy A, number 3");
    static uint8_t a[4096], b[4096];
    memcpy(a, sim_flash() + GROOVE_LIBRARY_OFFSET, 4096);
    memcpy(b, sim_flash() + RECORD_B, 4096);
    sim_flash()[GROOVE_LIBRARY_OFFSET + 18] ^= 1;          /* the newest copy corrupted */
    boot(0);
    check(gen_play.value[GEN_PLAY_GROOVE] == 42, "newest copy corrupt: boot restores the older one (groove 43)");
    memcpy(sim_flash() + GROOVE_LIBRARY_OFFSET, a, 4096);
    sim_flash()[RECORD_B + 18] ^= 1;                        /* the older copy corrupted */
    boot(0);
    check(gen_play.value[GEN_PLAY_GROOVE] == 43, "older copy corrupt: boot restores the newest (groove 44)");
    memcpy(sim_flash() + RECORD_B, b, 4096);
    read_fails_at = GROOVE_LIBRARY_OFFSET;                  /* the newest copy unreadable */
    boot(0);
    check(gen_play.value[GEN_PLAY_GROOVE] == 42, "newest copy unreadable: boot restores the older one");
    read_fails_at = RECORD_B;                               /* the older copy unreadable */
    boot(0);
    check(gen_play.value[GEN_PLAY_GROOVE] == 43, "older copy unreadable: boot restores the newest");
    read_fails_at = ~0U;
    memset(sim_flash() + RECORD_B, 0xff, 4096);             /* power lost after the erase */
    boot(0);
    check(gen_play.value[GEN_PLAY_GROOVE] == 43, "power lost between erase and write: boot restores the last copy");
    memcpy(sim_flash() + RECORD_B, b, 4096);
    turn(PRESETS, 1); wait_ms(200);
    flash_fails = 1;
    press(SAVE);
    flash_fails = 0;
    wait_ms(60);
    check(record_sequence(GROOVE_LIBRARY_OFFSET) == 3 && !record_sequence(RECORD_B) && star_shown(),
          "a failed write: copy A kept, copy B erased, and the * stays");
    boot(0);
    check(gen_play.value[GEN_PLAY_GROOVE] == 43, "after the failed write, boot restores copy A");
    uint32_t real_bytes = word(GROOVE_SAMPLE_OFFSET + 8), fake = GROOVE_SAMPLE_LIMIT + 4096;
    memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET + 8, &fake, 4);    /* a legacy bank reaching the records */
    memcpy(a, sim_flash() + GROOVE_LIBRARY_OFFSET, 4096);
    turn(PRESETS, 1); wait_ms(200);
    press(SAVE);
    check(!memcmp(a, sim_flash() + GROOVE_LIBRARY_OFFSET, 4096) && record_sequence(RECORD_B) == 0,
          "a legacy bank over the records: SAVE writes neither copy");
    shot("generate_legacy_bank");
    boot(0);
    check(star_shown(), "and boot ignores them (no record, so the * shows)");
    memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET + 8, &real_bytes, 4);
    boot(0);
    check(gen_play.value[GEN_PLAY_GROOVE] == 43, "with the bank back, boot restores copy A again");

    /* ---- The screen's color sets, which the install page picks (Worn PK, 2026-12-28) ---- */
    printf("-- the color sets\n");
    {
        static const char *const sets[] = {"generate_green", "generate_neon", "generate_phosphor", "generate_candy"};
        uint16_t ground[4];
        int ok = groove_screen_palette(-1) == 1;
        check(ok, "a record from before the sets shows the starting one, Neon");
        turn(PRESETS, 1); wait_ms(1800);           /* unsaved, and still so after the page's choice */
        int groove = gen_play.value[GEN_PLAY_GROOVE];
        for (unsigned i = 0; i < 4; ++i) {
            /* the page's own message: F0 7D 'F' 'M' 02, command 24, a token, the byte, the sum, F7 */
            uint8_t m[12] = {0xf0, 0x7d, 'F', 'M', 2, 24, (uint8_t)(i + 1), 0, (uint8_t)i, 0, 0, 0xf7};
            unsigned sum = 0;
            for (unsigned b = 1; b < 10; ++b) sum += m[b];
            m[10] = (0U - sum) & 127U;
            fm1_app_sysex(m, sizeof m);
            wait_ms(300);
            shot(sets[i]);
            ground[i] = sim_pixels()[0];
            ok &= groove_screen_palette(-1) == (int)i && !stale_after(sets[i]) && star_shown();
        }
        for (unsigned i = 0; i < 4; ++i) for (unsigned j = 0; j < i; ++j) ok &= ground[i] != ground[j];
        check(ok, "each of the four, sent as the page sends it, repaints the whole screen, and what wasn't saved still isn't");
        check(groove_screen_palette(4) == GROOVE_PROJECT_INVALID && groove_screen_palette(-1) == 3, "a set past the last is refused");
        boot(0);
        check(groove_screen_palette(-1) == 3 && gen_play.value[GEN_PLAY_GROOVE] == groove - 1,
              "boot brings the choice back, with the settings that were saved");
        turn(PRESETS, 1); wait_ms(200); press(SAVE); wait_ms(60); boot(0);
        check(groove_screen_palette(-1) == 3 && gen_play.value[GEN_PLAY_GROOVE] == groove && !star_shown(), "SAVE keeps the choice");
        flash_fails = 1;
        check(groove_screen_palette(1) == FM1_FLASH_IO, "a choice that can't be written says so");
        flash_fails = 0;
        uint8_t kept[8192];
        memcpy(kept, sim_flash() + GROOVE_LIBRARY_OFFSET, sizeof kept);
        memset(sim_flash() + GROOVE_LIBRARY_OFFSET, 0xff, sizeof kept);     /* a new install, nothing saved yet */
        boot(0);
        check(groove_screen_palette(2) == 2 && star_shown(), "a choice before the first SAVE is kept");
        for (unsigned i = 0; i < 4; ++i) {
            wait_ms(37); boot(0);
            ok &= groove_screen_palette(-1) == 2 && gen_play.sound == GEN_SOUND_KIT && star_shown();
        }
        check(ok, "and it alone: boot still picks the kit and shows nothing saved");
        press(SAVE); wait_ms(60);
        check(groove_screen_palette(-1) == 2 && !star_shown(), "the first SAVE then saves the rest beside it");
        memcpy(sim_flash() + GROOVE_LIBRARY_OFFSET, kept, sizeof kept);
        boot(0);
        check(groove_screen_palette(1) == 1, "and back to Neon");
    }

    /* ---- The wet knob, and its place in the record (Worn PK, 2026-11-01) ---- */
    printf("-- the wet knob\n");
    {
        enum { CRUSH_KEY = 13 + PUNCH_CRUSH, HP_KEY = 13 + PUNCH_HP, GHOSTS_TAKE = GEN_PLAY_TAKE + 3 };
        uint8_t w[PUNCH_WETS];
        punch_wet_get(w);
        check(w[0] == 75 && w[1] == 100, "Bitcrush starts at 75%, Cassette at 100%");
        int groove = gen_play.value[GEN_PLAY_GROOVE], ghosts = gen_play.value[GHOSTS_TAKE];
        sim_control(1, CRUSH_KEY, 1); wait_ms(30);
        turn(K4, -1);
        int ok = !strcmp(groove_screen_web_notice_text(), "BITCRUSH 70%");
        turn(K4, 2);
        ok &= !strcmp(groove_screen_web_notice_text(), "BITCRUSH 80%") && gen_play.value[GHOSTS_TAKE] == ghosts;
        shot("generate_wet_notice");
        turn(PRESETS, 1);
        punch_wet_get(w);
        ok &= gen_play.value[GEN_PLAY_GROOVE] == groove + 1 && w[0] == 80;
        sim_control(1, CRUSH_KEY, 0); wait_ms(30);
        check(ok, "Bitcrush's key down: K4 sets its wet, BITCRUSH 70% then 80% on the notice line, the ghosts' take untouched, and PRESETS still picks the groove");
        check(star_shown(), "a wet amount changed shows as unsaved");
        wait_ms(200);           /* K4 rests, so it's the screen's again */
        turn(K4, 1); wait_ms(200);
        check(gen_play.value[GHOSTS_TAKE] == ghosts + 1, "its key up and K4 rested, K4 is the ghosts' take again");
        turn(K4, -1); wait_ms(200);
        sim_control(1, HP_KEY, 1); wait_ms(30);
        turn(K4, 9);
        ok = !strcmp(groove_screen_web_notice_text(), "HIGH-PASS 100%");
        sim_control(1, HP_KEY, 0); wait_ms(200);
        check(ok, "High-pass turned up past full: HIGH-PASS 100%");
        press(SAVE); wait_ms(60);
        uint32_t at = record_sequence(RECORD_B) > record_sequence(GROOVE_LIBRARY_OFFSET) ? RECORD_B : GROOVE_LIBRARY_OFFSET;
        uint8_t base[36];
        memcpy(base, sim_flash() + at, 36); memset(base + 12, 0, 4);
        check(sim_flash()[at + 36] == 80 && word(at + 12) == ~groove_crc32(~0U, base, 36) && !star_shown(),
              "SAVE keeps Bitcrush's 80% past the 36 bytes 1.0 reads, whose crc still checks there");
        boot(0); punch_wet_get(w);
        check(w[0] == 80 && w[3] == 100 && gen_play.value[GEN_PLAY_GROOVE] == groove + 1, "boot brings it back with the groove");
        memset(sim_flash() + at + 36, 0xff, 48);             /* the record as 1.0 writes it */
        boot(0); punch_wet_get(w);
        check(w[0] == 75 && gen_play.value[GEN_PLAY_GROOVE] == groove + 1 && !star_shown(),
              "a record 1.0 wrote: Generate's settings kept, the wet amounts at their defaults, nothing unsaved");
        uint32_t revision = sim_flash_revision();
        press(SAVE); wait_ms(60);
        check(sim_flash_revision() == revision, "and SAVE then has nothing to write");
        sim_control(1, CRUSH_KEY, 1); wait_ms(30); turn(K4, -3); sim_control(1, CRUSH_KEY, 0); wait_ms(200);
        press(SAVE); wait_ms(60);
        at = record_sequence(RECORD_B) > record_sequence(GROOVE_LIBRARY_OFFSET) ? RECORD_B : GROOVE_LIBRARY_OFFSET;
        sim_flash()[at + 36] = 100;                           /* a wet amount whose check no longer holds */
        boot(0); punch_wet_get(w);
        check(w[0] == 60 && gen_play.value[GEN_PLAY_GROOVE] == groove + 1, "a wet amount that fails its check: the knobs' own copy from 1.3 beta 5 holds (Bitcrush 60%)");
        sim_flash()[at + 48 + PUNCH_COUNT + PUNCH_CRUSH] = 99;   /* and the knobs' check fails too */
        boot(0); punch_wet_get(w);
        check(w[0] == 75 && gen_play.value[GEN_PLAY_GROOVE] == groove + 1, "both checks failing: the default, the rest of the record kept");

        /* a twist still turning as the key comes up is spent until K4 rests 150 ms (the critic's
         * finding, 2026-11-01) */
        ghosts = gen_play.value[GHOSTS_TAKE];
        sim_control(1, CRUSH_KEY, 1); wait_ms(30);
        sim_control(2, K4, 1); wait_ms(20);
        sim_control(1, CRUSH_KEY, 0); sim_control(2, K4, 1); wait_ms(20);
        sim_control(2, K4, 1); wait_ms(20);
        punch_wet_get(w);
        char said[160];
        snprintf(said, sizeof said, "the key up mid-twist: the rest of the twist is spent (Bitcrush 75%% to %u%%, the ghosts' take %+d)",
                 w[0], gen_play.value[GHOSTS_TAKE] - ghosts);
        check(gen_play.value[GHOSTS_TAKE] == ghosts && w[0] == 80, said);
        wait_ms(200);
        turn(K4, 1); wait_ms(200);
        check(gen_play.value[GHOSTS_TAKE] == ghosts + 1, "rested 150 ms, K4 is the ghosts' take again");
        turn(K4, -1); wait_ms(200);

        /* FX: K4 is RETURN, and the wet knob while a tone key is down */
        press(FX);
        uint8_t fx0[4], fx1[4];
        groove_effects_get(fx0);
        sim_control(1, CRUSH_KEY, 1); wait_ms(30);
        turn(K4, -8);
        sim_control(1, CRUSH_KEY, 0); wait_ms(200);
        groove_effects_get(fx1);
        punch_wet_get(w);
        check(!memcmp(fx0, fx1, sizeof fx0) && w[0] == 40, "on FX, a tone key down: K4 sets its wet, RETURN untouched");

        /* GLO twice on FX or GENERATE resets the wet amounts, and again puts them back (Worn PK,
         * 2026-11-01) */
        glo_twice(); punch_wet_get(w);
        ok = w[0] == 75 && w[2] == 100 && !strcmp(groove_screen_web_notice_text(), "FX RESET: GLO X2 UNDO");
        shot("fx_wet_reset");
        glo_twice(); punch_wet_get(w);
        ok &= w[0] == 40 && !strcmp(groove_screen_web_notice_text(), "RESET UNDONE");
        check(ok, "on FX, GLO twice puts every wet amount back to its default, and GLO twice again puts them back");
        press(HOME);
        glo_twice(); punch_wet_get(w);
        ok = w[0] == 75 && !strcmp(groove_screen_web_notice_text(), "FX RESET: GLO X2 UNDO");
        sim_control(1, CRUSH_KEY, 1); wait_ms(30); turn(K4, 1); sim_control(1, CRUSH_KEY, 0); wait_ms(200);
        glo_twice(); punch_wet_get(w);
        ok &= w[0] == 75 && !strcmp(groove_screen_web_notice_text(), "FX RESET: GLO X2 UNDO");
        check(ok, "on GENERATE too, and a wet amount turned after a reset ends its undo");

        /* KIT: GLO twice is still the kit's reset, with the wet amounts left alone; K4 while a tone
         * key is down leaves the kit's values alone; a wet turn between GLO's presses disarms it */
        sim_control(1, CRUSH_KEY, 1); wait_ms(30); turn(K4, -2); sim_control(1, CRUSH_KEY, 0); wait_ms(200);
        press(EDIT);
        glo_twice(); punch_wet_get(w);
        ok = w[0] == 65 && (!strncmp(groove_screen_web_notice_text(), "808 RESET", 9) || !strncmp(groove_screen_web_notice_text(), "KIT RESET", 9));
        glo_twice();
        check(ok && !strcmp(groove_screen_web_notice_text(), "RESET UNDONE"), "on KIT, GLO twice resets the kit as before and leaves the wet amounts alone");
        static uint8_t before[16][GROOVE_TONE_PARAMS], after[16][GROOVE_TONE_PARAMS];
        memset(before, 0, sizeof before); memset(after, 0, sizeof after);
        for (unsigned part = 0; part < 16; ++part) (void)groove_tone_copy(GEN_TRACK_808, part, before[part]);
        sim_control(1, CRUSH_KEY, 1); wait_ms(30);
        turn(K4, 2);
        for (unsigned part = 0; part < 16; ++part) (void)groove_tone_copy(GEN_TRACK_808, part, after[part]);
        turn(K3, 1);
        for (unsigned part = 0; part < 16; ++part) (void)groove_tone_copy(GEN_TRACK_808, part, after[part]);
        check(!memcmp(before, after, sizeof before), "on KIT, a tone key down: K3 and K4 leave the kit's values alone");
        wait_ms(600);
        press(GLO); turn(K4, 1); press(GLO); wait_ms(100);
        const char *text = groove_screen_web_notice_text();
        for (unsigned part = 0; part < 16; ++part) (void)groove_tone_copy(GEN_TRACK_808, part, after[part]);
        check(strncmp(text, "808 RESET", 9) && strncmp(text, "KIT RESET", 9) && !memcmp(before, after, sizeof before),
              "GLO, a wet turn, GLO: the turn disarms the reset");
        sim_control(1, CRUSH_KEY, 0); wait_ms(200);
        press(HOME);
    }

    /* ---- K3 and K4 on every effect (1.3 beta 5): on the notice line, the knobs' own jobs untouched, kept
     *      through SAVE after the wet amounts with a check of their own, the spare bytes zero ---- */
    printf("-- K3 and K4\n");
    {
        enum { ROLL_KEY = 13 + PUNCH_ROLL, SPIN_KEY = 13 + PUNCH_SPIN, DELAY_KEY = 13 + PUNCH_DELAY, FILL_KEY = 13 + PUNCH_FILL,
               TAPE_KEY = 13 + PUNCH_TAPE, CRUSH_KEY = 13 + PUNCH_CRUSH, HATS_TAKE = GEN_PLAY_TAKE + 2, GHOSTS_TAKE = GEN_PLAY_TAKE + 3 };
        int hats = gen_play.value[HATS_TAKE], ghosts = gen_play.value[GHOSTS_TAKE];
        struct punch_knobs k;
        struct { unsigned key, knob; int by; const char *said; } turns[] = {
            {ROLL_KEY, K3, 1, "ROLL SPEEDING UP"}, {ROLL_KEY, K4, -2, "ROLL 90%"}, {SPIN_KEY, K3, 2, "SPIN 1/64"},
            {SPIN_KEY, K4, -4, "SPIN 80%"}, {DELAY_KEY, K3, 1, "DELAY DUB"}, {DELAY_KEY, K4, -1, "DELAY 95%"},
            {FILL_KEY, K4, -1, "FILL BUSIER"}, {FILL_KEY, K3, 2, "FILL HATS ONLY"}, {TAPE_KEY, K4, -3, "TAPE STOP ALWAYS 100%"},
            {TAPE_KEY, K3, -1, "TAPE STOP 1 BAR"},
            {FILL_KEY, K3, 4, "HALF-TIME"}, {FILL_KEY, K4, 1, "HALF-TIME ALWAYS 100%"}, {FILL_KEY, K3, 2, "REPEAT 1/8"},
            {FILL_KEY, K4, 1, "REPEAT 1/8 ALWAYS 100%"}, {FILL_KEY, K3, -6, "FILL HATS ONLY"}};
        int ok = 1;
        for (unsigned t = 0; t < sizeof turns / sizeof turns[0]; ++t) {
            sim_control(1, turns[t].key, 1); wait_ms(30);
            turn(turns[t].knob, turns[t].by);
            int good = !strcmp(groove_screen_web_notice_text(), turns[t].said);
            if (!good) printf("     said %s, want %s\n", groove_screen_web_notice_text(), turns[t].said);
            ok &= good;
            if (t == 4) shot("generate_delay_notice");
            sim_control(1, turns[t].key, 0); wait_ms(200);
        }
        ok &= gen_play.value[HATS_TAKE] == hats && gen_play.value[GHOSTS_TAKE] == ghosts;
        check(ok, "K3 and K4 with an effect held name its choice and amount on the notice line (ROLL SPEEDING UP, SPIN 80%, DELAY DUB, FILL BUSIER, TAPE STOP ALWAYS 100%), the hats' and ghosts' takes untouched");
        /* ARP on GENERATE jumps to another groove, clean; on KIT and FX it does nothing */
        {
            int was = gen_play.value[GEN_PLAY_GROOVE], first = was, seen = 0;
            ok = 1;
            for (int n = 0; n < 12; ++n) {
                turn(K3, 2); press(ARP); wait_ms(200);
                int now = gen_play.value[GEN_PLAY_GROOVE];
                ok &= now != was && now >= 0 && now < GEN_GROOVES && gen_play.value[HATS_TAKE] == 0;
                seen += now != first; was = now;
            }
            press(EDIT); press(ARP); press(FX); press(ARP); wait_ms(200);
            ok &= gen_play.value[GEN_PLAY_GROOVE] == was; press(HOME); wait_ms(200);
            check(ok && seen > 9, "ARP on GENERATE jumps to another groove each press, its takes its own; on KIT and FX it does nothing");
            /* SEL twice on any screen starts Frank over: another groove, everything of Frank's at its start,
             * the kit's values, tempo and shared effects untouched, nothing written until SAVE */
            struct punch_knobs knobs_were; punch_knobs_get(&knobs_were);     /* put back after, for the checks below */
            uint8_t effects_were[8] = {0}, effects_now[8] = {0}; groove_effects_get(effects_were);
            int values_were[GEN_PLAY_CONTROLS]; memcpy(values_were, gen_play.value, sizeof values_were);
            for (unsigned at = 0; at < 3; ++at) {
                static const uint8_t to[3] = {HOME, EDIT, FX};
                static const char *const on[3] = {"GENERATE", "KIT", "FX"};
                struct punch_knobs k, off = PUNCH_KNOBS_DEFAULT;
                struct groove_view v0 = {0}, v1 = {0};
                struct sound_state s0, s1;
                uint8_t e0[8] = {0}, e1[8] = {0};
                press(HOME); press(OCT_DOWN); turn(ALGORITHM, 2); turn(K1, 3); turn(K4, 2);
                press(OCT_UP); turn(K2, -2); press(OCT_DOWN);
                gen_play_edit(GEN_PLAY_MUTE + 1, 1);
                press(FX); turn(PRESETS, 5); turn(K1, 2);
                off.k3[PUNCH_DELAY] = 2; off.k4[PUNCH_CRUSH] = 20; punch_knobs_put(&off);
                if (at == 1) press(PLAY);           /* playing for KIT and FX */
                press(to[at]); wait_ms(700);
                int groove = gen_play.value[GEN_PLAY_GROOVE], held[GEN_PLAY_CONTROLS];
                memcpy(held, gen_play.value, sizeof held);
                press(SEL); int armed = !strcmp(groove_screen_web_notice_text(), "SEL AGAIN: START OVER");
                wait_ms(600); press(SEL); wait_ms(50);
                int slow = !memcmp(held, gen_play.value, sizeof held);
                wait_ms(600); press(SEL); press(GLO); press(SEL); wait_ms(50);
                int broken = !memcmp(held, gen_play.value, sizeof held);
                wait_ms(600); press(SEL); press(to[at]); press(SEL); wait_ms(50);     /* a button that isn't GLO */
                broken &= !memcmp(held, gen_play.value, sizeof held);
                wait_ms(600); press(SEL); key(0); press(SEL); wait_ms(50);
                broken &= !memcmp(held, gen_play.value, sizeof held);
                wait_ms(600); press(SEL); turn(SELECT, 1); turn(SELECT, -1); press(SEL); wait_ms(50);
                int knob = !memcmp(held, gen_play.value, sizeof held);
                punch_knobs_get(&k); knob &= !memcmp(&k, &off, sizeof k);
                unsigned writes = flash_writes;     /* the knob above is the screen's own: read again after it */
                groove_get_view(GEN_TRACK_808, 0, &v0); sound_state(gen_play.sound == GEN_SOUND_KIT, &s0); groove_effects_get(e0);
                wait_ms(600); press(SEL); press(SEL);
                int said = !strcmp(groove_screen_web_notice_text(), "NEW START: NOT SAVED");
                wait_ms(300); if (!at) shot("sel_start_over");
                int fresh = gen_play.value[GEN_PLAY_GROOVE] != groove && !gen_play.value[GEN_PLAY_FEEL] && !gen_play.value[GEN_PLAY_TIMING];
                for (unsigned d = 0; d < GEN_DRUMS; ++d)
                    fresh &= !gen_play.value[GEN_PLAY_TAKE + d] && gen_play.value[GEN_PLAY_DENSITY + d] == GEN_DENS_PLAYED && !gen_play.value[GEN_PLAY_MUTE + d];
                punch_knobs_get(&k); fresh &= !memcmp(&k, &PUNCH_KNOBS_DEFAULT, sizeof k);
                groove_get_view(GEN_TRACK_808, 0, &v1); sound_state(gen_play.sound == GEN_SOUND_KIT, &s1); groove_effects_get(e1);
                int kept_all = !memcmp(&s0, &s1, sizeof s0) && !memcmp(e0, e1, sizeof e0) && v0.tempo == v1.tempo && v0.playing == v1.playing && writes == flash_writes;
                char name[160];
                snprintf(name, sizeof name, "on %s, SEL once, slowly, or with a button, a key or a knob between does nothing, and says SEL AGAIN", on[at]);
                check(armed && slow && broken && knob, name);
                snprintf(name, sizeof name, "on %s, SEL twice gives another groove with everything of Frank's at its start", on[at]);
                check(said && fresh, name);
                snprintf(name, sizeof name, "on %s, SEL twice leaves the sounds, tempo, shared effects and transport, and writes nothing", on[at]);
                check(kept_all, name);
            }
            press(PLAY); press(HOME);
            struct punch_knobs moved = PUNCH_KNOBS_DEFAULT; moved.k4[PUNCH_CRUSH] = 20; punch_knobs_put(&moved);
            for (int n = 0; n < 2 && strcmp(groove_screen_web_notice_text(), "FX RESET: GLO X2 UNDO"); ++n) {
                punch_knobs_put(&moved); wait_ms(600); press(GLO); press(GLO); wait_ms(100);
            }                                   /* GLO's undo is waiting: SEL has to end it */
            wait_ms(600); press(SEL); press(SEL); wait_ms(100);
            wait_ms(600); press(GLO); press(GLO); wait_ms(100);
            check(!strcmp(groove_screen_web_notice_text(), "FX RESET: GLO X2 UNDO"), "after SEL twice, GLO twice resets instead of bringing the cleared effects back");
            wait_ms(600); press(GLO); press(GLO); wait_ms(600);
            punch_knobs_put(&knobs_were); gen_play_begin(values_were, 0);
            groove_effects_get(effects_now);
            for (unsigned i = 0; i < 4; ++i) groove_effects_edit(i, (int)effects_were[i] - (int)effects_now[i]);
            wait_ms(300); was = gen_play.value[GEN_PLAY_GROOVE];
            /* ENV and LFO jump 10 back and on, and they and the knob go round at either end */
            turn(PRESETS, 94 - was); press(LFO); int on10 = gen_play.value[GEN_PLAY_GROOVE];
            press(ENV); int back10 = gen_play.value[GEN_PLAY_GROOVE];
            turn(PRESETS, 6); int past = gen_play.value[GEN_PLAY_GROOVE];
            press(EDIT); press(LFO); press(FX); press(ENV); press(HOME); wait_ms(200);
            check(on10 == 4 && back10 == 94 && past == 0 && gen_play.value[GEN_PLAY_GROOVE] == 0,
                  "ENV and LFO on GENERATE jump 10 grooves back and on, round past 1 and 100 as the knob goes; on KIT and FX they do nothing");
            was = 0;
            turn(PRESETS, first - was); wait_ms(200);
            turn(K3, hats); turn(K4, ghosts); wait_ms(200);
        }
        /* a twist of K3 still turning as the key comes up is spent until K3 rests 150 ms, as K4's is */
        sim_control(1, SPIN_KEY, 1); wait_ms(30);
        sim_control(2, K3, -1); wait_ms(20);
        sim_control(1, SPIN_KEY, 0); sim_control(2, K3, -1); wait_ms(20);
        sim_control(2, K3, -1); wait_ms(20);
        punch_knobs_get(&k);
        char said[200];
        snprintf(said, sizeof said, "K3 up mid-twist: the rest of the twist is spent (Spin's turn %u, the hats' take %+d)", k.k3[PUNCH_SPIN], gen_play.value[HATS_TAKE] - hats);
        check(k.k3[PUNCH_SPIN] == 3 && gen_play.value[HATS_TAKE] == hats, said);
        wait_ms(200);
        turn(K3, 1); wait_ms(200);
        check(gen_play.value[HATS_TAKE] == hats + 1, "rested 150 ms, K3 is the hats' take again");
        turn(K3, -1); wait_ms(200);
        check(star_shown(), "a knob changed shows as unsaved");
        press(SAVE); wait_ms(60);
        uint32_t at = record_sequence(RECORD_B) > record_sequence(GROOVE_LIBRARY_OFFSET) ? RECORD_B : GROOVE_LIBRARY_OFFSET;
        punch_knobs_get(&k);
        uint32_t crc = ~groove_crc32(~0x52474d46U, sim_flash() + at + 48, 2 * PUNCH_COUNT + 4);
        int spare = !sim_flash()[at + 42] && !sim_flash()[at + 43];
        for (unsigned b = 48 + 2 * PUNCH_COUNT; b < 48 + 2 * PUNCH_COUNT + 4; ++b) spare &= !sim_flash()[at + b];
        check(!memcmp(sim_flash() + at + 48, k.k3, PUNCH_COUNT) && !memcmp(sim_flash() + at + 48 + PUNCH_COUNT, k.k4, PUNCH_COUNT) &&
              word(at + 48 + 2 * PUNCH_COUNT + 4) == crc && spare && !star_shown(),
              "SAVE keeps every K3 and K4 after the wet amounts, with their own check, the spare bytes zero");
        struct punch_knobs back;
        boot(0); punch_knobs_get(&back);
        check(!memcmp(&k, &back, sizeof k) && back.k3[PUNCH_DELAY] == 1 && back.k4[PUNCH_FILL] == 5, "boot brings them back");
        /* one out of its range with its check good: the knobs take their defaults, the wet amounts stay */
        uint8_t w[PUNCH_WETS], w2[PUNCH_WETS];
        punch_wet_get(w);
        sim_flash()[at + 48 + PUNCH_DELAY] = 4;
        crc = ~groove_crc32(~0x52474d46U, sim_flash() + at + 48, 2 * PUNCH_COUNT + 4);
        memcpy(sim_flash() + at + 48 + 2 * PUNCH_COUNT + 4, &crc, 4);
        boot(0); punch_knobs_get(&back); punch_wet_get(w2);
        check(!memcmp(back.k3, PUNCH_KNOBS_DEFAULT.k3, PUNCH_COUNT) && !memcmp(w, w2, sizeof w),
              "a knob this firmware doesn't know: the knobs at their defaults, the wet amounts kept");
        /* a record 1.3 beta 4 wrote: 56 bytes, then erased flash: its wet amounts kept, the rest at their defaults */
        sim_control(1, CRUSH_KEY, 1); wait_ms(30); turn(K4, -20); turn(K4, 12); sim_control(1, CRUSH_KEY, 0); wait_ms(200);
        sim_control(1, SPIN_KEY, 1); wait_ms(30); turn(K3, 1); sim_control(1, SPIN_KEY, 0); wait_ms(200);
        press(SAVE); wait_ms(60);
        at = record_sequence(RECORD_B) > record_sequence(GROOVE_LIBRARY_OFFSET) ? RECORD_B : GROOVE_LIBRARY_OFFSET;
        punch_wet_get(w);
        memset(sim_flash() + at + 56, 0xff, 28);
        boot(0); punch_knobs_get(&back); punch_wet_get(w2);
        check(!memcmp(back.k3, PUNCH_KNOBS_DEFAULT.k3, PUNCH_COUNT) && !memcmp(w, w2, sizeof w) && w[0] == 60,
              "a record 1.3 beta 4 wrote: its wet amounts kept (Bitcrush 60%), the other knobs at their defaults");
        /* GLO twice resets K3 too, and again puts it back */
        sim_control(1, DELAY_KEY, 1); wait_ms(30); turn(K3, 3); sim_control(1, DELAY_KEY, 0); wait_ms(200);
        glo_twice(); punch_knobs_get(&back);
        ok = back.k3[PUNCH_DELAY] == 0 && !strcmp(groove_screen_web_notice_text(), "FX RESET: GLO X2 UNDO");
        glo_twice(); punch_knobs_get(&back);
        ok &= back.k3[PUNCH_DELAY] == 3 && !strcmp(groove_screen_web_notice_text(), "RESET UNDONE");
        check(ok, "GLO twice puts every K3 back to its default too, and GLO twice again puts them back");
        punch_knobs_put(&PUNCH_KNOBS_DEFAULT);
    }

    /* ---- Boots: the session settings keep tracks 5-7 Off before the project loads ---- */
    printf("-- boots\n");
    role_sets = source_sets = normal_off_tracks = 0;
    takes = gate_takes;
    boot(0);
    check(!normal_off_tracks && !source_sets, "a later boot never builds tracks 5-7 or swaps a source");
    printf("     (role changes %lu, source changes %lu, audio gates %lu in the boot's 1.5 s)\n",
           role_sets, source_sets, gate_takes - takes);

    /* ---- Layout: a project imported mid-session with steps, mutes, solos and an arpeggiator ---- */
    printf("-- layout repair\n");
    check(sim_export() == 0, "export the project");
    struct groove_project *p = (struct groove_project *)sim_file();
    for (unsigned s = 0; s < 64; s += 4) { p->step[0][s].drums = 1; p->step[7][s].drums = 2; p->step[7][s].velocity = 100; }
    p->mute = 1U << 1; p->solo = 1U << 2; p->arp[3][1] |= 0x80;
    groove_midi_input_set(2, 1);        /* and two tracks on one channel, */
    groove_settings_midi(0, 3, -1);     /* Local Control off, */
    groove_settings_midi(3, 0, 2);      /* and the extra track's sequence MIDI only, which stays */
    posts = cc10_posts;
    check(sim_import(GROOVE_PROJECT_BYTES) == 0, "import it");
    wait_ms(100);
    unsigned clean = 1;
    for (unsigned t = 0; t < 8; ++t) {
        if (t >= 4 && t < 7) continue;
        struct groove_view v = {0};
        groove_get_view(t, 0, &v);
        clean &= !v.active_steps && !v.muted && !v.solo && !groove_arp_enabled(t);
    }
    check(clean && groove_midi_input_channel(2) == 2, "steps, mutes, solos, the arpeggiator and the channel clash undone");
    check(groove_midi_setting(0, 3) == 1 && groove_midi_setting(3, 0) == 2, "Local Control back on, MIDI only left alone");
    check(cc10_posts == posts + 4, "and the four pans sent again for the new project");
    groove_track_role_set(5, GROOVE_TRACK_NORMAL);
    wait_ms(60);
    check(groove_track_role(5) == GROOVE_TRACK_OFF, "a track 6 turned Normal goes Off again");

    /* ---- Keys ---- */
    printf("-- keys\n");
    press(EDIT);
    turn(PRESETS, -1);      /* the kit */
    from = locals;
    sim_control(1, 0, 1); wait_ms(30);
    sim_control(1, 0, 0); wait_ms(30);
    check(locals == from + 2 && local[from].status == 0x90 && local[from].a == 36 && local[from].b == 100 &&
          local[from + 1].status == 0x80 && local[from + 1].a == 36, "key 1 on the kit: kick on channel 1, then its note-off");
    from = locals;
    sim_control(1, 7, 1); wait_ms(30);      /* key 5 (CL HAT) held across a screen change */
    press(HOME);
    unsigned ended = locals == from + 2 && local[from + 1].status == 0x82 && local[from + 1].a == 42;
    sim_control(1, 7, 0); wait_ms(30);
    check(ended && locals == from + 2, "a screen change ends a held key's note, and its release sends nothing more");
    from = locals;
    sim_control(1, 0, 1); wait_ms(30);
    ble_linked = 1; wait_ms(30);
    ble_linked = 0; wait_ms(30);
    unsigned reset = locals == from + 2 && local[from + 1].status == 0xff;
    sim_control(1, 0, 0); wait_ms(30);
    check(reset && locals == from + 2, "a Bluetooth drop resets every note, and the held key's release sends nothing more");
    press(EDIT);
    turn(PRESETS, 1);       /* the 808 */
    from = locals;
    key(2);                 /* GH KICK */
    check(locals == from + 2 && local[from].status == 0x99 && local[from].a == 36 && local[from].b == 40,
          "key 2 on the 808: its kick on channel 10 at velocity 40");

    /* ---- An empty slot ---- */
    printf("-- an empty slot\n");
    turn(PRESETS, -1);
    unsigned bytes = bank_without(GEN_SLOT_GHOST_KICK, edited_bank);
    memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, edited_bank, bytes);
    check(sim_sample_bank(bytes) == 0 && !groove_samples_frames(GEN_SLOT_GHOST_KICK) &&
          groove_samples_frames(GEN_SLOT_KICK), "a bank with no ghost kick");
    wait_ms(100);
    uint8_t before0[GROOVE_TONE_PARAMS], before3[GROOVE_TONE_PARAMS], after0[GROOVE_TONE_PARAMS], after3[GROOVE_TONE_PARAMS];
    groove_tone_copy(GEN_TRACK_KICK, GEN_SLOT_KICK, before0);
    groove_tone_copy(GEN_TRACK_KICK, GEN_SLOT_GHOST_KICK, before3);
    turn(SELECT, -8);
    turn(SELECT, 1);        /* GH KICK */
    turn(K1, 5);
    groove_tone_copy(GEN_TRACK_KICK, GEN_SLOT_KICK, after0);
    groove_tone_copy(GEN_TRACK_KICK, GEN_SLOT_GHOST_KICK, after3);
    check(!memcmp(before0, after0, sizeof after0) && !memcmp(before3, after3, sizeof after3),
          "K1 on the empty GH KICK row edits neither its slot nor the kick's");
    turn(SELECT, -1);
    turn(SELECT, 1);        /* selected again: its notice */
    shot("kit_empty_slot");
    turn(SELECT, 1);        /* the snare, through leaving and opening KIT again, then SAVE */
    press(HOME);
    press_watching(EDIT, 1, 2);
    press_watching(SAVE, 1, 2);
    check(!value_blanks, "a KIT value never blanks: steady turns, opening KIT, after SAVE");
    printf("     (%u of %u reads blank)\n", value_blanks, value_samples);

    /* ---- No bank ---- */
    printf("-- no bank\n");
    press(HOME);
    turn(ALGORITHM, -4);    /* Mechanical, the longest Feel, for the FEEL line */
    press(EDIT);
    memset(sim_flash() + GROOVE_SAMPLE_OFFSET, 0xff, 4096);
    sim_sample_bank(512);
    wait_ms(100);
    check(gen_play.sound == GEN_SOUND_KIT && !gen_play.kit, "no bank: KIT chosen, the 808 plays");
    struct sound_state unloaded, untouched;
    groove_tone_edit(GEN_TRACK_KICK, GEN_SLOT_KICK, param_index(GEN_TRACK_KICK, GEN_SLOT_KICK, "Level"), -10);
    wait_ms(30);
    sound_state(1, &unloaded);
    glo_twice();
    sound_state(1, &untouched);
    check(!at_defaults(1, &unloaded) && !memcmp(&unloaded, &untouched, sizeof untouched), "no bank: GLO twice resets nothing");
    groove_tone_edit(GEN_TRACK_KICK, GEN_SLOT_KICK, param_index(GEN_TRACK_KICK, GEN_SLOT_KICK, "Level"), 10);
    shot("kit_no_kit");
    press(HOME);
    shot("generate_no_kit");
    memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, demo_bank, sizeof demo_bank);
    sim_sample_bank(word(GROOVE_SAMPLE_OFFSET + 8));

    /* ---- GLO twice resets the sound KIT shows; GLO twice again puts it back ---- */
    printf("-- GLO reset\n");
    struct sound_state before, now;
    press(EDIT);
    press(OCT_DOWN);
    turn(SELECT, -8);
    turn(K1, 3);
    turn(K4, -10);                      /* the kick's Tune and Pan */
    press(OCT_UP);
    turn(K1, 4);
    turn(K2, 2);                        /* its sends */
    press(OCT_DOWN);
    groove_control_edit(GEN_TRACK_HATS, 0, -20, 0);     /* a volume no page shows */
    wait_ms(100);
    sound_state(1, &before);
    check(!at_defaults(1, &before), "the kit is off its defaults before the reset");
    press(GLO);
    wait_ms(600);
    press(GLO);
    wait_ms(100);
    sound_state(1, &now);
    check(!memcmp(&before, &now, sizeof now), "GLO twice, 0.6 s apart: nothing resets");
    wait_ms(600);
    press(GLO);
    turn(SELECT, 1);
    press(GLO);
    wait_ms(100);
    sound_state(1, &now);
    check(!memcmp(&before, &now, sizeof now), "GLO, a turn of SELECT, then GLO: nothing resets");
    turn(SELECT, -1);
    glo_twice();
    sound_state(1, &now);
    check(at_defaults(1, &now), "GLO twice: every part, pan, send and volume of the kit at its default");
    check(!memcmp(&fresh_kit, &now, sizeof now), "and the kit then holds what it held on a first boot");
    shot("kit_reset");
    glo_twice();
    sound_state(1, &now);
    check(!memcmp(&before, &now, sizeof now), "GLO twice again puts every value back");
    glo_twice();
    turn(K1, 1);
    glo_twice();
    sound_state(1, &now);
    check(at_defaults(1, &now), "after an edit, GLO twice resets again instead of undoing");
    struct sound_state kit_off, drums_off, drums_now;
    turn(K1, 2);                        /* the kit off its defaults again */
    wait_ms(100);
    sound_state(1, &kit_off);
    turn(PRESETS, 1);                   /* the 808 */
    turn(SELECT, 1);
    turn(K2, -6);                       /* the snare's level */
    groove_sends_edit(GEN_TRACK_808, 0, 3);
    /* The tom keeps two variants behind its Sound: TOM's level, then CONGA's drive. */
    unsigned tom_sound = param_index(GEN_TRACK_808, D8_LT, "Sound");
    groove_tone_edit(GEN_TRACK_808, D8_LT, param_index(GEN_TRACK_808, D8_LT, "Level"), 10);
    groove_tone_edit(GEN_TRACK_808, D8_LT, tom_sound, 1);
    groove_tone_edit(GEN_TRACK_808, D8_LT, param_index(GEN_TRACK_808, D8_LT, "Drive"), 20);
    wait_ms(100);
    sound_state(0, &drums_off);
    check(drums_off.tone[D8_LT][tom_sound] == 1, "the 808's low tom set to CONGA");
    takes = gate_takes;
    glo_twice();
    printf("     (an 808 reset took %lu audio gates)\n", gate_takes - takes);
    sound_state(0, &drums_now);
    sound_state(1, &now);
    check(!at_defaults(0, &drums_off) && at_defaults(0, &drums_now), "on the 808, GLO twice resets its drums, sends and volume, the tom as TOM");
    check(!memcmp(&fresh_808, &drums_now, sizeof now), "and the 808 then holds what it held on a first boot");
    check(!memcmp(&kit_off, &now, sizeof now), "and the kit is left as it was");
    shot("kit_808_reset");
    glo_twice();
    sound_state(0, &drums_now);
    check(!memcmp(&drums_off, &drums_now, sizeof now), "GLO twice again puts the 808 back, the tom as CONGA");
    glo_twice();                        /* the 808 reset again, its undo kept */
    turn(PRESETS, -1);                  /* the kit, nothing edited */
    glo_twice();
    sound_state(1, &now);
    sound_state(0, &drums_now);
    check(at_defaults(1, &now) && at_defaults(0, &drums_now), "the kit's GLO twice resets the kit, not the 808's undo");
    check(sim_export() == 0 && sim_import(GROOVE_PROJECT_BYTES) == 0, "the project loaded again");
    wait_ms(100);
    glo_twice();
    sound_state(1, &now);
    check(at_defaults(1, &now), "after a project loads, GLO twice resets instead of undoing");
    press(HOME);

    /* ---- Notices: every fixed one on every screen, the master's, and every Take and Density ---- */
    printf("-- notices\n");
    for (unsigned s = 0; s < 3; ++s) {
        press(s == 0 ? HOME : s == 1 ? EDIT : FX);
        for (unsigned i = 0; groove_screen_web_notice(i) == 0; ++i) wait_ms(40);
    }
    press(HOME);
    sim_control(3, 0, 0); wait_ms(60);       /* MASTER MUTED */
    sim_control(3, 0, 1023); wait_ms(60);    /* MASTER 100 / 100 */
    for (unsigned bank = 0; bank < 2; ++bank) {
        press(bank ? OCT_UP : OCT_DOWN);
        for (unsigned d = 0; d < 4; ++d)
            for (int i = 0; i < 42; ++i) turn(K1 + d, i < 21 ? 1 : -1);
    }

    /* ---- The screen painted pass by pass matches a full repaint of the same state ---- */
    printf("-- repaint\n");
    if (gen_play.step >= 0) press(PLAY);
    check(gen_play.step < 0, "the transport is stopped, so only painting can differ");
    press(HOME); press(OCT_DOWN);
    for (unsigned k = 0; k < 4; ++k) key(mute_keys[k]);         /* every lane and strip column dims */
    check(!stale_after("GEN"), "GEN, every drum muted: nothing stale");
    for (unsigned k = 0; k < 4; ++k) key(mute_keys[k]);
    press(OCT_UP);
    for (unsigned d = 0; d < 4; ++d) turn(K1 + d, 10);          /* each meter's last cell */
    check(!stale_after("GEN"), "GEN Densities at their densest: nothing stale");
    press(EDIT); press(OCT_UP);
    turn(SELECT, -8);
    for (unsigned r = 0; r < 7; ++r) turn(SELECT, 1);           /* the strip's bars change color */
    check(!stale_after("KIT"), "KIT sends, SELECT down every row: nothing stale");
    press(OCT_DOWN);
    /* Random turns, keys, pages and the bank coming and going, compared every third step. */
    srand(12345);
    unsigned stale_states = 0, compared = 0, bank_gone = 0;
    for (int i = 0; i < 600; ++i) {
        int a = rand() % 13;
        if (a < 6) { int d = rand() % 7 - 3; turn((unsigned)(rand() % 7), d ? d : 1); }
        else if (a == 6) press(rand() % 2 ? OCT_UP : OCT_DOWN);
        else if (a == 7) key(mute_keys[rand() % 4]);
        else if (a == 8) { unsigned p = (unsigned)(rand() % 3); press(p == 0 ? HOME : p == 1 ? EDIT : FX); }
        else if (a == 9) { static const unsigned white[8] = {0, 2, 4, 6, 7, 9, 11, 12}; key(white[rand() % 8]); }
        else if (a == 10) { sim_control(3, 0, rand() % 1024); wait_ms(30); }
        else if (a == 11 && rand() % 4 == 0) {
            if (!bank_gone) memset(sim_flash() + GROOVE_SAMPLE_OFFSET, 0xff, 4096), sim_sample_bank(512);
            else memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, demo_bank, sizeof demo_bank), sim_sample_bank(word(GROOVE_SAMPLE_OFFSET + 8));
            bank_gone = !bank_gone;
            wait_ms(100);
        } else wait_ms(50);
        if (rand() % 3) continue;
        ++compared;
        stale_states += stale_after(NULL) != 0;
    }
    if (bank_gone) {
        memcpy(sim_flash() + GROOVE_SAMPLE_OFFSET, demo_bank, sizeof demo_bank);
        sim_sample_bank(word(GROOVE_SAMPLE_OFFSET + 8));
    }
    printf("     (%u of %u random states stale)\n", stale_states, compared);
    check(!stale_states && compared > 100, "600 random steps: no state left stale pixels");

    /* ---- The intro: its beats, from the mockup "FM-1 Intro Screen", and what ends it. Every
     * other boot here skips it, as the browser simulator does unless asked (bit 1). ---- */
    printf("-- intro\n");
    intro_boot();
    intro_until(600);
    check(ink(0, 100, 240, 140) == 14 * 4 && ink(107, 130, 121, 134) == 14 * 4 && !gen_tab_shown(),
          "intro 0.6 s: the underscore alone, where the F will go");
    intro_until(950);
    check(!ink(0, 100, 240, 140), "intro 0.95 s: the cursor blinks off");
    intro_until(1650);
    shot("intro_typing");   /* 60 ms on, inside the fourth letter's 110 */
    check(ink(107, 106, 159, 134) > 4 * 60 && ink(162, 106, 240, 134) == 14 * 4 && ink(162, 130, 176, 134) == 14 * 4,
          "intro 1.71 s: Fran typed, the cursor on the next cell");
    intro_until(1820);
    check(ink(160, 106, 176, 134) > 60 && !ink(0, 100, 107, 140) && !ink(176, 100, 240, 140), "intro 1.82 s: Frank typed, no cursor");
    intro_until(1950);
    check(ink(73, 130, 87, 134) == 14 * 4 && !ink(0, 100, 73, 140), "intro 1.95 s: the cursor back at the start of the line");
    intro_until(2750);
    shot("intro_mark");
    /* Both coils stand on 12 px feet on the name's baseline, with ground between them, and the spark
     * hangs between their tops. */
    check(ink(63, 133, 75, 134) == 12 && ink(75, 118, 85, 136) == 0 && ink(85, 133, 97, 134) == 12 &&
          pixel(63, 133) == COILS && pixel(79, 107) == COILS && ink(75, 104, 85, 113) > 12 &&
          !ink(0, 95, 63, 140) && !ink(97, 95, 107, 140), "intro 2.8 s: Frank's two coils and their spark, clear of the name");
    check(only_colors((const uint16_t[]){PLUM, 0x6a0e, 0xa376, COILS}, 4) && pixels_of(COILS) > 1000, "the title is in Frank's two plums alone");
    intro_until(4170);
    shot("intro_dataset");
    check(!gen_tab_shown() && ink(0, 0, 240, 240) > 1000 && !ink(0, 0, 240, 40), "intro 4.2 s: the dataset's credit");
    check(only_colors((const uint16_t[]){SF_GROUND, 0x6b8c, 0xad54, SF_PAPER}, 4) && !ink(0, 0, 20, 240) && !ink(220, 0, 240, 240),
          "the dataset's credit is in the site's colors, inside its margins");
    intro_until(6170);
    shot("intro_credit");
    check(only_colors((const uint16_t[]){SF_GROUND, 0x736d, 0xad75, SF_PAPER, SF_PAD, SF_QUIET, SF_HAIR,
                                         0x6b8c, 0xad54, 0x5aea, 0x8450}, 11),
          "intro 6.2 s: the Sample Found screen is in the site's colors alone");
    check(pixels_of(SF_PAD) == 32 * 32 - 4 * 10 && pixel(24, 80) == SF_PAPER && pixel(48, 60) == SF_PAPER &&
          pixel(70, 80) == SF_PAPER, "the mark's three bars and its whole pad are up");
    intro_until(7520);
    check(!gen_tab_shown(), "intro 7.5 s: still the credit");
    intro_until(7670);
    check(gen_tab_shown(), "intro 7.7 s: GENERATE");
    intro_boot();
    intro_until(1000);
    press(PLAY);
    wait_ms(200);
    struct groove_view played = {0};
    groove_get_view(GEN_TRACK_808, 0, &played);
    check(gen_tab_shown() && !played.playing, "PLAY during the intro opens GENERATE and does nothing else");
    intro_boot();
    intro_until(500);
    int groove = gen_play.value[GEN_PLAY_GROOVE];
    struct groove_view twisted = {0};
    groove_get_view(GEN_TRACK_808, 0, &twisted);
    for (unsigned d = 0; d < 4; ++d) {     /* a hand's twist: detents over several passes */
        sim_control(2, PRESETS, 1);
        sim_control(2, SELECT, 1);
        intro_until(500 + 15 * (d + 1));
    }
    wait_ms(200);
    struct groove_view after = {0};
    groove_get_view(GEN_TRACK_808, 0, &after);
    check(gen_tab_shown() && gen_play.value[GEN_PLAY_GROOVE] == groove && after.tempo == twisted.tempo,
          "a knob twisted during the intro opens GENERATE and turns nothing");
    turn(PRESETS, 1);
    check(gen_play.value[GEN_PLAY_GROOVE] == groove + 1, "and a turn after it rests moves the groove");
    turn(PRESETS, -1);
    intro_boot();
    intro_until(500);
    unsigned heard = locals;
    key(0);
    wait_ms(200);
    check(gen_tab_shown() && locals == heard, "a key during the intro opens GENERATE and plays nothing");
    intro_boot();
    intro_until(1000);
    static const uint8_t start_message[1] = {0xfa}, stop_message[1] = {0xfc};
    fm1_midi_post(start_message, 1);
    wait_ms(200);
    groove_get_view(GEN_TRACK_808, 0, &played);
    check(gen_tab_shown() && played.playing, "MIDI Start during the intro opens GENERATE, playing");
    fm1_midi_post(stop_message, 1);
    wait_ms(100);
    intro_boot();
    intro_until(300);
    sim_control(3, 0, 600);
    intro_until(650);
    check(!gen_tab_shown() && ink(107, 130, 121, 134) == 14 * 4, "the master knob leaves the intro running");
    sim_control(3, 0, 1023);
    kit_library(demo_bank);

    boot(0);
    wait_ms(1000);
    press(HOME);
    midi_out();
    midi_clock();

    /* ---- Every string drawn fit its box ---- */
    const char *last;
    unsigned overflows = groove_screen_web_fit(&last, 0);
    check(!overflows, "every string drawn on every screen and notice fit its box");
    for (unsigned i = 0; i < overflows && i < 8; ++i) {
        groove_screen_web_fit(&last, i);
        printf("     (overflow: \"%s\")\n", last);
    }
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
