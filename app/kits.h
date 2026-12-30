/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* Frank for FM-1: each kit in the bank keeps its own KIT values (Worn PK, 2026-10-24), kept by
 * the kit's own CRC so they follow it wherever it sits in the bank. SAVE writes them with which kit
 * plays, beside Generate's record, in two copies so a power cut mid-save leaves the other. */
#ifndef FM1_KITS_H
#define FM1_KITS_H
#include <stdint.h>

enum { KITS_KEPT = 24, KIT_SLOTS = 8, KIT_TRACKS = 4, KIT_TONES = 6 };
struct kit_values {
    uint32_t id;                            /* the kit's CRC (groove_samples_kit_id), 0 for none */
    uint8_t tone[KIT_SLOTS][KIT_TONES];     /* each slot's sampler values, by slot */
    uint8_t sends[KIT_TRACKS][2], volume[KIT_TRACKS], pan[KIT_TRACKS];   /* the kit's four tracks */
};
int kits_boot(void);                        /* reads the newest copy; FM1_FLASH_BUSY to try again */
uint32_t kits_chosen(void);                 /* the kit that played at the last SAVE, 0 for none */
void kits_choose(uint32_t id);
const struct kit_values *kits_find(uint32_t id);
/* Keeps v, over its own earlier values, else in a free entry, else over a kit not in present, which
 * is the ready bank's kits; with no bank to say, it's dropped instead. */
void kits_keep(const struct kit_values *v, const uint32_t present[], unsigned count);
unsigned kits_dirty(void);                  /* changed since the last SAVE */
void kits_settle(void);                     /* with no copy in flash, what's kept now counts as saved */
int kits_save(void);                        /* writes nothing when nothing changed */
#endif
