/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * KB × FM-1: several kits in one sample bank, written and read the way Frank × FM-1 reads
 * them (app/samples.c), and the preview's routing of Frank's hits to a kit's slots, the way the
 * FM-1's player routes them (app/generate/gen_play.c). Nothing here needs a page, so
 * page/test/banks.js runs it under the Mac's JavaScriptCore beside M-VAVE's workbench scripts.
 *
 * The bank, read from app/samples.c (laid out on 2026-10-24):
 *   kit 1       an ordinary one-kit bank, byte for byte what FM1Samples.pack writes, so M-VAVE's tools
 *               and older firmware see it alone and leave the bank be
 *   the index   288 bytes right after kit 1: 'FM1L', version 1, the whole bank's length, the index's
 *               own CRC (taken with that field zero), kit 1's CRC, how many kits, two zero words, then
 *               16 entries of 16 bytes, each a kit's place in the bank (kit 1's is 0) and its name,
 *               ten characters at most in 12 bytes
 *   kits 2 on   each an ordinary bank again, checked by its own CRC, one after another to the end
 * All of it within 446,464 bytes, the most the pinned workbench lets a bank hold. A one-kit bank with
 * no index is still a library of one, as M-VAVE's tools and older firmware write it. Every kit is
 * checked by FM1Samples.read, the workbench's own reader, which checks at least what app/samples.c's
 * bank_ok, chunks_ok and CRC check. */
