/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * KB × FM-1: the FM-1's sample bank over USB, through M-VAVE's own connection. FM1Web.Library
 * (sdk/WebUpdate.js, unchanged) opens the ports and frames, sends, retries and answers every message
 * here; only which commands go, and in what order, is this page's. M-VAVE's samplesRead and
 * samplesWrite handle one kit of eight slots, so for a bank of several kits the page sends the same
 * commands itself, as Frank × FM-1 answers them (app/transfer.c, app/samples.c):
 *   11  the bank's state and kit 1's length, which M-VAVE's tools read as the whole bank
 *   12  begin a bank of n bytes; the FM-1 erases the bank's commit word first, so from here until
 *       finish it has no kit to play
 *   13  128 bytes at an offset, in order
 *   14  finish: the FM-1 checks the index and every kit by its own CRC, then commits. FM1_FLASH_BUSY
 *       means nothing was committed and finish goes again; any other error is a failed write
 *   15  64 bytes read at an offset
 *   16  cancel a write
 *   23  the whole bank: its state, its length, how many kits, which one plays, and the most kits it
 *       holds. Only Frank × FM-1 has it; M-VAVE's Open firmware answers it as an unknown command.
 * The update protocol's identity question (command 17 in sdk/WebUpdate.js's other framing) is asked
 * with M-VAVE's own frame and parse. */
