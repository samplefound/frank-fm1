/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* Frank for FM-1: the kits' own KIT values, in the last two of the four sectors the DX7 library
 * used (Generate's record has the first two). SAVE writes the copy that isn't the newest, so a power
 * cut or a failed write mid-save leaves the last one whole. Boot reads the newest valid copy. */
#include "kits.h"
#include "instrument.h"
#include <stddef.h>
#include <string.h>

enum { KITS_MAGIC = 0x4b474d46U, KITS_VERSION = 1, KITS_COPIES = 2,
       KITS_OFFSET = GROOVE_LIBRARY_OFFSET + 2 * FM1_FLASH_SECTOR_BYTES };
_Static_assert(KITS_OFFSET + KITS_COPIES * FM1_FLASH_SECTOR_BYTES <= GROOVE_TUNING_OFFSET,
               "the kits' copies stay inside the DX7 library's sectors");
struct kits_record {
    uint32_t magic, version, sequence, crc;
    uint32_t chosen, reserved;
    struct kit_values kit[KITS_KEPT];
};
_Static_assert(sizeof(struct kits_record) <= FM1_FLASH_SECTOR_BYTES, "one copy fits a sector");
static struct kits_record live, scratch;
static int newest = -1;             /* the copy in flash that holds what was saved last, or -1 */
static uint32_t newest_sequence;
static unsigned changed;

static uint32_t record_crc(const struct kits_record *r)
{
    static const uint8_t zero[4] = {0};
    uint32_t c = groove_crc32(~0U, r, offsetof(struct kits_record, crc));
    c = groove_crc32(c, zero, sizeof zero);
    return ~groove_crc32(c, &r->chosen, sizeof *r - offsetof(struct kits_record, chosen));
}
int kits_boot(void)
{
    int found = -1;
    for (unsigned i = 0; i < KITS_COPIES; ++i) {
        int e = fm1_flash_read(KITS_OFFSET + i * FM1_FLASH_SECTOR_BYTES, &scratch, sizeof scratch);
        if (e == FM1_FLASH_BUSY) return e;
        if (e || scratch.magic != KITS_MAGIC || scratch.version != KITS_VERSION || scratch.reserved ||
            scratch.crc != record_crc(&scratch))
            continue;
        if (found < 0 || (int32_t)(scratch.sequence - newest_sequence) > 0) {
            live = scratch;
            found = (int)i;
            newest_sequence = scratch.sequence;
        }
    }
    newest = found;
    if (found < 0) memset(&live, 0, sizeof live);
    changed = 0;
    return 0;
}
uint32_t kits_chosen(void) { return live.chosen; }
void kits_choose(uint32_t id)
{
    if (live.chosen != id) changed = 1;
    live.chosen = id;
}
const struct kit_values *kits_find(uint32_t id)
{
    for (unsigned i = 0; id && i < KITS_KEPT; ++i)
        if (live.kit[i].id == id) return &live.kit[i];
    return NULL;
}
void kits_keep(const struct kit_values *v, const uint32_t present[], unsigned count)
{
    if (!v->id) return;
    struct kit_values *to = NULL;
    for (unsigned i = 0; !to && i < KITS_KEPT; ++i)
        if (live.kit[i].id == v->id) to = &live.kit[i];
    for (unsigned i = 0; !to && i < KITS_KEPT; ++i)
        if (!live.kit[i].id) to = &live.kit[i];
    for (unsigned i = 0; !to && count && i < KITS_KEPT; ++i) {      /* none over, with no bank to say */
        unsigned here = 0;
        for (unsigned k = 0; k < count; ++k) here |= present[k] == live.kit[i].id;
        if (!here && live.kit[i].id != live.chosen) to = &live.kit[i];
    }
    if (!to || !memcmp(to, v, sizeof *v)) return;
    *to = *v;
    changed = 1;
}
unsigned kits_dirty(void) { return changed; }
void kits_settle(void)
{
    if (newest < 0) changed = 0;
}
int kits_save(void)
{
    if (!changed) return 0;
    unsigned target = newest == 0;
    live.magic = KITS_MAGIC;
    live.version = KITS_VERSION;
    live.reserved = 0;
    live.sequence = newest >= 0 ? newest_sequence + 1U : 1U;
    live.crc = record_crc(&live);
    uint32_t address = KITS_OFFSET + target * FM1_FLASH_SECTOR_BYTES;
    int r = fm1_flash_erase(address);
    if (!r) r = fm1_flash_write(address, &live, sizeof live);
    if (r) return r;
    newest = (int)target;
    newest_sequence = live.sequence;
    changed = 0;
    return 0;
}