(() => {
  'use strict';
  const HEADER = 512, INDEX = 288, MAGIC = 0x4c314d46, VERSION = 1, KITS = 16, NAME_CHARS = 10, NAME_BYTES = 12;
  const CAPACITY = 446464;      // GROOVE_SAMPLE_LIMIT in app/instrument.h
  const CHUNK_BYTES = 228, CHUNK_FRAMES = 320, RATE = 32000;
  const fail = message => { throw new Error(message); };
  const u32 = (d, at) => (d[at] | d[at + 1] << 8 | d[at + 2] << 16 | d[at + 3] << 24) >>> 0;
  const put32 = (d, at, v) => { d[at] = v & 255; d[at + 1] = v >>> 8 & 255; d[at + 2] = v >>> 16 & 255; d[at + 3] = v >>> 24 & 255; };
  const crcOf = bank => u32(bank, 12);
  const same = (a, b) => a.length === b.length && a.every((x, i) => x === b[i]);

  /* ---------------------------------------------------------------- names
   * What the KIT screen's face draws (app/letters.h): space to the underscore, and a to z,
   * drawn as capitals. Ten at most, what the SOUND line holds (app/samples.c, library_check). */
  const drawable = c => (c >= 32 && c <= 95) || (c >= 97 && c <= 122);
  const nameOk = s => typeof s === 'string' && s.length <= NAME_CHARS && [...s].every(ch => ch.length === 1 && drawable(ch.charCodeAt(0)));
  /* A screen name from a kit's name: capitals, only what the face draws, one space at a time, and cut
   * to ten as the library mockup cut them, without a space or separator (- _ . , : ; /) left dangling
   * where the cut fell. Brackets and quotes stay, so a cut can't strip a closing one. */
  /* An accented letter keeps its letter, and the ones that don't come apart are spelled out. */
  const SPELLED = {'\u00d8': 'O', '\u00f8': 'o', '\u00c6': 'AE', '\u00e6': 'ae', '\u0152': 'OE', '\u0153': 'oe', '\u00df': 'ss', '\u0141': 'L', '\u0142': 'l', '\u0110': 'D', '\u0111': 'd', '\u00d0': 'D', '\u00f0': 'd', '\u00de': 'TH', '\u00fe': 'th', '\u0131': 'i'};
  const plain = s => String(s).normalize('NFD').replace(/[\u0300-\u036f]/g, '').replace(/[^\x00-\x7f]/g, c => SPELLED[c] || c);
  function screenName(s) {
    const up = plain(s).toUpperCase().replace(/[^\x20-\x5f]/g, '').replace(/ +/g, ' ').trim();
    return up.length <= NAME_CHARS ? up : up.slice(0, NAME_CHARS).replace(/[ \-_.,:;\/]+$/, '');
  }

  /* ---------------------------------------------------------------- one kit
   * A kit is an ordinary one-kit bank. Its CRC is the kit's id on the FM-1 (app/kits.c keeps each
   * kit's KIT values by it). */
  function kit(bank) {
    if (!(bank instanceof Uint8Array)) fail('A kit has to be the bytes of a kit file.');
    if (u32(bank, 8) !== bank.length) fail('That kit file holds more than one kit.');
    const entries = FM1Samples.read(bank);
    const chunks = entries.reduce((n, e) => n + Math.ceil(e.frames / CHUNK_FRAMES), 0);
    return {crc: crcOf(bank), entries, chunks, seconds: chunks * CHUNK_FRAMES / RATE};
  }

  /* ---------------------------------------------------------------- the bank
   * assemble lays the kits out and checks nothing, so the tests can make banks the FM-1 must refuse;
   * pack checks everything first and reads its own result back. */
  function assemble(banks, names) {
    const n = banks.length;
    if (n < 1 || n > KITS) fail('An index holds 1 to 16 kits.');
    const first = banks[0].length, total = banks.reduce((sum, b) => sum + b.length, 0) + INDEX;
    const out = new Uint8Array(total), ix = first;
    out.set(banks[0], 0);
    put32(out, ix, MAGIC); put32(out, ix + 4, VERSION); put32(out, ix + 8, total);
    put32(out, ix + 16, crcOf(banks[0])); put32(out, ix + 20, n);
    let at = first + INDEX;
    for (let k = 0; k < n; k++) {
      const entry = ix + 32 + k * 16, name = String(names[k] || '');
      if (k) { put32(out, entry, at); out.set(banks[k], at); at += banks[k].length; }
      for (let i = 0; i < name.length && i < NAME_BYTES; i++) out[entry + 4 + i] = name.charCodeAt(i) & 255;
    }
    put32(out, ix + 12, FM1Web.crc32(out.subarray(ix, ix + INDEX)));
    return out;
  }
  const bytesFor = banks => banks.reduce((sum, b) => sum + b.length, 0) + INDEX;
  /* kits: [{bank, name}], in the order PRESETS steps through them. */
  function pack(kits) {
    if (!kits.length) fail('The list has no kits on it.');
    if (kits.length > KITS) fail('The FM-1 holds 16 kits at most.');
    kits.forEach((k, i) => {
      kit(k.bank);
      if (!nameOk(k.name)) fail('Kit ' + (i + 1) + '\'s screen name has a character the FM-1 can\'t draw, or more than 10.');
    });
    const total = bytesFor(kits.map(k => k.bank));
    if (total > CAPACITY) fail('The kits are ' + over(total) + ' over what the FM-1 holds.');
    const data = assemble(kits.map(k => k.bank), kits.map(k => k.name)), back = read(data);
    if (back.kits.length !== kits.length || back.kits.some((k, i) => k.name !== kits[i].name || !same(k.bank, kits[i].bank)))
      fail('The bank didn\'t read back as written.');
    return data;
  }

  /* A .fm1s, or a bank read off the FM-1: a library of one or more kits, or a refusal that says why.
   * The index is held to every rule app/samples.c's index_read and library_check hold it to. */
  function read(data) {
    if (!(data instanceof Uint8Array) || data.length < HEADER) fail('It isn\'t an FM-1 kit file.');
    const first = u32(data, 8);
    if (first === data.length) { const b = data.slice(); kit(b); return {indexed: false, bytes: data.length, kits: [{bank: b, name: '', crc: crcOf(b)}]}; }
    if (first < HEADER || first + INDEX > data.length) fail('It isn\'t an FM-1 kit file.');
    const bank1 = data.slice(0, first);
    kit(bank1);
    const ix = first, word = i => u32(data, ix + i * 4), kits = word(5), total = word(2);
    if (word(0) !== MAGIC || word(1) !== VERSION) fail('It holds a kit and more after it, but no kit list the FM-1 reads.');
    const index = data.slice(ix, ix + INDEX);
    put32(index, 12, 0);
    if (FM1Web.crc32(index) !== word(3)) fail('Its kit list fails its check.');
    if (word(4) !== crcOf(bank1)) fail('Its kit list belongs to another first kit.');
    if (kits < 1 || kits > KITS) fail('Its kit list names ' + kits + ' kits; the FM-1 holds 1 to 16.');
    if (total < first + INDEX || total > CAPACITY) fail('It\'s longer than the FM-1 holds.');
    if (total !== data.length) fail('Its length isn\'t the one its kit list gives.');
    if (word(6) || word(7) || word(8)) fail('Its kit list has fields the FM-1 doesn\'t know.');
    const out = [];
    for (let k = 0; k < KITS; k++) {
      const entry = ix + 32 + k * 16, at = u32(data, entry), name = data.subarray(entry + 4, entry + 16);
      if (name[10] || name[11] || (k >= kits && (at || name[0]))) fail('Its kit list has a name or place it can\'t have.');
      let text = '';
      for (let i = 0; name[i]; i++) {
        if (!drawable(name[i])) fail('A kit name has a character the FM-1 can\'t draw.');
        text += String.fromCharCode(name[i]);
      }
      if (k < kits) out.push({at, name: text});
    }
    let at = first + INDEX;
    out[0].bank = bank1;
    for (let k = 1; k < kits; k++) {
      if (out[k].at !== at || total - at < HEADER) fail('Kit ' + (k + 1) + ' isn\'t where the kit list puts it.');
      const bytes = u32(data, at + 8);
      if (bytes < HEADER || bytes > total - at) fail('Kit ' + (k + 1) + ' runs past the end.');
      out[k].bank = data.slice(at, at + bytes);
      kit(out[k].bank);
      at += bytes;
    }
    if (at !== total) fail('There\'s more after the last kit.');
    return {indexed: true, bytes: total, kits: out.map(k => ({bank: k.bank, name: k.name, crc: crcOf(k.bank)}))};
  }

  /* Bank time: what's past kit 1's header, in 10 ms blocks of 228 bytes, so a header or the index
   * counts for the bytes it takes. The bank holds 1955 whole blocks, 19.55 s. */
  const units = bytes => (bytes - HEADER) / CHUNK_BYTES;
  const CAP_UNITS = units(CAPACITY);
  const over = bytes => (Math.ceil(units(bytes) - CAP_UNITS) / 100).toFixed(2) + ' s';

  /* ---------------------------------------------------------------- the preview's routing
   * The player's own (app/generate/gen_play.c, route and rebuild): each Frank pad to its kit slot,
   * an empty ghost kick, ghost snare or pedal hat to the kick, snare or closed hat, every other empty
   * slot silent, and two hits on one slot in one 16th merged into the louder, at its own time. hits
   * is page/grooves.js's flat list of tick, pad, velocity; filled says which of the 8 slots hold a
   * sample. page/test/banks.js holds this to the player itself on every way of filling the kit. */
  const NONE = 255, STEP_TICKS = 240, GATE = STEP_TICKS / 2;
  const SLOT_OF_PAD = [3, NONE, 4, NONE, 0, 1, 6, 7, 2, NONE, NONE, NONE, NONE, NONE, NONE, NONE];
  const FALLBACK = [NONE, NONE, 1, 0, 6, NONE, NONE, NONE];
  function route(hits, filled) {
    const slotOf = s => { if (!filled[s]) s = FALLBACK[s]; return s < 8 && filled[s] ? s : NONE; };
    const dest = SLOT_OF_PAD.map(s => s === NONE ? NONE : slotOf(s)), out = [];
    for (let k = 0; k + 2 < hits.length; k += 3) {
      const tick = hits[k], pad = hits[k + 1], vel = hits[k + 2], d = dest[pad];
      if (d === NONE) continue;
      let i = 0;
      while (i < out.length && !(Math.floor((out[i].tick + GATE) / STEP_TICKS) === Math.floor((tick + GATE) / STEP_TICKS) && dest[out[i].pad] === d)) i++;
      if (i === out.length) out.push({tick: 0, pad: 0, vel: 0});
      if (vel > out[i].vel) out[i] = {tick, pad, vel};
    }
    return out.map(h => ({tick: h.tick, slot: dest[h.pad], vel: h.vel}));
  }

  globalThis.FM1Library = {
    HEADER, INDEX, KITS, NAME_CHARS, CAPACITY, CAP_UNITS, CHUNK_BYTES,
    nameOk, screenName, plain, kit, assemble, pack, read, bytesFor, units, over, crcOf, route,
  };
})();