(() => {
  'use strict';
  const BUSY = 64 + 3;          // a reply's status for FM1_FLASH_BUSY (-3), as app/transfer.c codes it
  const UNKNOWN = 71;           // GROOVE_PROJECT_INVALID: the answer to a command the firmware lacks
  /* Well inside the 10 s the FM-1 waits after the last 128 bytes before it gives a write up; finish
     attempts don't restart that wait (app/samples.c, changed_at). */
  const FINISH_TRIES = 40, FINISH_WAIT = 100;
  const KIT_HEAD = 256;         // a kit's header up to its eighth slot: length, CRC, slots and names
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const le4 = n => [n & 255, n >>> 8 & 255, n >>> 16 & 255, n >>> 24 & 255];
  const u32 = (d, at) => (d[at] | d[at + 1] << 8 | d[at + 2] << 16 | d[at + 3] << 24) >>> 0;
  const text = (d, at, n) => { let s = ''; for (let i = 0; i < n && d[at + i]; i++) s += String.fromCharCode(d[at + i]); return s; };
  const fail = (message, extra) => { throw Object.assign(new Error(message), extra || {}); };
  const aborted = signal => { if (signal && signal.aborted) fail('Stopped.', {name: 'AbortError'}); };

  /* Command 23, or null from firmware that doesn't have it. */
  async function bankInfo(lib) {
    let info;
    try { info = await lib.query(23); }
    catch (e) { if (e.deviceCode === UNKNOWN) return null; throw e; }
    if (info.length !== 8 || info[0] > 4) fail('The FM-1 described its bank in a way this page doesn\'t know.');
    return {state: info[0], bytes: u32(info, 1), kits: info[5], playing: info[6], most: info[7]};
  }
  /* What the connected firmware can take. Several kits only when command 23 answers, says it holds
   * more than one, and the capability reply (command 22, read by FM1Web.Library on connect) gives
   * the bank cap this page builds for. */
  async function probe(lib) {
    const bank = await bankInfo(lib);
    const several = !!bank && bank.most >= 2 && lib.sampleCapacity === FM1Library.CAPACITY;
    return {several, most: several ? Math.min(bank.most, FM1Library.KITS) : 1, bank};
  }
  /* The identity the unit reports, as M-VAVE's updater asks it (sdk/WebUpdate.js, Updater.open), on
   * the project library's own ports, which stay open. '' when it doesn't answer. */
  async function identity(lib, ms = 750) {
    const link = lib.link;
    for (let attempt = 0; attempt < 2 && link && !link.lost; attempt++) {
      const got = await new Promise(resolve => {
        let timer = 0;
        const on = ev => { const p = FM1Web.parse(ev.data); if (p && p.command === 17 && p.data.length === 27) done(p.data); };
        const done = v => { clearTimeout(timer); link.input.removeEventListener('midimessage', on); resolve(v); };
        timer = setTimeout(() => done(null), ms);
        link.input.addEventListener('midimessage', on);
        try { link.output.send(FM1Web.frame(17)); } catch (_) { done(null); }
      });
      if (got) { const s = text(got, 0, 27); return /^[\x20-\x7e]{1,27}$/.test(s) ? s : ''; }
    }
    return '';
  }
  /* The identity of a unit that has no project library, through M-VAVE's own updater, which opens
   * the ports, asks, and closes them again. '' when nothing answers. */
  async function identityWithout(access) {
    try {
      const device = await new FM1Web.Updater(access, {}).discover();
      if (!device) return '';
      await device.link.close().catch(() => {});
      return device.identity;
    } catch (_) { return ''; }
  }

  async function readRange(lib, at, n, progress, signal) {
    const out = new Uint8Array(n);
    for (let i = 0; i < n; i += 64) {
      aborted(signal);
      const k = Math.min(64, n - i), part = await lib.query(15, [...le4(at + i), k]);
      if (part.length !== k) fail('The FM-1 sent part of its bank.');
      out.set(part, i);
      if (progress) progress((i + k) / n);
    }
    return out;
  }
  /* Which kits the FM-1 holds now, from their headers and the index: names, CRCs and slot lengths. */
  async function listKits(lib, info) {
    const head = await readRange(lib, 0, KIT_HEAD), first = u32(head, 8), kits = [];
    const slotsOf = h => [...Array(8)].map((_, i) => ({frames: u32(h, 32 + i * 28 + 4), name: text(h, 32 + i * 28 + 12, 16)}));
    kits.push({crc: u32(head, 12), name: '', slots: slotsOf(head)});
    if (info.bytes > first) {
      const index = await readRange(lib, first, FM1Library.INDEX);
      kits[0].name = text(index, 36, 12);
      for (let k = 1; k < info.kits; k++) {
        const at = u32(index, 32 + k * 16), h = await readRange(lib, at, KIT_HEAD);
        kits.push({crc: u32(h, 12), name: text(index, 32 + k * 16 + 4, 12), slots: slotsOf(h)});
      }
    }
    return kits;
  }
  /* The whole bank, every kit, as one .fm1s, checked by the page's own reader. */
  async function readBank(lib, progress, signal) {
    const info = await bankInfo(lib);
    if (!info || info.state !== 2) fail('The FM-1\'s bank isn\'t ready to read.');
    const data = await readRange(lib, 0, info.bytes, progress, signal);
    FM1Library.read(data);
    return data;
  }
  /* A bank of one or more kits, written and then read back whole and compared. A failure carries the
   * stage it stopped at, so the page can say what the FM-1 holds: 'before' (nothing sent that changes
   * it), 'begin' (command 12 sent: from here the FM-1 has no kit until a commit), 'writing',
   * 'finishing' (command 14) or 'committed' (the new bank is in, and its check failed). */
  async function writeBank(lib, data, progress = () => {}) {
    let stage = 'before', committed = false, busy = 0;
    try {
      const wanted = FM1Library.read(data);           // the page's own checks, before the FM-1 is touched
      const before = await bankInfo(lib);
      if (!before) fail('This FM-1\'s firmware has no kit library.');
      if (before.state === 1 || before.state === 3) fail('The FM-1 is still busy with its bank. Try again in a moment.');
      if (wanted.kits.length > before.most) fail('This FM-1 holds ' + before.most + ' kits at most.');
      const n = data.length;
      if (n > FM1Library.CAPACITY) fail('The bank is longer than the FM-1 holds.');
      try {
        stage = 'begin';
        await lib.query(12, le4(n));
        stage = 'writing';
        for (let at = 0; at < n; at += 128) {
          await lib.query(13, [...le4(at), ...data.subarray(at, at + 128)]);
          progress(Math.min(at + 128, n) / n * 0.6);
        }
        stage = 'finishing';
        for (;;) {
          try { await lib.query(14); break; }
          catch (e) {
            if (e.deviceCode !== BUSY || busy >= FINISH_TRIES) throw e;
            busy++;
            await sleep(FINISH_WAIT);
          }
        }
        committed = true;
        stage = 'committed';
      } finally {
        /* A write that stopped short is canceled, as M-VAVE's samplesWrite does, so the FM-1 doesn't
         * wait out its 10 s for the rest. After a commit there's nothing to cancel. */
        if (stage !== 'before' && !committed && lib.link && !lib.link.lost) await lib.query(16).catch(() => {});
      }
      const after = await bankInfo(lib);
      if (!after || after.state !== 2 || after.bytes !== n || after.kits !== wanted.kits.length)
        fail('The FM-1 took the bank but reports ' + (after ? after.kits + ' kits in ' + after.bytes + ' bytes' : 'nothing') + '. Write it again.');
      const back = await readRange(lib, 0, n, v => progress(0.6 + v * 0.39));
      if (back.some((x, i) => x !== data[i])) fail('The FM-1 reads back other bytes than were written. Write it again.');
      progress(1);
      return {info: after, busy};
    } catch (e) {
      throw Object.assign(e instanceof Error ? e : new Error(String(e)), {stage});
    }
  }

  globalThis.FM1Transfer = {BUSY, UNKNOWN, bankInfo, probe, identity, identityWithout, listKits, readBank, writeBank};
})();
