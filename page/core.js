/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * KB × FM-1: everything that needs no page, so page/test/run.sh can run it under the Mac's
 * JavaScriptCore beside M-VAVE's own workbench scripts. Samples only: WAVs in, the FM-1's kit out.
 *
 * The bank file itself is never written here. The page hands its slots to FM1Samples.pack, the
 * pinned workbench's own writer (sdk/Samples.js), which also runs the workbench's reader on what it
 * wrote, so every .fm1s the page saves or sends is the workbench's format by construction.
 *
 * cleanWav and toPcm16 are tools/fm1kit/fm1kit.py's clean_wav and to_pcm16, ported line for line;
 * page/test/run.sh holds them to fm1kit on every WAV in the Frank kits. */
(() => {
  'use strict';
  const RATE = 32000, CHUNK_FRAMES = 320, CHUNK_BYTES = 228, HEADER = 512;
  const CAPACITY = 446464;      // the most the workbench writes, header included (sdk/Samples.js)
  const REGION = 466944;        // the unit's whole sample region
  const MAX_FRAMES = Math.floor((REGION - HEADER) / CHUNK_BYTES) * CHUNK_FRAMES;
  const CAP_CHUNKS = Math.floor((CAPACITY - HEADER) / CHUNK_BYTES);
  const NAME_CHARS = 15;
  const MAX_FILE = 32 * 1024 * 1024, MAX_SOURCE_SECONDS = 120;    // the workbench's own WAV limits
  const FADE_FRAMES = RATE / 100;   // 10 ms, only on a sound the user trims (a builder's call)

  const fail = message => { throw new Error(message); };
  const chunks = frames => Math.ceil(frames / CHUNK_FRAMES);
  const bankBytes = frameList => HEADER + frameList.reduce((n, f) => n + chunks(f) * CHUNK_BYTES, 0);
  const seconds = frames => frames / RATE;
  /* The workbench's own rule (encodeBank): printable ASCII, 15 at most. */
  const slotName = s => String(s).replace(/[^\x20-\x7e]/g, '_').slice(0, NAME_CHARS);
  const ascii = (u8, at, n) => String.fromCharCode(...u8.subarray(at, at + n));

  /* ---------------------------------------------------------------- WAV
   * The WAV's fmt and data chunks alone, rewritten with sizes that agree (fm1kit's clean_wav).
   * Every WAV in Empire Breaks has a RIFF size 524 bytes short of the file, because the MPC's own
   * chunks weren't counted, while the data chunk runs whole to the end. A decoder that trusts the
   * RIFF size drops the last 2 ms, which would be a trim. The data chunk is the authority, in whole
   * frames. A data chunk that claims more bytes than the file holds is refused: the end is gone. */
  function cleanWav(bytes) {
    const d = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    if (d.length < 12 || ascii(d, 0, 4) !== 'RIFF' || ascii(d, 8, 4) !== 'WAVE') fail('It isn\'t a WAV file.');
    const v = new DataView(d.buffer, d.byteOffset, d.byteLength);
    let i = 12, fmt = null, data = null;
    while (i + 8 <= d.length && (!fmt || !data)) {
      const id = ascii(d, i, 4), n = v.getUint32(i + 4, true);
      if (id === 'fmt ' && !fmt && n >= 16) fmt = d.subarray(i + 8, i + 8 + n);
      else if (id === 'data' && !data) {
        if (i + 8 + n > d.length) fail('The file is cut short: its audio claims ' + n + ' bytes, but the file ends after ' + (d.length - i - 8) + '.');
        data = d.subarray(i + 8, i + 8 + n);
      }
      i += 8 + n + (n & 1);
    }
    if (!fmt || !data || fmt.length < 16) fail('The WAV has no whole format or audio section.');
    const f = new DataView(fmt.buffer, fmt.byteOffset, fmt.byteLength);
    const channels = f.getUint16(2, true), rate = f.getUint32(4, true), align = f.getUint16(12, true);
    if (!channels || !rate || !align) fail('The WAV\'s format section has no channels, rate or frame size.');
    const frames = Math.floor(data.length / align), body = frames * align;
    const fpad = fmt.length & 1, dpad = body & 1, size = 4 + 8 + fmt.length + fpad + 8 + body + dpad;
    const out = new Uint8Array(8 + size), o = new DataView(out.buffer);
    out.set([82, 73, 70, 70]); o.setUint32(4, size, true); out.set([87, 65, 86, 69, 102, 109, 116, 32], 8);
    o.setUint32(16, fmt.length, true); out.set(fmt, 20);
    let at = 20 + fmt.length + fpad;
    out.set([100, 97, 116, 97], at); o.setUint32(at + 4, body, true); out.set(data.subarray(0, body), at + 8);
    const stale = v.getUint32(4, true) + 8 < d.length;
    return {wav: out, channels, rate, frames, stale};
  }

  /* Channels averaged to mono, each sample round(v * 32768) clamped: what the workbench's own WAV
   * import does (sdk/Samples.js, replaceSelected). No dither, as there. */
  function toPcm16(channels) {
    const n = channels[0].length, pcm = new Int16Array(n), c = channels.length;
    for (let i = 0; i < n; i++) {
      let s = 0;
      for (let k = 0; k < c; k++) s += channels[k][i] / c;
      if (!Number.isFinite(s)) fail('The WAV holds a value that isn\'t a number.');
      const r = Math.round(s * 32768);
      pcm[i] = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
    }
    return pcm;
  }

  /* A WAV to 32 kHz mono 16-bit, the way the workbench imports one: the browser decodes it at the
   * bank's rate. Browsers only; the Mac test doesn't reach this. */
  async function decodeWav(bytes) {
    const raw = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    if (raw.length > MAX_FILE) fail('The WAV is over 32 MB.');
    const clean = cleanWav(raw);
    if (clean.frames / clean.rate > MAX_SOURCE_SECONDS) fail('The WAV is longer than 2 minutes. Trim it first.');
    if (!clean.frames) fail('The WAV holds no audio.');
    const Offline = globalThis.OfflineAudioContext || globalThis.webkitOfflineAudioContext;
    const ctx = new Offline(1, 1, RATE), ab = clean.wav.buffer.slice(0);
    let buffer;
    try { buffer = await new Promise((resolve, reject) => { const p = ctx.decodeAudioData(ab, resolve, reject); if (p && p.then) p.then(resolve, reject); }); }
    catch (_) { fail('This browser can\'t read that WAV. Export it as 16-bit, 24-bit or 32-bit float PCM and try again.'); }
    const list = [];
    for (let k = 0; k < buffer.numberOfChannels; k++) list.push(buffer.getChannelData(k));
    return {pcm: toPcm16(list), stale: clean.stale, sourceRate: clean.rate, sourceChannels: clean.channels};
  }

  /* The first `end` frames, with a 10 ms fade to silence when that cuts the sound short. */
  function trimmed(pcm, end) {
    if (end >= pcm.length) return pcm;
    const out = pcm.slice(0, end), fade = Math.min(FADE_FRAMES, end);
    for (let i = 0; i < fade; i++) out[end - fade + i] = Math.round(out[end - fade + i] * (fade - 1 - i) / fade);
    return out;
  }

  /* What a slot stores: the first `end` frames as trimmed() keeps them, and, for a reversed slot, those
   * frames turned around, so the trim and its fade still apply to the original's end and the part kept is
   * what plays backward (Reverse, asked for 2026-11-08). Always a copy when reversed. */
  function stored(pcm, end, rev) {
    const kept = trimmed(pcm, end);
    return rev ? kept.slice().reverse() : kept;
  }

  /* The loudest sample in each of n even stretches, 0 to 1, for drawing. */
  function peaks(pcm, n) {
    const out = new Array(n).fill(0);
    if (!pcm.length) return out;
    for (let k = 0; k < n; k++) {
      const a = Math.floor(k * pcm.length / n), b = Math.max(a + 1, Math.floor((k + 1) * pcm.length / n));
      let m = 0;
      for (let i = a; i < b && i < pcm.length; i++) { const x = pcm[i] < 0 ? -pcm[i] : pcm[i]; if (x > m) m = x; }
      out[k] = m / 32768;
    }
    return out;
  }

  /* ---------------------------------------------------------------- paths */
  const baseName = p => { const s = String(p).replace(/\\/g, '/'); return s.slice(s.lastIndexOf('/') + 1); };
  const stem = p => baseName(p).replace(/\.[^.]*$/, '');
  const isJunk = path => { const n = baseName(path); return !n || n === '.DS_Store' || n.startsWith('._') || String(path).includes('__MACOSX'); };

  globalThis.FM1Kit = {
    RATE, CHUNK_FRAMES, CHUNK_BYTES, HEADER, CAPACITY, MAX_FRAMES, CAP_CHUNKS, NAME_CHARS, FADE_FRAMES,
    chunks, bankBytes, seconds, slotName, cleanWav, toPcm16, decodeWav, trimmed, stored, peaks, baseName, stem, isJunk,
  };
})();
