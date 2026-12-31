/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * KB × FM-1's page script: the kit editor, the library of kits, the preview, files out, and the
 * FM-1. Samples only: WAVs go on slots, and a .fm1s (the FM-1's own kit file) opens whole, as one kit
 * or as a library of several. */
'use strict';
const K = FM1Kit, L = FM1Library, T = FM1Transfer, G = FM1Grooves, $ = id => document.getElementById(id);
const IS_IOS = /iP(hone|ad|od)/.test(navigator.userAgent) || (navigator.maxTouchPoints > 1 && /Mac/.test(navigator.platform));
const esc = s => String(s).replace(/[&<>"']/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]));
/* M-VAVE's messages are Chinese at the source; FM1I18n (sdk/I18n.js) gives their own English. */
const tr = e => { const m = String(e && e.message || e); return globalThis.FM1I18n ? FM1I18n.t(m) : m; };
const plural = (n, one, many) => n + ' ' + (n === 1 ? one : many || one + 's');

/* The kit's eight slots in the file's order, as M-VAVE's workbench numbers them, each with its part on
   Frank × FM-1 (app/screen.c part_names and part_slots) and the white key that plays it there. On
   Frank an empty ghost kick, ghost snare or pedal hat plays the kick, snare or closed hat instead
   (app/generate/gen_play.c FALLBACK); every other empty part is silent. Each slot is labeled by its part
   first, with the slot as a bracketed index, FRANK: KICK [S1] (settled 2026-11-08). An empty slot shows
   what it plays by the part's own label (show), "Empty: plays CL HAT", which fits the slot at every width
   where "plays the closed hat" was cut off (the commissioning critic, 2026-11-09); a screen reader still
   hears it in words (idle). */
const SLOTS = [
  {gen: 'KICK', key: 1, color: 'kick', sq: 'k', idle: 'silent', show: 'silent'},
  {gen: 'SNARE', key: 3, color: 'snare', sq: 's', idle: 'silent', show: 'silent'},
  {gen: 'GH SNARE', key: 4, color: 'snare', sq: 's', idle: 'plays the snare', show: 'plays SNARE'},
  {gen: 'GH KICK', key: 2, color: 'kick', sq: 'k', idle: 'plays the kick', show: 'plays KICK'},
  {gen: 'PD HAT', key: 7, color: 'hat', sq: 'h', idle: 'plays the closed hat', show: 'plays CL HAT'},
  {gen: 'EXTRA', key: 8, color: 'extra', sq: 'x', idle: 'silent', show: 'silent'},
  {gen: 'CL HAT', key: 5, color: 'hat', sq: 'h', idle: 'silent', show: 'silent'},
  {gen: 'OP HAT', key: 6, color: 'hat', sq: 'h', idle: 'silent', show: 'silent'},
];
const tagOf = i => '[S' + (i + 1) + ']';

/* ---------------------------------------------------------------- the kit
   A slot holds {name, pcm, trim, rev?, stored?}: its audio as 32 kHz mono 16-bit, how many frames of it
   the kit keeps, whether it's stored backward, and, for a slot read from a .fm1s, the stored SEA5 bytes,
   so it goes back exactly as it came while it's neither trimmed nor reversed. Slots are replaced, never
   changed in place, so undo keeps whole copies cheaply. A trim ends on any frame from 10 ms in, or keeps
   the whole sound. The kit still stores whole 10 ms blocks (320 frames to a block), so the meter counts a
   trim's last block whole. Reverse (asked for 2026-11-08) stores the slot once, backward: the trim and its
   fade still apply to the original's end, and the part kept is what's turned around (K.stored), so it
   costs no bank time. The kit file holds only the audio, so a reversed kit opened again shows its sounds
   as stored, backward, with Reverse off. A kit opened from the library for editing remembers which one
   it was (libId). */
let kit = {name: '', slots: new Array(8).fill(null)};
let undoStack = [], selected = 0, dirty = false;
const seaCache = new WeakMap(), peakCache = new WeakMap();

const framesOf = s => s ? s.trim : 0;
function seaOf(s) {
  let d = seaCache.get(s);
  if (!d) {
    d = s.stored && s.trim === s.pcm.length && !s.rev ? s.stored : SEA5.encode(K.stored(s.pcm, s.trim, s.rev));
    seaCache.set(s, d);
  }
  return d;
}
const filledCount = () => kit.slots.filter(Boolean).length;
/* A kit file holds 1955 blocks (19.55 s), but a kit on the FM-1 list shares the bank with the list's
   288-byte index, so a kit for the library holds 1954 (19.54 s). The editor measures against that. */
const KIT_CHUNKS = Math.floor((K.CAPACITY - FM1Library.INDEX - K.HEADER) / K.CHUNK_BYTES);
const fits = () => K.bankBytes(kit.slots.map(framesOf)) <= K.CAPACITY;
const fitsList = () => K.bankBytes(kit.slots.map(framesOf)) + FM1Library.INDEX <= K.CAPACITY;
function buildBank() {
  return FM1Samples.pack(kit.slots.map(s => s ? {name: K.slotName(s.name), frames: s.trim, data: seaOf(s)} : {name: '', frames: 0, data: new Uint8Array(0)}));
}
/* Each undo step keeps whether the kit it holds was unsaved, so a kit the editor let go of (opening
   another kit, saving it to the library) still counts as unsaved work until it's back, in the library or
   in a file. */
function remember() { nameArmed = true; unpromise('kit'); unsayEditor(); undoStack.push({...kit, unsaved: dirty && filledCount() > 0, clean: dirty ? null : kit.src}); if (undoStack.length > 40) undoStack.shift(); }
/* Saving a kit settles its own steps only: another kit may be nowhere but further down the same undo. */
function settleEditor() { undoStack = undoStack.map(h => h.own === kit.own ? {...h, unsaved: false, clean: filed.has(h.clean) ? h.clean : null} : h); }
/* A kit opened here (src, the CRC it was opened by) and not changed is safe while it's in a file or still in
   the library, whose own row says whether it's saved. Taken out of the library, the editor may hold the only
   copy (the commissioning critic, 2026-12-29). */
const adrift = crc => crc != null && !filed.has(crc) && !library.kits.some(e => e.crc === crc);
const editorOnly = () => filledCount() > 0 && (dirty || adrift(kit.src));
const editorUnsaved = () => editorOnly() || undoStack.some(h => h.unsaved || adrift(h.clean));
function setSlot(i, value) { const slots = kit.slots.slice(); slots[i] = value; kit = {...kit, slots}; dirty = true; }
function peaksOf(pcm, n) {
  let byN = peakCache.get(pcm);
  if (!byN) { byN = {}; peakCache.set(pcm, byN); }
  return byN[n] || (byN[n] = K.peaks(pcm, n));
}
let kitsBegun = 0;      // each kit begun or opened here gets a number (own), which its undo steps carry
const newKit = () => ({name: '', slots: new Array(8).fill(null), own: ++kitsBegun});

/* ---------------------------------------------------------------- the captions
   One line under each view's work says what the page last did there, or, until it has said anything,
   what the view is ready for. This replaces the two CRT logs (settled 2026-11-08). Everything said in one
   turn of the page reads as one caption, so a result and its hint stay together; what's said in a later
   turn replaces it. A muted line, a hint or a step under way, is set in gray. A warning (the kit or the
   list over what the FM-1 holds) takes the caption while it lasts and lets it go when it ends. */
let view = 'kit';
const said = {kit: null, lib: null}, warned = {kit: '', lib: ''};
let burst = null;
function say(text, muted, where, html) {
  where = where || view;
  const part = {text: String(text), muted: !!muted, html: !!html};
  if (burst && burst.where === where) burst.parts.push(part);
  else {
    const b = burst = {where, parts: [part]};
    said[where] = b.parts;
    setTimeout(() => { if (burst === b) burst = null; }, 0);
  }
  renderCaptions();
}
/* "Undo brings it back" holds only until the next undo step, so it goes when one is taken. */
function unpromise(where) { if (said[where] && said[where].some(p => /\bUndo (brings|puts)\b/.test(p.text))) unsay(where); }
function sayFresh(text, muted, where) { burst = null; say(text, muted, where); }
/* What a preview said it's playing goes when it stops, unless something else has been said since. */
let playingSaid = null;
function sayPlaying(text) { say(text, true); playingSaid = {where: view, parts: said[view]}; }
function unsayPlaying() { const p = playingSaid; playingSaid = null; if (p && said[p.where] === p.parts) unsay(p.where); }
/* What Build a kit last said about the library may not hold once the library changes. */
function unsayLibrary() { if (said.kit && said.kit.some(p => /\blibrary\b|FM-1 list/.test(p.text))) unsay('kit'); }
/* And the other way: what the Library last said is in the editor may not be, once the editor changes. */
function unsayEditor() { if (said.lib && said.lib.some(p => /in the editor/.test(p.text))) unsay('lib'); }
/* A button that has just turned itself off hands the focus to the caption, which says what it did. Never to
   Undo, which a second Enter would press. */
function toCaption(where) { $(where === 'lib' ? 'lCap' : 'cap').focus({preventScroll: true}); }
function unsay(where) { said[where] = null; if (burst && burst.where === where) burst = null; renderCaptions(); }
function warn(where, text) {
  if (text === warned[where]) return;
  warned[where] = text;
  if (burst && burst.where === where) burst = null;
  if (text) said[where] = [{text, warn: true}];
  else if (said[where] && said[where].some(p => p.warn)) said[where] = null;
  renderCaptions();
}
/* What a view is ready for, when nothing's been said there. */
function standing(where) {
  if (where === 'kit') {
    const own = linked();
    if (own) return [{text: 'Editing ' + own.name + '. Saving replaces the library\'s copy'}];
    if (!filledCount()) return [{text: 'No kit yet'}, {text: 'Drop in a folder of WAVs, or a kit file', muted: true}];
    return [{text: 'Kits go onto the FM-1 from the library', muted: true}];
  }
  if (!MIDI_OK) return [{text: 'Writing to the FM-1 needs Chrome on a Mac or PC'}];
  if (!linkUp()) return [{text: 'Connect the FM-1 to write'}];
  if (caps && !caps.several) {
    const first = listEntries()[0];
    return [{text: 'This FM-1\'s firmware holds one kit, so only ' + (first ? first.screen || first.name : 'the first kit on the list') + ', first on the list, goes on. It replaces the FM-1\'s kit and stops playback while it runs'},
      {html: true, muted: true, text: 'Frank × FM-1 ' + RELEASE + ' holds up to 16: <a href="Frank%20%C3%97%20FM-1.html">Frank × FM-1</a> installs it'}];
  }
  return [{text: 'Writing replaces every kit on the FM-1. Projects stay'}];
}
/* A caption drops its sentences' last full stop, as the mockups set them. */
const unstop = t => t.replace(/([^.])\.$/, '$1');
function partHtml(p) {
  const t = p.html ? p.text : esc(unstop(p.text));
  return p.warn ? '<b class="warn">' + t + '</b>' : p.muted ? t : '<b>' + t + '</b>';
}
/* A warning stays beside whatever else is said while it lasts. */
const withWarning = (where, parts) => warned[where] && !parts.some(p => p.warn) ? parts.concat({text: warned[where], warn: true}) : parts;
function renderCaptions() {
  for (const [where, id, head] of [['kit', 'cap', 'Kit'], ['lib', 'lCap', 'Library']]) {
    const el = $(id);
    /* While Frank × FM-1 writes firmware, the Library says only that (installChanged). */
    if (el) el.innerHTML = head + ' · ' + (where === 'lib' && MIDI_OK && installing() ? [{text: INSTALLING() + ': this page waits'}] : withWarning(where, said[where] || standing(where))).map(partHtml).join('. ');
  }
}

/* ---------------------------------------------------------------- views
   The two views are the header's steps: 01 Build a kit and 02 Library. Next, in the rail under Connect
   FM-1, goes to the Library, and lights in KB's red once the library holds a kit; on the Library,
   the last step, its cell is hatched. */
function showView(v) {
  if (v !== view) stopAll();     // its Stop button goes with the view
  view = v;
  $('viewKit').hidden = v !== 'kit';
  $('viewLib').hidden = v !== 'lib';
  for (const [id, w] of [['tabKit', 'kit'], ['tabLib', 'lib']]) {
    $(id).setAttribute('aria-selected', String(v === w));
    $(id).classList.toggle('on', v === w);
  }
  renderHeader();
  tabsInView();
  if (v === 'lib') layoutOnFm();
}
/* Below 900 px the step tabs are one row that scrolls sideways: the current tab is kept in view, 32 px
   clear of the fade, and while tabs run past the right edge the row fades out there, the same rule as
   Frank × FM-1's (the commissioning critic, 2026-11-09). The row only, never the page, scrolls to show it. */
const FADE = 32;
function tabsInView() {
  const row = document.querySelector('.top .steps'), tab = $(view === 'kit' ? 'tabKit' : 'tabLib');
  if (!row || !tab) return;
  if (!WIDE.matches && row.scrollWidth > row.clientWidth) {
    const r = tab.getBoundingClientRect(), b = row.getBoundingClientRect();
    if (r.right > b.right - FADE) row.scrollLeft += r.right - (b.right - FADE);
    else if (r.left < b.left) row.scrollLeft -= b.left - r.left;
  }
  tabsFade();
}
function tabsFade() {
  const row = document.querySelector('.top .steps');
  if (row) row.classList.toggle('more', !WIDE.matches && row.scrollLeft + row.clientWidth < row.scrollWidth - 1);
}
function renderHeader() {
  const n = library.kits.length;
  $('libCount').textContent = n ? String(n) : '';
  $('onCount').textContent = library.list.length + '/' + L.KITS;
  $('nx').classList.toggle('none', view === 'lib');
  $('next').hidden = view === 'lib';
  $('next').classList.toggle('acc', n > 0);
}

/* ---------------------------------------------------------------- drawing the kit */
function wave(peaks, h, trimFrac, rev) {
  if (!peaks.length) return '';
  const n = peaks.length, w = n * 2, mid = h / 2;
  let top = '', bot = '';
  peaks.forEach((p, i) => { const x = i * 2 + 1, y = Math.max(0.6, p * mid * 0.95); top += x + ',' + (mid - y).toFixed(2) + ' '; bot = x + ',' + (mid + y).toFixed(2) + ' ' + bot; });
  const cut = trimFrac < 1 ? '<rect class="cutr" x="' + (trimFrac * w).toFixed(2) + '" y="0" width="' + ((1 - trimFrac) * w).toFixed(2) + '" height="' + h + '"/>' : '';
  return '<svg class="wave' + (rev ? ' rev' : '') + '" viewBox="0 0 ' + w + ' ' + h + '" preserveAspectRatio="none" aria-hidden="true"><polygon points="' + top + bot + '"/>' + cut + '</svg>';
}
const sec2 = frames => K.seconds(frames).toFixed(2) + ' s';
const slotLabel = (i, s) => 'Slot ' + (i + 1) + ', Frank ' + SLOTS[i].gen + ', white key ' + SLOTS[i].key + ', ' +
  (s ? (K.slotName(s.name) || 'no name') + ', ' + sec2(s.trim) + (s.rev ? ', reversed' : '') : 'empty, ' + SLOTS[i].idle);

function renderSlots() {
  const box = $('slots'), focused = document.activeElement && document.activeElement.closest ? document.activeElement.closest('.slot') : null;
  const focusSlot = focused ? focused.dataset.slot : null;
  box.innerHTML = '';
  SLOTS.forEach((info, i) => {
    const s = kit.slots[i], b = document.createElement('button');
    b.type = 'button';
    b.className = 'slot' + (i === selected ? ' on' : '') + (s ? '' : ' empty');
    b.setAttribute('aria-pressed', String(i === selected));
    b.setAttribute('aria-label', slotLabel(i, s));
    b.dataset.slot = i;
    b.innerHTML = '<span class="sh"><span class="gp"><span class="sq ' + info.sq + '"></span>Frank: ' + info.gen + '</span><b class="si">' + tagOf(i) + '</b></span>' +
      (s ? wave(peaksOf(s.pcm, 48), 20, s.trim / s.pcm.length, s.rev) + '<span class="nm">' + esc(K.slotName(s.name) || '(no name)') + '</span><span class="ln">' + sec2(s.trim) + '</span>'
         : '<svg viewBox="0 0 96 20" preserveAspectRatio="none" aria-hidden="true"><path class="ew" d="M1 10H95" vector-effect="non-scaling-stroke"/></svg><span class="nm">Empty: ' + info.show + '</span><span class="ln"></span>');
    b.draggable = !!s;
    /* A tap on an empty slot picks a WAV for it; on a filled one it plays the sound as it will be stored. */
    b.onclick = () => { selected = i; renderSlots(); renderDetail(); if (s) playSlot(i); else pickWavFor(i); };
    b.ondragstart = e => { e.dataTransfer.setData('application/x-fm1-slot', String(i)); e.dataTransfer.effectAllowed = 'move'; };
    b.ondragover = e => { e.preventDefault(); b.classList.add('over'); };
    b.ondragleave = () => b.classList.remove('over');
    b.ondrop = e => { e.preventDefault(); b.classList.remove('over'); onDrop(e.dataTransfer, i); };
    box.appendChild(b);
  });
  if (focusSlot != null) { const again = box.querySelector('.slot[data-slot="' + focusSlot + '"]'); if (again) again.focus(); }
}

const CHEVRON = '<svg viewBox="0 0 10 10" aria-hidden="true"><path d="M1 3l4 4 4-4" fill="none" stroke="currentColor" stroke-width="1.4"></path></svg>';
/* The picked slot: its label, its buttons (PLAY, REVERSE, REPLACE, CLEAR), the trim wave under them, then
   Slot name and Move to slot on one line, Move to slot listing the other slots alone, [S2] to [S8]. */
function renderDetail() {
  const info = SLOTS[selected], s = kit.slots[selected], d = $('detail'), i = selected;
  const was = document.activeElement, had = d.contains(was) ? was.id : '', at = had === 'dName' ? [was.selectionStart, was.selectionEnd, was.value] : null;
  const head = '<div class="dh"><span class="dt"><span class="sq ' + info.sq + '"></span><span class="lbl" id="dLabel">Frank: ' + info.gen + ' <b>' + tagOf(i) + '</b></span></span><div class="minis">' +
    (s ? '<button class="mini" type="button" id="dPlay">&#x25B6;&#xFE0E; Play</button><button class="mini' + (s.rev ? ' on' : '') + '" type="button" id="dRev" aria-pressed="' + !!s.rev + '">&#x21C4;&#xFE0E; Reverse</button>' +
         '<button class="mini" type="button" id="dReplace">Replace</button><button class="mini" type="button" id="dClear">&#x2715;&#xFE0E; Clear</button>'
       : '<button class="mini" type="button" id="dChoose">Choose a WAV</button>') + '</div></div>';
  if (!s) {
    d.innerHTML = head +
      '<div class="display trim"><div class="row"><span>Trim</span><span>No sound</span></div><div class="none">Drop a WAV here or on the slot, or choose one</div></div>' +
      '<div class="kv two"><label class="fld"><span class="lbl">Slot name</span><input class="inp" type="text" id="dName" placeholder="Empty slot" disabled></label>' +
      '<div class="fld"><span class="lbl">Move to slot</span><div class="mvrow"><span class="selw"><select class="sel mv" id="dMove" aria-label="Move this sound to slot" disabled></select>' + CHEVRON + '</span><button class="mini" type="button" id="dMoveGo" disabled>Move</button></div></div></div>';
    $('dChoose').onclick = () => pickWavFor(selected);
  } else {
    const moveTo = SLOTS.map((t, j) => j === i ? '' : '<option value="' + j + '" aria-label="' + esc('Slot ' + (j + 1) + ', Frank ' + t.gen +
      (kit.slots[j] ? ', swap with ' + (K.slotName(kit.slots[j].name) || 'no name') : ', empty')) + '">' + tagOf(j) + '</option>').join('');
    d.innerHTML = head +
      '<div class="display trim"><div class="row"><span>Trim</span><span id="dTrimVal"></span></div>' +
      '<div class="tw" id="dWave" role="slider" tabindex="0" aria-label="Trim end" aria-valuemin="' + ms(trimMin(s)) + '" aria-valuemax="' + ms(s.pcm.length) + '">' +
        '<div class="track' + (s.rev ? ' rev' : '') + '">' + wave(peaksOf(s.pcm, 320), 40, 1) + '<div class="cut" id="dCut"></div></div></div></div>' +
      '<div class="kv two"><label class="fld"><span class="lbl">Slot name</span><input class="inp" type="text" id="dName" maxlength="' + K.NAME_CHARS + '" value="' + esc(K.slotName(s.name)) + '" autocomplete="off" spellcheck="false"></label>' +
      '<div class="fld"><span class="lbl">Move to slot</span><div class="mvrow"><span class="selw"><select class="sel mv" id="dMove" aria-label="Move this sound to slot">' + moveTo + '</select>' + CHEVRON + '</span>' +
        '<button class="mini" type="button" id="dMoveGo">Move</button></div></div></div>';
    trimText(s);
    /* A rename or a trim is one undo step per gesture: the first change after the control takes focus,
       or after a drag or a key ends, remembers the kit as it was. */
    let armed = true;
    const arm = () => { armed = true; }, once = () => { if (armed) { remember(); armed = false; } };
    $('dName').onfocus = arm;
    $('dName').oninput = e => {
      const v = K.slotName(e.target.value);
      if (v !== e.target.value) e.target.value = v;
      once();
      const cur = kit.slots[i], next = {...cur, name: v};
      if (seaCache.has(cur)) seaCache.set(next, seaCache.get(cur));
      setSlot(i, next); renderSlots(); renderButtons();
    };
    /* The wave is the trim: the end goes to the frame under the pointer, held there past either edge
       while the drag lasts, so off the right edge is the whole sound (off the left, on a reversed slot,
       whose wave is turned around). Only the cut moves while it runs, and the rest of the page catches up
       once a frame. */
    const el = $('dWave');
    let dragging = null, frame = 0;
    const setTrim = to => {
      const cur = kit.slots[i];
      if (!cur) return;
      to = Math.max(trimMin(cur), Math.min(cur.pcm.length, Math.round(to)));
      if (to === cur.trim) return;
      stopAll();     // what plays is the sound before the trim
      once();
      const next = {...cur, trim: to};
      setSlot(i, next); trimText(next);
      if (!frame) frame = requestAnimationFrame(() => { frame = 0; renderSlots(); renderMeter(); renderButtons(); });
    };
    const atPointer = e => {
      const r = el.querySelector('.track').getBoundingClientRect(), cur = kit.slots[i];
      if (!cur || !r.width) return 0;
      const f = (e.clientX - r.left) / r.width;
      return (cur.rev ? 1 - f : f) * cur.pcm.length;
    };
    /* A press focuses the wave as any press does, after pointerdown, so its focus mustn't re-arm the
       undo the drag has started. */
    el.onfocus = () => { if (dragging == null) arm(); };
    el.onpointerdown = e => {
      if (e.button !== 0) return;
      arm();
      dragging = e.pointerId;
      try { el.setPointerCapture(e.pointerId); } catch (_) {}
      setTrim(atPointer(e));
    };
    el.onpointermove = e => { if (dragging === e.pointerId) setTrim(atPointer(e)); };
    el.onpointerup = el.onpointercancel = e => { if (dragging === e.pointerId) { dragging = null; arm(); } };
    el.onkeydown = e => {
      const cur = kit.slots[i], step = (e.shiftKey ? 10 : 1) * K.RATE / 1000;
      const to = {ArrowLeft: -step, ArrowDown: -step, ArrowRight: step, ArrowUp: step, PageDown: -100 * K.RATE / 1000, PageUp: 100 * K.RATE / 1000}[e.key];
      if (to != null) setTrim(cur.trim + to);
      else if (e.key === 'Home') setTrim(0);
      else if (e.key === 'End') setTrim(cur.pcm.length);
      else return;
      e.preventDefault();
    };
    el.onkeyup = arm;
    $('dMoveGo').onclick = () => { swapSlots(i, Number($('dMove').value)); const m = $('dMove'); if (m) m.focus(); };
    $('dPlay').onclick = () => playingKey === 'slot' + i ? stopAll() : playSlot(i);
    if (playingKey === 'slot' + i) renderPlaying();
    $('dRev').onclick = () => reverseSlot(i);
    $('dReplace').onclick = () => pickWavFor(i);
    $('dClear').onclick = () => {
      stopAll(); remember(); setSlot(i, null); say(SLOTS[i].gen + ' ' + tagOf(i) + ' cleared. Undo brings it back.'); render();
      const el = $('slots').querySelector('.slot[data-slot="' + i + '"]'); if (el) el.focus();
    };
  }
  /* Drawn again under the focus, as Replace and Choose a WAV do: it stays on the same control, or goes to
     the one that took its place. */
  if (had) { const el = [had, 'dReplace', 'dChoose'].map(id => $(id)).find(x => x && !x.disabled); if (el) { el.focus({preventScroll: true}); if (at && el.id === 'dName' && el.value === at[2]) el.setSelectionRange(at[0], at[1]); } }
  d.ondragover = e => e.preventDefault();
  d.ondrop = e => { e.preventDefault(); onDrop(e.dataTransfer, selected); };
}
/* A trim ends 10 ms in at the earliest, the length of its fade. */
const trimMin = s => Math.min(s.pcm.length, K.FADE_FRAMES);
const ms = frames => Math.round(frames * 1000 / K.RATE);
/* The trim line: "Whole sound, 2.108 s" or "Ends at 1.250 of 2.108 s", then whether the slot is stored
   backward, and whether a sound read from a kit file is encoded again (a trim or a reverse does that, at a
   little cost in quality). */
function trimText(s) {
  const full = s.trim >= s.pcm.length, len = K.seconds(s.pcm.length).toFixed(3);
  const words = (full ? 'Whole sound, ' + len + ' s' : 'Ends at ' + K.seconds(s.trim).toFixed(3) + ' of ' + len + ' s') +
    (s.rev ? ' · reversed' : '') + (s.stored && (!full || s.rev) ? ' · re-encoded' : '');
  $('dCut').style.left = (100 * s.trim / s.pcm.length) + '%';
  $('dCut').classList.toggle('off', full);
  $('dWave').setAttribute('aria-valuenow', ms(s.trim));
  $('dWave').setAttribute('aria-valuetext', words);
  $('dTrimVal').textContent = words;
}
/* Reverse turns the slot's sound around, one undo step a press; pressed again it plays forward. */
function reverseSlot(i) {
  const cur = kit.slots[i];
  if (!cur) return;
  stopAll();
  remember();
  const next = {...cur, rev: !cur.rev};
  setSlot(i, next);
  const name = K.slotName(cur.name) || 'The sound';
  say(next.rev ? name + ' is reversed: it\'s stored backward.' : name + ' plays forward again.', true);
  render();
  const b = $('dRev'); if (b) b.focus();
}

function renderMeter() {
  let used = 0;
  for (const s of kit.slots) used += s ? K.chunks(s.trim) : 0;
  const usedSec = used * K.CHUNK_FRAMES / K.RATE, freeSec = (KIT_CHUNKS - used) * K.CHUNK_FRAMES / K.RATE, over = used > KIT_CHUNKS;
  $('used').textContent = usedSec.toFixed(2) + ' s';
  $('free').textContent = over ? 'over by ' + (-freeSec).toFixed(2) + ' s' : freeSec.toFixed(2) + ' s free';
  $('meter').classList.toggle('over', over);
  $('bar').style.width = Math.min(100, 100 * used / KIT_CHUNKS).toFixed(2) + '%';
  warn('kit', !over ? '' : fits() ? 'Over by ' + (-freeSec).toFixed(2) + ' s for the library, which keeps 288 bytes for its kit list. Trim 10 ms to add it; as a kit file it fits'
    : 'Over by ' + (-freeSec).toFixed(2) + ' s. Trim a slot or swap a sound');
}

const linked = () => kit.libId ? entryOf(kit.libId) : null;
function renderButtons() {
  const any = filledCount() > 0;
  $('undo').disabled = !undoStack.length || working;
  $('preview').disabled = !any || working;
  $('save').disabled = !any || !fits() || working;
  $('addLib').disabled = !any || !fitsList() || working;
  renderLibButtons();
  renderDevice();
  renderCaptions();
}

function render() {
  if ($('kitName').value !== kit.name) $('kitName').value = kit.name;
  renderSlots(); renderDetail(); renderMeter(); renderLibrary(); renderButtons();
}

/* ---------------------------------------------------------------- bringing samples in
   Every source becomes a list of {path, read}: picked files, or a dropped folder walked whole. */
const fileEntry = (f, path) => ({path: path || f.webkitRelativePath || f.name, read: async () => new Uint8Array(await f.arrayBuffer())});
async function walk(entry, out) {
  if (entry.isFile) {
    const f = await new Promise((resolve, reject) => entry.file(resolve, reject));
    if (!K.isJunk(entry.fullPath)) out.push(fileEntry(f, entry.fullPath.replace(/^\//, '')));
  } else if (entry.isDirectory) {
    const reader = entry.createReader();
    for (;;) {
      const batch = await new Promise((resolve, reject) => reader.readEntries(resolve, reject));
      if (!batch.length) break;
      for (const e of batch) await walk(e, out);
    }
  }
}

let working = false;
async function busyWith(job) {
  if (working) { say('Still reading the last samples.', true); return; }
  working = true; renderButtons();
  try { await job(); }
  catch (e) { say(tr(e)); }
  finally { working = false; renderButtons(); }
}
/* A drop's files, folders walked. Entries must be taken before the first await, while the drop's items
   are still readable. */
function dropped(dt) {
  const items = [...(dt.items || [])].filter(i => i.kind === 'file'), entries = items.map(i => i.webkitGetAsEntry && i.webkitGetAsEntry());
  const files = [...(dt.files || [])];
  return async () => {
    const list = [];
    if (entries.some(Boolean)) { for (const en of entries) if (en) await walk(en, list); }
    else for (const f of files) list.push(fileEntry(f));
    return list;
  };
}
function onDrop(dt, slot) {
  const moved = dt.getData && dt.getData('application/x-fm1-slot');
  if (moved) { if (slot != null && !working) swapSlots(Number(moved), slot); return; }
  const take = dropped(dt);
  return busyWith(async () => bringIn(await take(), slot));
}
const onPick = (files, slot) => files.length ? busyWith(() => bringIn(files.map(f => fileEntry(f)), slot)) : undefined;
let pickFor = null;
function pickWavFor(i) { if (working) return say('Still reading the last samples.', true); pickFor = i; $('pickWav').click(); }

/* A .fm1s opens whole: a kit file in the editor, a library of several kits in the library. One WAV
   dropped or picked for a slot goes there. Several, or a folder of them, wherever they're dropped:
   they fill the empty slots in number order, sorted by their path (settled 2026-10-24). */
const badKit = (name, e) => { const why = unstop(tr(e)); return short(name) + ' can\'t be opened: ' + why + (/damaged|kit file/i.test(why) ? '' : ', so it\'s damaged or isn\'t a kit file'); };
async function bringIn(list, slot) {
  const usable = list.filter(e => !K.isJunk(e.path));
  const banks = usable.filter(e => /\.fm1s$/i.test(e.path)), wavs = usable.filter(e => /\.wav$/i.test(e.path)).sort((a, b) => a.path.localeCompare(b.path));
  const others = usable.length - banks.length - wavs.length;
  if (banks.length) {
    const data = await banks[0].read();
    let parsed;
    try { parsed = L.read(data); } catch (e) { return sayFresh(badKit(K.baseName(banks[0].path), e) + '. The editor is as it was.'); }
    if (parsed.indexed) restoreLibrary(parsed, K.baseName(banks[0].path));
    else openBank(data, K.stem(banks[0].path));
    const rest = usable.length - 1;
    if (rest) say(plural(rest, 'other file') + ' left out: one kit file opens here at a time.', true);
    return;
  }
  if (!wavs.length) return say(others ? 'Only WAV samples and .fm1s kit files go in here.' : 'Nothing to load. Drop WAV samples or a .fm1s.');
  if (slot != null && wavs.length === 1) await wavInto(wavs[0], slot); else await fillEmpty(wavs);
  if (others) say(plural(others, 'file') + ' that ' + (others === 1 ? 'isn\'t' : 'aren\'t') + ' WAV left out.', true);
}

/* A long file name keeps its start and its end, so a caption of several stays short. */
const short = s => s.length <= 32 ? s : s.slice(0, 18) + '\u2026' + s.slice(-12);
const listed = a => a.length < 2 ? a.join('') : a.slice(0, -1).join(', ') + ' and ' + a[a.length - 1];
function sayFailed(failed) {
  for (const f of failed.slice(0, 2)) say(f + '.');
  if (failed.length > 2) say('And ' + (failed.length - 2) + ' more.');
}
async function wavInto(entry, i) {
  say('Reading ' + K.baseName(entry.path) + '...', true);
  let d;
  try { d = await K.decodeWav(await entry.read()); }
  catch (err) { return sayFresh(short(K.baseName(entry.path)) + ': ' + unstop(tr(err)) + '. The slot is as it was.'); }
  stopAll(); remember();
  setSlot(i, {name: K.stem(entry.path), pcm: d.pcm, trim: d.pcm.length});
  selected = i;
  sayFresh(SLOTS[i].gen + ' ' + tagOf(i) + ': ' + K.stem(entry.path) + ', ' + sec2(d.pcm.length) + '.');
  render();
}

/* The folder a batch came from, when they all came from one: a dropped folder's name, for a kit with
   no name yet. */
function folderOf(wavs) {
  const tops = new Set(wavs.map(w => { const p = String(w.path).replace(/\\/g, '/'), at = p.indexOf('/'); return at > 0 ? p.slice(0, at) : ''; }));
  return tops.size === 1 ? [...tops][0] : '';
}
/* Frank's parts a kit leaves silent: an empty slot whose part has no stand-in, the extra aside, since
   Frank doesn't write it. */
const silentParts = () => SLOTS.filter((t, i) => !kit.slots[i] && t.idle === 'silent' && t.gen !== 'EXTRA').map(t => t.gen);
async function fillEmpty(wavs) {
  const empty = SLOTS.map((_, i) => i).filter(i => !kit.slots[i]);
  if (!empty.length) return say('Every slot is full. Drop a WAV on a slot to replace it, or save this kit to the library first.');
  const before = kit, wasDirty = dirty;
  let n = 0, used = 0;
  const failed = [];
  for (const i of empty) {
    const e = wavs[used++];
    if (!e) break;
    say('Reading ' + K.baseName(e.path) + '...', true);
    try { const d = await K.decodeWav(await e.read()); setSlot(i, {name: K.stem(e.path), pcm: d.pcm, trim: d.pcm.length}); n++; }
    catch (err) { failed.push(short(K.baseName(e.path)) + ': ' + unstop(tr(err))); }
  }
  if (n) { const now = kit, d = dirty; kit = before; dirty = wasDirty; remember(); kit = now; dirty = d; }     // one undo step, and none when nothing went in
  const folder = folderOf(wavs);
  if (n && !kit.name.trim() && folder) kit = {...kit, name: folder};
  /* The order is by name, not by sound, so the caption says so, and names Frank's parts the batch
     left silent; each slot's label shows which part got what. */
  if (!n) sayFresh('Nothing went in: ' + (failed.length === 1 ? 'that WAV' : 'those WAVs') + ' couldn\'t be read.');
  else sayFresh('Filled ' + plural(n, 'empty slot') + ' in name order' + (wavs.length > used ? '; ' + plural(wavs.length - used, 'WAV') + ' left over.' : '.'));
  sayFailed(failed);
  if (n) {
    const silent = silentParts();
    say('The slot decides the part' + (silent.length ? ': Frank\'s ' + listed(silent) + (silent.length === 1 ? ' is' : ' are') +
      ' silent until ' + (silent.length === 1 ? 'that slot holds' : 'those slots hold') + ' a sample.' : ': check each slot\'s label.'), true);
  }
  render();
}

/* A kit file into the editor. Opened from the library to edit, it says so. */
function openBank(data, name, editing) {
  const entries = FM1Samples.read(data);
  const slots = entries.map(e => e.frames ? {name: e.name, pcm: SEA5.decode(e.data).slice(0, e.frames), trim: e.frames, stored: e.data} : null);
  const left = editorOnly(), crc = L.crcOf(data);
  if (!editing) file([crc]);
  stopAll();
  remember();
  kit = {name, slots, src: crc, own: ++kitsBegun};
  dirty = false; selected = 0;
  sayFresh(editing ? 'Editing ' + name + '. Saving replaces the library\'s copy.' : name + ': ' + filledCount() + ' of 8 slots, as stored.');
  if (left) say('The kit that was in the editor isn\'t saved anywhere. Undo brings it back.', true);
  render();
}

/* A slot's sound to another slot, which changes the part it plays; whatever was there goes the other
   way. By drag, or by Move to slot in the slot's panel, which a keyboard and a tap reach too. */
const partOf = i => 'Frank: ' + SLOTS[i].gen + ' ' + tagOf(i);
function swapSlots(a, b) {
  if (a === b || !kit.slots[a] && !kit.slots[b]) return;
  stopAll();
  remember();
  const slots = kit.slots.slice();
  [slots[a], slots[b]] = [slots[b], slots[a]];
  kit = {...kit, slots}; dirty = true; selected = b;
  const name = i => K.slotName(slots[i].name) || '(no name)';
  const to = slots[b] ? b : a;
  say(slots[b] && slots[a] ? 'Swapped: ' + name(b) + ' to ' + partOf(b) + ', ' + name(a) + ' to ' + partOf(a) + '.'
    : name(to) + ' moved to ' + partOf(to) + '.');
  render();
}

/* ---------------------------------------------------------------- listening
   What plays here is the sound as it will be stored: SEA5 encoded and decoded again, at 32 kHz mono,
   backward when it's reversed. The FM-1 adds its own tune, level, length and its small hit-to-hit
   variation on top. */
let making = null;   // the preview being made: which one, and for which press
let playAsk = 0;     // a preview still being made when something stops it doesn't start
let audioCtx = null, playing = null, playingKey = null, lastRender = null;
function ctx() {
  if (!audioCtx) audioCtx = new (window.AudioContext || window.webkitAudioContext)();
  if (audioCtx.state === 'suspended') audioCtx.resume();
  return audioCtx;
}
function pcmBuffer(c, pcm) {
  const b = c.createBuffer(1, pcm.length, K.RATE), out = b.getChannelData(0);
  for (let i = 0; i < pcm.length; i++) out[i] = pcm[i] / 32768;
  return b;
}
const storedPcm = s => SEA5.decode(seaOf(s)).subarray(0, s.trim);
function stopAll() {
  playAsk++;
  unsayPlaying();
  if (playing) { try { playing.stop(); } catch (_) {} playing = null; }
  if (playingKey != null) { playingKey = null; renderPlaying(); }
}
function playSlot(i) {
  const s = kit.slots[i];
  if (!s) return;
  stopAll();
  const c = ctx(), src = c.createBufferSource();
  src.buffer = pcmBuffer(c, storedPcm(s)); src.connect(c.destination); src.start();
  src.onended = () => { if (playing === src) stopAll(); };
  playing = src; playingKey = 'slot' + i; renderPlaying();
  const el = document.querySelector('.slot[data-slot="' + i + '"]');
  if (el) { el.classList.add('hit'); setTimeout(() => el.classList.remove('hit'), 120); }
}

/* The preview: one of four Frank grooves from the FM-1's own engine, one from each of the
   statistics' four sets (page/grooves.js, made by tools/genpreview from app/generate), every kit on
   the same groove, as settled on 2026-10-24. Each hit goes to its slot by the player's own
   routing and merge (FM1Library.route, held to gen_play.c by the tests), played twice through, at the
   hit's velocity. Two things read from the sampler's open copy (web/synth/sampledrum.c), not checked
   against M-VAVE's closed library: a softer hit plays darker through its one-pole lowpass (Vel LPF 96),
   and the closed and open hat cut each other over 32 frames (choke group 1). KB's soft limiter
   (samplefound.com/apps/assemble.html) sits on the mix. */
const PASSES = 2, TAIL = 1.5, HAT_CHOKE = [6, 7], CHOKE_FADE = 32 / K.RATE, VEL_LPF = 96;
const MASTER_HEADROOM = 4, MASTER_KNEE = 0.8, MASTER_CEIL = 0.995;
const MASTER_CURVE = (() => {
  const n = 2048, c = new Float32Array(n), k = MASTER_KNEE;
  for (let i = 0; i < n; i++) {
    const u = i * 2 / (n - 1) - 1, x = Math.abs(u) * MASTER_HEADROOM;
    c[i] = Math.sign(u) * (x <= k ? x : k + (MASTER_CEIL - k) * Math.tanh((x - k) / (MASTER_CEIL - k)));
  }
  return c;
})();
/* sampledrum_trigger's lowpass coefficient for a velocity: Q30 64424509 + 1009317315 b^2, b the brightness. */
function lowpassOf(vel) {
  if (vel >= 127) return 1;
  const b = 1 - VEL_LPF * (127 - vel) / (127 * 127);
  return 64424509 / 1073741824 + 1009317315 / 1073741824 * b * b;
}
/* The groove list names the four sets, as the Library's note does (Funk is groove 3, HipHop 12, Soul 9,
   Notebook 2). */
const SET_NAMES = {funk: 'Funk', hiphop: 'HipHop', soul: 'Soul', notebook: 'Notebook'};
const setOf = g => SET_NAMES[g.style] || g.style;
let grooveAt = 0;
const groove = () => G.grooves[grooveAt];
async function renderGroove(pcms) {
  const g = groove(), hits = L.route(g.hits, pcms.map(Boolean));
  if (!hits.length) return null;
  const spt = 60 / (G.tempo * G.ticksPerQuarter), loop = G.loop * spt;
  const Offline = window.OfflineAudioContext || window.webkitOfflineAudioContext;
  const off = new Offline(1, Math.ceil((PASSES * loop + TAIL) * K.RATE), K.RATE);
  const master = off.createGain(); master.gain.value = 0.9 / MASTER_HEADROOM;
  const limiter = off.createWaveShaper(); limiter.curve = MASTER_CURVE; limiter.oversample = 'none';
  master.connect(limiter); limiter.connect(off.destination);
  const buffers = pcms.map(p => p && p.length ? pcmBuffer(off, p) : null), events = [];
  for (let pass = 0; pass < PASSES; pass++) for (const h of hits) if (buffers[h.slot]) events.push({t: pass * loop + h.tick * spt, ...h});
  events.sort((a, b) => a.t - b.t);
  let hat = null;
  for (const ev of events) {
    const src = off.createBufferSource(), gain = off.createGain(), a = lowpassOf(ev.vel), level = ev.vel / 127;
    src.buffer = buffers[ev.slot];
    gain.gain.setValueAtTime(level, 0);
    let node = src;
    if (a < 1) { const f = off.createIIRFilter([a], [1, a - 1]); src.connect(f); node = f; }
    node.connect(gain); gain.connect(master);
    if (HAT_CHOKE.includes(ev.slot)) {
      if (hat) { hat.gain.gain.setValueAtTime(hat.level, ev.t); hat.gain.gain.linearRampToValueAtTime(0, ev.t + CHOKE_FADE); try { hat.src.stop(ev.t + CHOKE_FADE); } catch (_) {} }
      hat = {src, gain, level};
    }
    src.start(ev.t);
  }
  const buffer = await off.startRendering();
  lastRender = {buffer, hits: hits.length, events: events.length, groove: g.number};
  return buffer;
}
/* Plays a kit's eight stored sounds through the groove, or stops it when it's the one playing. */
async function previewWith(key, pcmsOf, label) {
  if (playingKey === key) return stopAll();
  if (making && making.key === key && making.ask === playAsk) return;     // the same press twice
  const c = ctx();
  stopAll();
  const ask = playAsk;
  making = {key, ask};
  try {
    const buffer = await renderGroove(pcmsOf());
    if (ask !== playAsk) return;
    if (!buffer) {
      /* The slots this groove reaches when every slot is filled. */
      const reached = [...new Set(L.route(groove().hits, new Array(8).fill(true)).map(h => tagOf(h.slot)))].sort();
      return say('The ' + setOf(groove()) + ' groove plays ' + reached.slice(0, -1).join(', ') + ' and ' + reached[reached.length - 1] + ', and this kit fills none of them.', true);
    }
    const src = c.createBufferSource();
    src.buffer = buffer; src.connect(c.destination); src.start();
    src.onended = () => { if (playing === src) stopAll(); };
    playing = src; playingKey = key;
    sayPlaying('Playing ' + label + ': ' + setOf(groove()) + ', groove ' + groove().number + ', ' + groove().name.toUpperCase() + '.');
  } finally { if (making && making.ask === ask) making = null; renderPlaying(); }
}
const kitPcms = () => kit.slots.map(s => s ? storedPcm(s) : null);
const pcmCache = new WeakMap();
function entryPcms(e) {
  let p = pcmCache.get(e.bank);
  if (!p) { p = FM1Samples.read(e.bank).map(x => x.frames ? SEA5.decode(x.data).subarray(0, x.frames) : null); pcmCache.set(e.bank, p); }
  return p;
}
const PLAY = '&#x25B6;&#xFE0E;', STOP = '&#x25A0;&#xFE0E;';
function renderPlaying() {
  $('preview').innerHTML = '<span>' + (playingKey === 'kit' ? STOP + ' Stop preview' : PLAY + ' Preview kit') + '</span>';
  const d = $('dPlay');
  if (d) d.innerHTML = playingKey === 'slot' + selected ? STOP + ' Stop' : PLAY + ' Play';
  for (const b of document.querySelectorAll('[data-play]')) {
    const on = playingKey === Number(b.dataset.play);
    b.setAttribute('aria-pressed', String(on));
    b.innerHTML = on ? STOP : PLAY;
  }
}
function grooveOptions() {
  const html = G.grooves.map((g, i) => '<option value="' + i + '">' + esc(setOf(g)) + '</option>').join('');
  for (const id of ['grooveKit', 'grooveLib']) {
    $(id).innerHTML = html; $(id).value = String(grooveAt);
    $(id).title = 'Groove ' + groove().number + ', ' + groove().name.toUpperCase();
  }
}

/* ---------------------------------------------------------------- files out
   Where the browser has a Save dialog (Chrome and Edge on a Mac or PC), a save opens it, so the file
   goes where it's put and the page can say it was saved, by the name it was given. Asked for
   2026-10-26. It starts in Downloads, then in the folder the last save went to (the one id, fm1s). A
   browser opens it only while the click that asked is fresh, about 5 s in Chrome, so a save that comes
   later downloads instead. A backup always downloads its first copy, however quick the read, so it never
   waits on a second answer, and Save backup again asks where. A write that fails downloads the file
   instead. A download can't report whether it was kept, so the page says it was handed to the browser,
   never that it was saved. The iPad's WorldWideWeb blocks <a download>, so the share sheet there and
   only there (Frank's deliver(), samplefound.com/apps/generate.html). Each says how it went
   ({how, name, why?}), or false when the person backed out. */
const PICKER = {id: 'fm1s', startIn: 'downloads', types: [{description: 'FM-1 kit file', accept: {'application/octet-stream': ['.fm1s']}}]};
const hasDialog = () => typeof window.showSaveFilePicker === 'function';
async function deliver(filename, blob, ask = true) {
  try {
    if (IS_IOS && navigator.canShare) {
      const file = new File([blob], filename, {type: blob.type || 'application/octet-stream'});
      if (navigator.canShare({files: [file]})) { await navigator.share({files: [file]}); return {how: 'shared', name: filename}; }
    }
  } catch (err) { if (err && err.name === 'AbortError') return false; }
  if (ask && hasDialog() && (!navigator.userActivation || navigator.userActivation.isActive)) {
    let handle = null, out = null;
    try { handle = await window.showSaveFilePicker({...PICKER, suggestedName: filename}); }
    catch (err) { if (err && err.name === 'AbortError') return false; }
    if (handle) {
      try { out = await handle.createWritable(); await out.write(blob); await out.close(); return {how: 'saved', name: handle.name}; }
      catch (err) { if (out) out.abort().catch(() => {}); download(filename, blob); return {how: 'download', name: filename, why: tr(err)}; }
    }
  }
  download(filename, blob);
  return {how: 'download', name: filename};
}
function download(filename, blob) {
  const url = URL.createObjectURL(blob), a = document.createElement('a');
  a.href = url; a.download = filename;
  document.body.appendChild(a); a.click(); a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1500);
}
const handedOver = r => r.how === 'saved' ? 'Saved ' + r.name + '.' : r.how === 'shared' ? 'Shared ' + r.name + '.'
  : (r.why ? 'Couldn\'t save it there: ' + r.why.replace(/\.?$/, '.') + ' Downloading ' + r.name + ' instead.' : 'Downloading ' + r.name + '.') + ' Check it arrived in your downloads.';
const fileSafe = s => String(s).replace(/[\/\\:*?"<>|]+/g, '_').trim() || 'FM-1 kit';
function stamp() { const d = new Date(), z = n => String(n).padStart(2, '0'); return d.getFullYear() + '-' + z(d.getMonth() + 1) + '-' + z(d.getDate()) + ' ' + z(d.getHours()) + z(d.getMinutes()); }
const octets = data => new Blob([data], {type: 'application/octet-stream'});
async function saveKit() {
  if (!fits()) return say('The kit is over the 19.55 s a kit file holds. Trim a slot first.');
  const before = kit, bank = buildBank(), name = fileSafe(kit.name || 'FM-1 kit') + '.fm1s', r = await deliver(name, octets(bank));
  if (r) {
    const crc = L.crcOf(bank);
    file([crc]);
    if (kit === before) { kit = {...kit, src: crc}; dirty = false; settleEditor(); }
    sayFresh(handedOver(r), false, 'kit');
    renderButtons();
  }
}

/* ---------------------------------------------------------------- the library
   The kits built here or opened from files, each an ordinary one-kit bank (its bytes, never its audio
   apart), and the list that goes on the FM-1, in the order PRESETS steps through it. A kit is kept
   while its bytes are in a file this visit made or opened (filed), or while the FM-1 holds it by the
   last read of its bank (held, by CRC, so an edited kit isn't kept by its old self) and the list still
   holds it: taken off the list, the next write erases the FM-1's copy, so a kit whose only copy is there
   stops counting as kept the moment it comes off (the commissioning critic, 2026-11-09); the list's order
   and names are kept while they're in such a file (arranged) or are what the FM-1 holds. The page
   warns before it unloads with anything that isn't kept. Library changes have their own undo, and
   undoing a Save kit to library puts the kit back in the editor. */
let library = {kits: [], list: []}, libUndo = [], arranged = true, nextId = 1, hoverId = null;
let held = {crcs: [], names: null};
const filed = new Set();      // the CRC of every kit this visit put in a file or opened from one
const entryOf = id => library.kits.find(e => e.id === id) || null;
const listEntries = () => library.list.map(entryOf).filter(Boolean);
const listBytes = extra => { const banks = listEntries().map(e => e.bank); if (extra) banks.push(extra.bank); return banks.length ? L.bytesFor(banks) : 0; };
const listFits = () => listBytes() <= L.CAPACITY;
const canAdd = e => !library.list.includes(e.id) && library.list.length < L.KITS && listBytes(e) <= L.CAPACITY;
const kitSec = e => e.seconds.toFixed(2) + ' s';
function libRemember(editor) { unpromise('lib'); unsayLibrary(); libUndo.push({library, arranged, editor}); if (libUndo.length > 40) libUndo.shift(); }
const kept = e => filed.has(e.crc) || (held.crcs.includes(e.crc) && library.list.includes(e.id));
const listKept = () => arranged || (!!held.names && held.crcs.length === library.list.length &&
  listEntries().every((e, i) => held.crcs[i] === e.crc && held.names[i] === e.screen));
/* A kit whose bytes went into a file counts as saved wherever those bytes turn up again: after Undo, built
   once more, or off the list with the FM-1 gone (the commissioning critic, 2026-12-29). Its row says so at
   once. Only the rows' notes are touched, so a name being typed on the list keeps its cursor. */
function file(crcs) { for (const c of crcs) filed.add(c); renderKept(); }
function renderKept() {
  for (const li of $('klist').querySelectorAll('.kr')) { const e = entryOf(Number(li.dataset.id)); if (e) li.querySelector('.uns').hidden = !!kept(e); }
}
function setEntry(id, change) { library = {...library, kits: library.kits.map(e => e.id === id ? {...e, ...change} : e)}; }
function newEntry(bank, name, screen, source) {
  const info = L.kit(bank);
  return {id: nextId++, bank, name, screen, source, crc: info.crc, seconds: info.seconds, filled: info.entries.filter(x => x.frames).length};
}
/* A kit's FM-1 name leaves out what comes before the first " - " in its name, which in "Empire Breaks -
   Bank Kit" is the expansion pack, the same for every kit from it, so the screen's ten characters go to
   the kit: BANK KIT, not EMPIRE BRE. The library keeps the whole name. Added 2026-10-26; across the 64
   kits fm1kit builds it takes 29 different names to 60. */
const kitPart = name => { const m = /^(.+?)\s[-\u2013]\s+(\S.*)$/.exec(String(name)); return m ? m[2] : String(name); };
const defaultScreen = (name, n) => L.screenName(kitPart(name)) || L.screenName(name) || ('KIT ' + n);

/* The editor's kit into the library: a new kit goes on the FM-1 list too when it fits, and the editor
   starts the next kit. A kit opened from the library for editing replaces itself there. */
function addFromEditor() {
  if (!filledCount() || !fitsList() || working) return;
  let bank;
  try { bank = buildBank(); } catch (e) { return say(tr(e)); }
  const crc = L.crcOf(bank), own = linked(), twin = library.kits.find(e => e.crc === crc);
  if (twin && twin !== own) return say('That kit is already in the library as ' + twin.name + '.');
  const name = kit.name.trim() || (own ? own.name : 'Kit ' + (library.kits.length + 1));
  /* The kit's history up to here is in the library now; the library's own undo of this step puts the
     kit back in the editor as it is. */
  stopAll();
  if (!dirty && filed.has(kit.src)) filed.add(crc);      // the same kit, packed again
  settleEditor();
  libRemember({kit: {...kit}, dirty, crc});
  if (!busy) unsay('lib');     // what the Library last said was before this kit
  let message;
  if (own) {
    const unchanged = twin === own;
    const next = unchanged ? {...own, name} : {...newEntry(bank, name, own.screen, 'Built here'), id: own.id};
    library = {...library, kits: library.kits.map(e => e.id === own.id ? next : e)};
    message = unchanged ? name + ' is unchanged in the library.' : 'Saved to the library: ' + name + (library.list.includes(own.id) ? ', kit ' + (library.list.indexOf(own.id) + 1) + ' on the FM-1 list.' : '.');
    if (!unchanged && library.list.includes(own.id) && !listFits()) message += ' The list is ' + L.over(listBytes()) + ' over now; take a kit off it.';
  } else {
    const e = newEntry(bank, name, defaultScreen(name, library.kits.length + 1), 'Built here');
    const onList = canAdd(e);
    library = {kits: library.kits.concat(e), list: onList ? library.list.concat(e.id) : library.list};
    arranged = arranged && !onList;
    message = 'Saved to the library: ' + name + (onList ? ', and on the FM-1 list as kit ' + library.list.length + '.'
      : library.list.length >= L.KITS ? '. The FM-1 list already holds 16 kits.' : '. It doesn\'t fit on the FM-1 list: it\'s ' + L.over(listBytes(e)) + ' too long.');
  }
  remember();
  undoStack[undoStack.length - 1].unsaved = false;      // it's in the library now
  kit = newKit(); selected = 0; dirty = false;
  say(message);
  say('The editor is clear for the next kit.', true);
  render();
  toCaption('kit');     // Save kit to library has just gone off
}
function editEntry(id) {
  const e = entryOf(id);
  if (!e || working) return;
  stopAll();
  showView('kit');
  openBank(e.bank, e.name, true);
  kit = {...kit, libId: id};
  render();
  $('tabKit').focus();     // the kit opens above, from its top
}
function removeEntry(id) {
  const e = entryOf(id);
  if (!e) return;
  libRemember();
  library = {kits: library.kits.filter(x => x.id !== id), list: library.list.filter(x => x !== id)};
  if (playingKey === id || making && making.key === id) stopAll();     // playing, or about to
  if (kit.libId === id) unsay('kit');     // the editor keeps the id, so Undo here puts the two back together
  say(e.name + ' removed from the library. Undo brings it back.');
  render();
}
function addToList(id) {
  const e = entryOf(id);
  if (!e || !canAdd(e)) return;
  libRemember();
  library = {...library, list: library.list.concat(id)};
  arranged = false;
  say('Added ' + e.name + '. ' + freeText() + '.');
  render();
  toCaption('lib');     // its Add button is gone
}
function moveOnList(n, by) {
  const list = library.list.slice(), m = n + by;
  if (m < 0 || m >= list.length) return;
  libRemember();
  [list[n], list[m]] = [list[m], list[n]];
  library = {...library, list}; arranged = false;
  render();
}
function offList(n) {
  const e = entryOf(library.list[n]);
  libRemember();
  library = {...library, list: library.list.filter((_, i) => i !== n)}; arranged = false;
  say((e ? e.name : 'The kit') + ' is off the FM-1 list and stays in the library. ' + freeText() + '.');
  render();
}
/* A library file restores its list, in its order and with its names; a kit already here is found by
   its CRC rather than added twice. The kits that were on the list stay in the library. */
function restoreLibrary(parsed, label, inFile = true) {
  libRemember();
  if (inFile) file(parsed.kits.map(k => k.crc));
  const kits = library.kits.slice(), list = [];
  parsed.kits.forEach((k, i) => {
    const at = kits.findIndex(x => x.crc === k.crc);
    let e;
    if (at < 0) { e = newEntry(k.bank, k.name || 'Kit ' + (i + 1), k.name, 'From ' + label); kits.push(e); }
    else { e = {...kits[at], screen: k.name}; kits[at] = e; }
    if (!list.includes(e.id) && list.length < L.KITS) list.push(e.id);
  });
  const others = kits.length - list.length;
  library = {kits, list}; arranged = inFile;
  showView('lib');
  say('Opened ' + label + ': ' + plural(list.length, 'kit') + ', on the FM-1 list in the file\'s order' + (others ? '. Your other kits stay in the library.' : '.'));
  render();
}
/* One kit file into the library, and onto the list when it fits. */
function addKitFile(bank, label, inFile = true) {
  const crc = L.crcOf(bank), twin = library.kits.find(e => e.crc === crc);
  if (inFile) file([crc]);
  if (twin) return say(label + ' is already in the library as ' + twin.name + '.');
  libRemember();
  const stem = K.stem(label), e = newEntry(bank, stem, defaultScreen(stem, library.kits.length + 1), 'From ' + label), onList = canAdd(e);
  library = {kits: library.kits.concat(e), list: onList ? library.list.concat(e.id) : library.list};
  if (onList) arranged = false;
  say(stem + ' is in the library' + (onList ? ', on the FM-1 list as kit ' + library.list.length + '.' : ', not on the FM-1 list: it doesn\'t fit.'));
  render();
}
async function openKitFiles(list) {
  const banks = list.filter(e => !K.isJunk(e.path) && /\.fm1s$/i.test(e.path)), wavs = list.filter(e => /\.wav$/i.test(e.path));
  if (!banks.length && wavs.length) { showView('kit'); return busyWith(() => bringIn(list, null)); }
  if (!banks.length) return say('Only .fm1s kit files open here. WAV samples go in under Build a kit.');
  /* Several files get one caption between them, since each would replace the last. */
  const had = new Set(library.kits.map(e => e.id)), failed = [];
  let opened = 0;
  for (const b of banks) {
    const label = K.baseName(b.path);
    try {
      const parsed = L.read(await b.read());
      if (parsed.indexed) restoreLibrary(parsed, label); else addKitFile(parsed.kits[0].bank, label);
      opened++;
    } catch (e) { failed.push(badKit(label, e)); }
  }
  if (banks.length > 1 && opened) {
    /* The kits these files brought, not the ones that were here. */
    const more = library.kits.filter(e => !had.has(e.id)), on = more.filter(e => library.list.includes(e.id)).length, off = more.length - on;
    sayFresh('Opened ' + (failed.length ? opened + ' of ' : '') + banks.length + ' files: ' + (!more.length ? 'every kit in them was already in the library.' :
      plural(more.length, 'new kit') + ' in the library, ' + (!off ? 'and on the FM-1 list.' : !on ? 'not on the FM-1 list.' : on + ' of them on the FM-1 list and ' + off + ' not on it.')));
  }
  sayFailed(failed);
  if (wavs.length) say(plural(wavs.length, 'WAV') + ' left out: samples go in under Build a kit.', true);
  const others = list.filter(e => !K.isJunk(e.path)).length - banks.length - wavs.length;
  if (others) say(plural(others, 'file') + ' that ' + (others === 1 ? 'isn\'t a kit file' : 'aren\'t kit files') + ' left out.', true);
}
async function saveLibrary() {
  const entries = listEntries();
  if (!entries.length) return;
  let data;
  try { data = L.pack(entries.map(e => ({bank: e.bank, name: e.screen}))); } catch (e) { return say(tr(e)); }
  const name = 'FM-1 library ' + stamp() + '.fm1s', before = library, r = await deliver(name, octets(data));
  if (r) {
    file(entries.map(e => e.crc));
    /* The names in the file are the ones it was packed with: one typed meanwhile isn't in it. */
    if (library.list === before.list && listEntries().every((e, i) => e.screen === entries[i].screen)) arranged = true;
    const rest = library.kits.length - entries.length;
    sayFresh(handedOver(r), false, 'lib');
    if (rest) say(plural(rest, 'kit') + ' not on the FM-1 list ' + (rest === 1 ? 'isn\'t' : 'aren\'t') + ' in that file.', true, 'lib');
    renderLibButtons();
  }
}

/* The meter in bank time: each kit's blocks, with the headers and the index counted for the bytes
   they take, against the 19.55 s the bank holds. A kit pointed at in Your kits shows where it would
   land, hatched, or in amber when it wouldn't fit. */
const freeOf = bytes => Math.max(0, Math.floor(L.CAP_UNITS - (bytes ? L.units(bytes) : 0))) / 100;
const freeText = () => freeOf(listBytes()).toFixed(2) + ' s free';
function renderLibMeter() {
  const total = listBytes(), units = total ? L.units(total) : 0, over = total > L.CAPACITY, n = library.list.length;
  $('lUsed').textContent = (units / 100).toFixed(2) + ' s';
  $('lFree').textContent = over ? 'over by ' + L.over(total) : freeOf(total).toFixed(2) + ' s free · ' + plural(n, 'kit');
  $('lmeter').classList.toggle('over', over);
  const span = L.CAPACITY - L.HEADER;
  let html = listEntries().map((e, i) => {
    const w = (i ? e.bank.length : e.bank.length - L.HEADER + L.INDEX) / span * 100;
    return '<span class="seg' + (i % 2 ? ' alt' : '') + '" style="width:' + Math.min(100, w).toFixed(3) + '%" title="' + esc(e.name + ', ' + kitSec(e)) + '">' + (w > 3.5 ? i + 1 : '') + '</span>';
  }).join('');
  const h = hoverId != null && !library.list.includes(hoverId) ? entryOf(hoverId) : null;
  if (h) {
    const ok = canAdd(h), after = listBytes(h);
    const hint = ok ? h.name + ' would bring it to ' + (L.units(after) / 100).toFixed(2) + ' s, with ' + freeOf(after).toFixed(2) + ' s free.'
      : library.list.length >= L.KITS ? 'The FM-1 holds 16 kits at most.' : h.name + ' needs ' + kitSec(h) + '. Only ' + freeText().replace(' free', '') + ' is free.';
    html += '<span class="ghost' + (ok ? '' : ' no') + '" title="' + esc(hint) + '" style="width:' + (Math.min(after - (total || L.HEADER), Math.max(0, L.CAPACITY - (total || L.HEADER))) / span * 100).toFixed(3) + '%"></span>';
  }
  $('lbar').innerHTML = html;
  warn('lib', over ? 'The list is ' + L.over(total) + ' over. Take a kit off it' : '');
}
function renderLibrary() {
  const n = library.kits.length;
  renderHeader();
  $('libN').textContent = n ? ' · ' + n : '';
  renderLibMeter();
  const rest = library.kits.filter(e => !library.list.includes(e.id)), fitting = rest.filter(canAdd);
  const r = rest.length, f = fitting.length;
  $('libFits').textContent = !r ? '' : r + ' not on the list · ' + (r === 1 ? f ? 'it fits' : 'it doesn\'t fit' : f === r ? 'all fit' : f ? f + (f === 1 ? ' fits' : ' fit') : 'none fit');
  const box = $('klist'), focus = document.activeElement && box.contains(document.activeElement) ? document.activeElement : null;
  const focusKey = focus ? ['play', 'add', 'edit', 'del'].map(k => focus.dataset[k] != null ? k + ':' + focus.dataset[k] : '').join('') : '';
  box.innerHTML = n ? library.kits.map(e => {
    const on = library.list.indexOf(e.id), ok = canAdd(e), cls = on >= 0 ? 'added' : ok ? 'fit' : 'nofit';
    const stat = on >= 0 ? '<span class="stat"><span class="sq a"></span>To load · ' + (on + 1) + '</span>'
      : ok ? '<span class="stat"><button class="mini" type="button" data-add="' + e.id + '" aria-label="Add ' + esc(e.name) + ' to the FM-1 list">Add</button></span>'
      : '<span class="over">' + (library.list.length >= L.KITS ? '16 kits at most' : L.over(listBytes(e)) + ' too long') + '</span>';
    return '<li class="kr ' + cls + '" data-id="' + e.id + '">' +
      '<button class="mini" type="button" data-play="' + e.id + '" aria-pressed="false" aria-label="Preview ' + esc(e.name) + '">' + PLAY + '</button>' +
      '<span><span class="nm">' + esc(e.name) + '</span><span class="from">' + esc(e.source) + ' · ' + plural(e.filled, 'slot') + '<span class="uns"' + (kept(e) ? ' hidden' : '') + '> · <span class="ns">not saved</span></span></span></span>' +
      '<span class="len">' + kitSec(e) + '</span>' + stat +
      '<span class="minis"><button class="mini" type="button" data-edit="' + e.id + '" aria-label="Edit ' + esc(e.name) + '">Edit</button>' +
      '<button class="mini" type="button" data-del="' + e.id + '" aria-label="Remove ' + esc(e.name) + ' from the library">&#x2715;&#xFE0E;</button></span></li>';
  }).join('') : '<li class="empty-lib">No kits yet. Build one under Build a kit and save it to the library, or use Add kit files. You can drop .fm1s files here too.</li>';
  if (focusKey) {
    const [k, v] = focusKey.split(':'), again = box.querySelector('[data-' + k + '="' + v + '"]');
    if (again) again.focus();
  }
  /* On the FM-1: each kit one line, its screen name and its length; the 808 after the last. */
  const on = $('onlist'), list = listEntries();
  on.innerHTML = list.map((e, i) => '<li class="or" data-id="' + e.id + '">' +
    '<span class="ix">' + (i + 1) + '</span>' +
    '<input class="scr" type="text" data-name="' + e.id + '" maxlength="' + L.NAME_CHARS + '" spellcheck="false" autocomplete="off" value="' + esc(e.screen) + '" title="' + esc(e.name) + '" aria-label="Screen name for ' + esc(e.name) + '">' +
    '<span class="len">' + kitSec(e) + '</span>' +
    '<span class="minis">' +
      '<button class="mini" type="button" data-up="' + i + '" aria-label="Move ' + esc(e.name) + ' up"' + (i ? '' : ' disabled') + '>&#x2191;&#xFE0E;</button>' +
      '<button class="mini" type="button" data-down="' + i + '" aria-label="Move ' + esc(e.name) + ' down"' + (i < list.length - 1 ? '' : ' disabled') + '>&#x2193;&#xFE0E;</button>' +
      '<button class="mini" type="button" data-off="' + i + '" aria-label="Take ' + esc(e.name) + ' off the FM-1 list">&#x2715;&#xFE0E;</button>' +
    '</span></li>').join('') +
    '<li class="or built" title="Built in. Plays when PRESETS turns past the last kit."><span class="ix">' + (list.length + 1) + '</span><span class="nm808">808</span><span class="len">0.00 s</span><span></span></li>';
  renderPlaying();
  layoutOnFm();
}
function renderLibButtons() {
  const n = library.list.length, several = !caps || caps.several;
  $('libUndo').disabled = !libUndo.length;
  $('onClear').disabled = !n || busy;
  $('saveLib').disabled = !n || !listFits() || busy;
  if (progressOn !== 'write') $('write').querySelector('span').textContent = several ? 'Write ' + plural(n, 'kit') + ' to FM-1' : 'Write kit 1 to FM-1';
  if (progressOn !== 'backupKit') $('backupKit').querySelector('span').textContent = 'Back up the FM-1\'s kits';
  if (progressOn !== 'addHeld') $('addHeld').querySelector('span').textContent = 'Add the FM-1\'s kits';
}

/* On the FM-1 and the two boxes beside it share one grid's rows, 55 px each above 900 px, so every line
   on the right lands on one on the left (settled 2026-11-08). Write and Save library file take the first
   rows they need, Already on the FM-1 the rest; when the list is too short for what the boxes hold, empty
   rows after the 808 make up the difference. */
const WIDE = window.matchMedia ? window.matchMedia('(min-width:901px)') : {matches: true};
function layoutOnFm() {
  const ol = $('onlist'), r1 = $('r1'), r2 = $('r2');
  for (const f of [...ol.querySelectorAll('.or.fill')]) f.remove();
  if (!WIDE.matches || $('viewLib').hidden) { r1.style.gridRow = r2.style.gridRow = ''; return; }
  const ROW = 55, rows = ol.children.length + 1;          // the heading, the kits and the 808
  const need = el => Math.max(1, Math.ceil((el.firstElementChild.offsetHeight + 33) / ROW));
  const a1 = need(r1), total = Math.max(rows, a1 + need(r2));
  for (let k = rows; k < total; k++) ol.insertAdjacentHTML('beforeend', '<li class="or fill" aria-hidden="true"></li>');
  r1.style.gridRow = '1 / ' + (1 + a1);
  r2.style.gridRow = (1 + a1) + ' / ' + (1 + total);
}

/* ---------------------------------------------------------------- the FM-1
   Connecting, the identity and capability questions, and every one-kit transfer go through M-VAVE's own
   code, unchanged: FM1Web.Library (sdk/WebUpdate.js) and FM1Samples (sdk/Samples.js). A library of
   several kits is sent with the same commands by page/transfer.js, which reads it all back. The Library
   refuses a query while another is running; the page also runs one transfer at a time (busy). */
/* Writing goes by what the browser can do, not by what it calls itself: iOS has no Web MIDI and gets the
   header's words, while a phone's Chrome with Web MIDI writes as it always could (never tried on a unit). */
const MIDI_OK = !!navigator.requestMIDIAccess;
/* The firmware release that holds several kits, as its FX screen shows it (page/build.py fills it in
   from app/screen.c). */
const RELEASE = '/*@release*/';
/* Chrome 152 on macOS corrupted outgoing SysEx and 153 fixed it (seen on a Mac, 2026-10). */
const CHROME_152_MAC = /Macintosh/.test(navigator.userAgent) && /Chrome\/152\./.test(navigator.userAgent);
/* What FM1Web.Library says when the unit answers no project-library question at all, or answers it wrong. */
const NO_LIBRARY = /设备未响应|当前固件未支持这个项目库/;
/* Who an FM-1 says it is, by the update protocol's identity question: stock V15, or M-VAVE's updater in update
   mode, which answers ota-FM-1_015, or ota-FM1C_ and part of the build it was armed with (sdk/WebUpdate.js
   prepare). Neither has a project library. */
const STOCK = 'FM-1_015', V16 = 'FM-1_016', UPDATE_MODE = /^ota-/i;
let access = null, lib = null, caps = null, ident = '', unit = null, busy = false, backedUp = false, lastBackup = null, abort = null, pendingWrite = null, refreshTimer = 0;
let devCls = '', connecting = false, progressOn = null;
/* Whether this page has reached an FM-1 (it answered who it is), and, when no link is up, why: 'stock',
   'update' (update mode), 'gone' (its ports went), or '' (never connected, or it couldn't). */
let reached = false, away = '';

/* Every page's link hears every reply the FM-1 sends to any page, since Chrome hands each page every message
   on a port it has open, and M-VAVE's Link stops for good once 32 of them pile up unread: it sets its error,
   '设备响应过多，已停止升级', and every read after throws it (sdk/WebUpdate.js, Link). Library.query empties the
   pile as each query starts but leaves the error, so Frank × FM-1 backing up while this page sat
   connected stopped this page's link: Write blamed a changed FM-1, Back up failed, and only a reload brought
   it back (the commissioning critic, 2026-11-09). The pinned file stays as it is. This page's Library clears
   the pile and the error before every query it sends, Library's own included, since nothing that came while
   it waited was an answer to it. */
const JAMMED = /设备响应过多/;
function hearOwn(l) {
  const query = l.query.bind(l);
  l.query = (...args) => { if (l.link) { l.link.queue.length = 0; l.link.error = null; } return query(...args); };
  return l;
}
/* If a transfer still ends on that stop, the link is opened again, once, and the transfer runs again from
   its start, as Frank × FM-1's do. The page keeps its link open between transfers, since its ports going
   are how it notices an unplug. lib.connect() lets the old link go and opens a new one on the same
   Library, so a write question still answers for it. A write that runs again starts over from begin
   (command 12, or M-VAVE's samplesWrite from its first question), never midway: the bank it writes is the
   one the question named, and the stopped write was canceled first (transfer.js, samplesWrite). */
async function withLink(job) {
  try { return await job(); }
  catch (e) {
    if (!JAMMED.test(String(e && e.message)) || !lib) throw e;
    await lib.connect();
    return job();
  }
}

const linkUp = () => !!(lib && lib.link && !lib.link.lost);
const lostLink = e => /USB 已断开|USB 连接已断开/.test(String(e && e.message));
function explain(e) {
  const m = String(e && e.message || e), text = tr(e);
  if (e && (e.name === 'SecurityError' || e.name === 'NotAllowedError')) return 'Chrome needs permission to talk to the FM-1. Allow MIDI for this page (the icon in the address bar), then connect again.';
  if (/未找到支持项目库|设备未响应|当前固件未支持这个项目库/.test(m)) return text + '. Kits go onto an FM-1 running Frank × FM-1 or M-VAVE\'s Open firmware; their stock firmware can\'t take one this way.';
  return text;
}
/* A failed transfer in words: the FM-1's own error codes (app/transfer.c sends 64 minus the error). */
function transferError(e) {
  if (lostLink(e)) return 'USB came loose partway.';
  const code = e && e.deviceCode;
  if (code === 66) return 'the FM-1\'s flash reported an error.';
  if (code === T.BUSY) return e.stage === 'finishing' ? 'the FM-1\'s flash stayed busy at the end, so nothing was committed.' : 'the FM-1\'s flash was busy.';
  if (code === 71) return 'the FM-1 refused what was sent, or stopped waiting for the rest.';
  if (code === 72) return 'the FM-1 ran out of memory.';
  return tr(e);
}
/* The FM-1 as the header shows it: a state (the status picture's words, for screen readers) and a note.
   Not connected, the note cell shows how to connect in pictures; connected, it's hatched and the words stay
   for screen readers; connecting or an error, it says so in words. */
const devState = () => $('devState').textContent;
function deviceLine(state, note, cls, html) {
  $('devState').textContent = state;
  $('devTitle').textContent = state;
  if (html) $('devNote').innerHTML = note; else $('devNote').textContent = note;
  devCls = cls || '';
  renderButtons();
}
const unitName = (k, i, n) => k.name || (n === 1 ? 'KIT' : 'KIT ' + (i + 1));
const unitSec = k => k.slots.reduce((s, x) => s + Math.ceil(x.frames / K.CHUNK_FRAMES), 0) / 100;
/* Whether the FM-1 holds what writing the list now would put there. */
function unitMatches() {
  if (!unit || unit.state !== 2 || !unit.kits) return false;
  const list = listEntries();
  if (caps && !caps.several) return !!list.length && unit.kits[0].crc === list[0].crc;
  return unit.kits.length === list.length && list.every((e, i) => unit.kits[i].crc === e.crc && unit.kits[i].name === e.screen);
}
/* Why Write, or Back up and Add, can't be pressed, said directly under it and read with it
   (aria-describedby); '' when it can, or while it runs and fills with its own progress. Asked for by the
   commissioning critic, 2026-11-09: at 901 px the only reason was in the caption, under Your kits. */
function offWhy(what) {
  if (installing()) return INSTALLING_WHY();
  if (connecting) return 'Connecting to the FM-1';
  if (away === 'stock') return what === 'write' ? 'Stock firmware can\'t take kits' : 'Stock firmware can\'t send its kits';
  if (away === 'update') return 'Finish the write in Frank × FM-1 first';
  return 'Connect the FM-1 first';
}
function writeWhy(connected, list, several) {
  if (!MIDI_OK) return 'Writing needs Chrome on a Mac or PC';
  if (progressOn === 'write') return '';
  if (!connected || installing()) return offWhy('write');
  if (busy) return 'Wait: the page is talking to the FM-1';
  if (working) return 'Wait: the samples are still being read';
  if (pendingWrite) return 'Answer the question below first';
  if (!list.length) return 'Put a kit on the FM-1 list first';
  if (several && !listFits()) return 'The list is over what the FM-1 holds. Take a kit off it';
  return '';
}
function heldWhy(connected) {
  if (!MIDI_OK) return 'Reading the FM-1 needs Chrome on a Mac or PC';
  if (progressOn === 'backupKit' || progressOn === 'addHeld') return '';
  if (!connected || installing()) return offWhy('read');
  if (busy) return 'Wait: the page is talking to the FM-1';
  if (pendingWrite) return 'Answer the question below first';
  if (!unit) return '';
  if (unit.state === 0) return 'It has no kit yet, so there\'s nothing to read';
  if (unit.state === 1 || unit.state === 3) return 'Wait: it\'s busy with its kits';
  if (unit.state !== 2) return 'Its kits fail their check, so there\'s nothing to read';
  return '';
}
const HOW = 'Plug the FM-1 in by USB, switch it on, press Connect FM-1, and allow MIDI if Chrome asks.';
const GONE = 'The FM-1 restarted or was unplugged', GONE_NOTE = 'This page connects again on its own once it\'s back. If it doesn\'t, press Connect FM-1.';
/* Frank × FM-1 in this browser writing firmware, an install, an update, a resume or a restore, through the
   checks after it: it leaves a note in localStorage (generate.js writingNote), stamped every 10 s. While the
   note is there this page sends the FM-1 nothing, not even who it is, and shows no update-mode or other
   advice: the commissioning critic found it asking 2.4 s into a firmware write, and telling the user to
   switch the FM-1 off and on (2026-11-09). A note 3 minutes old is left by a page that closed. Once it goes,
   a page that had reached an FM-1 connects again. */
const WRITING = 'fm1-writing', WRITING_STALE = 180000;
/* What Frank's note says it's doing: installing (an install, an update or a resume) or restoring stock V15
   (the critic's fourth pass, 2026-11-09). */
const restoring = () => { const v = writingNote(); return !!v && v.what === 'restore'; };
const INSTALLING = () => 'Frank × FM-1 is ' + (restoring() ? 'restoring stock V15' : 'installing');
const INSTALLING_WHY = () => 'Wait: ' + INSTALLING();
const waitNote = () => 'This page waits, and connects again once the ' + (restoring() ? 'restore' : 'install') + ' is done.';
function writingNote() {
  try { const v = JSON.parse(localStorage.getItem(WRITING) || 'null'); return v && typeof v.at === 'number' ? v : null; } catch (_) { return null; }
}
const installing = () => { const v = writingNote(); return !!v && Date.now() - v.at < WRITING_STALE; };
let installTimer = 0, wasInstalling = false;
/* The header while the note is up, linked or not (the critic's third pass found it still saying FM-1
   connected at the start of an update), and once it goes: the connected line again if the link held, or a
   neutral Reconnecting... for the 2 s before the reconnect, not the red unplugged line. */
function installChanged() {
  clearTimeout(installTimer);
  const now = installing(), v = writingNote();
  if (now) installTimer = setTimeout(installChanged, Math.max(50, v.at + WRITING_STALE - Date.now() + 50));
  if (now !== wasInstalling) {
    wasInstalling = now;
    if (now) {
      /* An open write question is closed: answered now, it would write during the install (the critic's
         third pass found 658 frames sent in phase 1 that way). */
      clearTimeout(comeBack); clearTimeout(refreshTimer); dropConfirm();
      if (!busy) deviceLine(INSTALLING(), waitNote(), 'wait');
    } else if (!busy) {
      if (linkUp()) connectedLine();
      else if (reached) { deviceLine('Reconnecting...', 'Keep the FM-1 plugged in.', 'wait'); comeTries = 0; comeBack = setTimeout(cameBack, SETTLE); }
      else deviceLine('FM-1 not connected', HOW, '');
    }
  }
  renderButtons();
}
window.addEventListener('storage', e => { if (e.key === WRITING || e.key === null) installChanged(); });
/* The note the other way: for the whole of each of this page's own transfers, a kit write (one kit or a
   library) or a read (Back up, Add the FM-1's kits, connecting, asking again while the bank settles), it
   leaves fm1-assemble-busy in localStorage, stamped every 10 s, gone in a finally or when the page closes,
   and Frank × FM-1 waits for it to go before it starts an install, an update, a resume, a restore or a
   backup; it never stops a transfer that has started (the critic's third pass, 2026-11-09). */
const BUSY_NOTE = 'fm1-assemble-busy', BUSY_BEAT = 10000;
let busyBeat = 0, busyNoting = false;
function busyNote(what) {
  clearInterval(busyBeat);
  busyNoting = !!what;
  try {
    if (what) {
      const put = () => localStorage.setItem(BUSY_NOTE, JSON.stringify({at: Date.now(), what}));
      put(); busyBeat = setInterval(put, BUSY_BEAT);
    } else localStorage.removeItem(BUSY_NOTE);
  } catch (_) {}
}
window.addEventListener('pagehide', () => { if (busyNoting) busyNote(null); });
/* Leaving the note and looking at Frank's isn't one step across two pages, so after leaving its own the
   page looks again, and if Frank's is there too it takes its own back and sends nothing (the critic's
   third pass, 2026-11-09). Frank looks again just before it writes, and waits for this one to go. */
function claim(what) {
  if (installing()) return false;
  busyNote(what);
  if (installing()) { busyNote(null); return false; }
  return true;
}
/* A link is let go only once its ports report disconnected, and never in the middle of a transfer,
   whose own error says what happened. */
function renderDevice() {
  if (lib && lib.link && lib.link.lost && !busy) {
    /* Whatever was asked or backed up was about the FM-1 that's gone: the next connection may be
       another, so the question closes and the backup no longer counts for it. An install's restart ends
       the link as an unplug does, so the words say either (the commissioning critic, 2026-11-09). */
    const l = lib; lib = null; unit = null; caps = null; ident = ''; backedUp = false; away = 'gone'; dropConfirm(); l.disconnect().catch(() => {});
    if (installing()) deviceLine(INSTALLING(), waitNote(), 'wait');
    else deviceLine(GONE, GONE_NOTE, 'bad');
    return;
  }
  /* While Frank × FM-1's note is up the header says only that, whatever a transfer of this page's own
     that finished meanwhile said; once it goes, installChanged puts the right line back. */
  if (MIDI_OK && installing() && devCls !== 'wait') {
    devCls = 'wait';
    $('devState').textContent = $('devTitle').textContent = INSTALLING();
    $('devNote').textContent = waitNote();
  }
  /* A write question names a list: once the list, its order or a screen name changes, it's no longer the question. */
  if (pendingWrite && !busy) {
    const now = pendingWrite.several ? listEntries() : listEntries().slice(0, 1);
    if (now.length !== pendingWrite.ids.length || now.some((e, i) => e.id !== pendingWrite.ids[i] || e.screen !== pendingWrite.screens[i])) dropConfirm();
  }
  const connected = linkUp(), list = listEntries(), several = !caps || caps.several;
  const mode = !MIDI_OK ? 'hatch' : devCls === 'wait' ? 'say' : connected ? 'hatch' : devCls === 'bad' || connecting ? 'say' : 'how';
  $('how').className = 'note ' + mode + (devCls === 'bad' ? ' bad' : '');
  $('how').title = mode === 'how' ? $('devNote').textContent : '';
  $('st').classList.toggle('on', connected);
  $('st').title = $('devState').textContent;
  /* Connected can be pressed: it connects again, as Frank × FM-1's does. */
  const c = $('connect');
  c.className = 'btn2 ' + (connected ? 'crt' : 'ink');
  c.firstChild.textContent = connected ? 'Connected' : connecting ? 'Connecting...' : 'Connect FM-1';
  c.disabled = busy || !MIDI_OK || installing();
  c.title = connected ? 'Connect again' : '';
  const readable = connected && !busy && !pendingWrite && !!unit && unit.state === 2 && !installing();
  $('backupKit').disabled = $('addHeld').disabled = !readable;
  $('backupActs').hidden = !lastBackup;
  $('saveBackup').disabled = $('openBackup').disabled = busy;
  $('write').disabled = !connected || busy || working || !!pendingWrite || !list.length || (several && !listFits()) || installing();
  $('writeWhy').textContent = writeWhy(connected, list, several);
  $('heldWhy').textContent = heldWhy(connected);
  $('cancelRow').hidden = !abort;
  renderLibButtons();
  const u = $('unit');
  u.hidden = !connected || !unit;
  if (connected && unit) {
    if (unit.state !== 2) u.innerHTML = '<p>' + esc(['The FM-1 has no kit yet.', 'The FM-1 is checking its kits.', '', 'The FM-1 is writing its kits.', 'The FM-1\'s bank failed its check. Write the library to fix it.'][unit.state] || 'The FM-1\'s bank is in an unknown state.') + '</p>';
    else {
      /* What the box holds is the kits; the firmware is named in the header, in words (the raw identity,
         FM-1_8000014 then, said nothing to a person: the commissioning critic, 2026-11-09). */
      const n = unit.kits.length;
      u.innerHTML = '<p>' + (unitMatches() ? (several ? 'Same kits as the list here' : 'Same kit as kit 1 here') : plural(n, 'kit')) + '</p>' +
        '<ol class="ul">' + unit.kits.map((k, i) => '<li class="u" title="' + unitSec(k).toFixed(2) + ' s"><b>' + (i + 1) + '</b>' + esc(unitName(k, i, n)) +
          (several && i === unit.playing ? '<span class="sq a" aria-hidden="true"></span><span class="vh"> (plays now)</span>' : '') + '</li>').join('') + '</ol>';
    }
  }
  layoutOnFm();
}

/* The bank's state and its kits. While the FM-1 is checking or writing its bank (states 1 and 3), it's
   asked again every 1.5 s until it settles. */
async function readUnit() {
  clearTimeout(refreshTimer);
  let state, bytes = 0, kits = null, playing = 0;
  if (caps && caps.several) {
    const info = await T.bankInfo(lib);
    ({state, bytes, playing} = info);
    if (state === 2) kits = await T.listKits(lib, info);
  } else {
    const info = await lib.query(11);
    state = FM1Samples.status(info);
    bytes = new DataView(info.buffer, info.byteOffset).getUint32(1, true);
    if (state === 2) kits = await T.listKits(lib, {bytes, kits: 1});
  }
  unit = {state, bytes, kits, playing};
  held = {crcs: kits ? kits.map(k => k.crc) : [], names: kits && caps && caps.several ? kits.map(k => k.name) : null};
  renderKept();
  /* The asking again runs as a transfer of its own (busy), so a write can't start between its reads. */
  if (state === 1 || state === 3) refreshTimer = setTimeout(() => {
    if (!linkUp() || busy || !claim('reading')) return;
    busy = true; renderButtons();
    withLink(readUnit).catch(() => {}).finally(() => { busy = false; busyNote(null); renderButtons(); });
  }, 1500);
}

/* The FM-1's ports coming and going. Frank × FM-1's install restarts the FM-1 twice, into update mode
   and back, and an unplug looks the same from here. A page that has reached an FM-1 before connects again
   on its own once one is back, 2 s after the last port appears, so it settles first (the commissioning
   critic, 2026-11-09: the page kept saying stock firmware can't take kits after Frank was installed).
   Only the FM-1's own firmware's ports count: Frank and M-VAVE's Open enumerate as FM1 Community, stock
   V15 as FM-1. Never M-VAVE's updater, USB Composite Device on a Mac, which is the FM-1 mid-write, and never
   a generic name such as USB MIDI Interface, another device (the critic's second pass, 2026-11-09). A press
   of Connect FM-1 still asks every port M-VAVE's updater would ask (sdk/WebUpdate.js pairs). On Windows, where
   M-VAVE says the application's port can read USB-Midi, the page may not connect again on its own, and
   Connect FM-1 does it; the note says so. The updater's port going still counts as the FM-1 going, so
   update-mode words don't outlast it. */
const OWN_PORT = /\bfm-?1\b/i, ANY_FM1_PORT = /\bfm-?1\b|composite/i;
const SETTLE = 2000;
let present = new Set(), presentAny = new Set(), comeBack = 0, comeTries = 0;
const portsNow = (re = OWN_PORT) => new Set(access ? [...access.inputs.values()].filter(p => p.state === 'connected' && re.test(p.name || '')).map(p => p.id) : []);
function portsChanged() {
  const now = portsNow(), any = portsNow(ANY_FM1_PORT), came = [...now].some(id => !present.has(id)), went = [...presentAny].some(id => !any.has(id));
  present = now; presentAny = any;
  /* With a link up, renderDevice lets it go once its ports say so; without one, what the header said was
     about an FM-1 that's gone. */
  if (went && !lib && !busy && reached) {
    away = 'gone';
    if (installing()) deviceLine(INSTALLING(), waitNote(), 'wait');
    else deviceLine(GONE, GONE_NOTE, 'bad');
  }
  if (came && reached && !installing()) { clearTimeout(comeBack); comeTries = 0; comeBack = setTimeout(cameBack, SETTLE); }
  setTimeout(renderButtons, 50);
}
async function cameBack() {
  if (linkUp() || installing()) return;
  if (!portsNow().size) { if (!lib && !busy && devState() === 'Reconnecting...') deviceLine(GONE, GONE_NOTE, 'bad'); return; }
  if (busy) { comeBack = setTimeout(cameBack, SETTLE); return; }
  await connect(true);
}

function connectedLine() {
  if (!caps) return;
  if (caps.several) deviceLine('FM-1 connected', 'There\'s room for up to ' + caps.most + ' kits. What it holds now is under Already on the FM-1, in the library.', 'on');
  else deviceLine('FM-1 connected', 'This FM-1\'s firmware holds one kit at a time, as M-VAVE\'s Open firmware does, so the first kit on the list goes on. ' +
    'Frank × FM-1 ' + RELEASE + ' holds up to 16: <a href="Frank%20%C3%97%20FM-1.html">Frank × FM-1</a> installs it.', 'on', true);
}
/* Connecting asks first only who the FM-1 is: the update protocol's identity question, which reads
   nothing and changes nothing, through M-VAVE's own updater (it opens the ports, asks, and closes them).
   An FM-1 in update mode, or on stock firmware, hears nothing more from this page, so an install running
   in Frank × FM-1 gets one question at most. Anything else gets the project library. Pressing Connected
   connects again the same way. auto is a reconnect after the FM-1 came back: one that doesn't answer yet
   is asked again twice, 2 s apart, before the page says so. */
async function connect(auto) {
  if (busy || installing()) return;
  if (CHROME_152_MAC) return deviceLine('Chrome needs an update', 'Chrome 152 on a Mac garbles messages to the FM-1. Update Chrome, then connect.', 'bad');
  if (!claim('reading')) return renderButtons();
  clearTimeout(comeBack);
  /* A new connection may be another FM-1: no open question or earlier backup carries over to it. */
  dropConfirm(); backedUp = false; ident = '';
  busy = true; connecting = true;
  deviceLine('Connecting...', 'Keep the FM-1 plugged in.');
  let l = null;
  try {
    if (lib) { const old = lib; lib = null; unit = null; caps = null; await old.disconnect().catch(() => {}); }
    if (!access) {
      access = await navigator.requestMIDIAccess({sysex: true});
      access.onstatechange = portsChanged;
      present = portsNow(); presentAny = portsNow(ANY_FM1_PORT);
    }
    const who = await T.identityWithout(access);
    if (who) reached = true;
    if (UPDATE_MODE.test(who) || who === STOCK) throw Object.assign(new Error(who), {identity: who});
    if (auto && !who) throw Object.assign(new Error('no answer'), {quiet: true});
    l = hearOwn(new FM1Web.Library(access));
    try { await l.connect(); }
    catch (e) { e.identity = who; throw e; }
    reached = true; away = '';
    lib = l;
    ident = who || await T.identity(l);
    caps = await T.probe(l);
    await readUnit();
    connecting = false;
    unsay('lib');
    connectedLine();
  } catch (e) {
    if (l) await l.disconnect().catch(() => {});
    lib = null; unit = null; caps = null; connecting = false;
    if (e && e.quiet) {
      /* Back on USB but not answering yet, as while it starts up. */
      if (++comeTries < 3) comeBack = setTimeout(cameBack, SETTLE);
      if (comeTries < 3) deviceLine(GONE, GONE_NOTE, 'bad');
      else { away = ''; deviceLine('Couldn\'t connect', 'The FM-1 is back on USB but doesn\'t answer. Switch it off and on, then press Connect FM-1.', 'bad'); }
      return;
    }
    unsay('lib');
    comeTries = 0;
    if (e && UPDATE_MODE.test(e.identity || '')) {
      away = 'update';
      deviceLine('FM-1 in update mode', 'This FM-1 is in update mode: finish the write in <a href="Frank%20%C3%97%20FM-1.html">Frank × FM-1</a>.', 'bad', true);
    } else if (e && e.identity === STOCK) {
      away = 'stock';
      deviceLine('M-VAVE\'s stock firmware', 'This FM-1 reports FM-1_015, M-VAVE\'s stock firmware V15. It has no project library, so it can\'t take kits over USB. <a href="Frank%20%C3%97%20FM-1.html">Frank × FM-1</a> has the steps to install the firmware that can.', 'bad', true);
    } else if (e && e.identity === V16) {
      away = 'stock';
      deviceLine('M-VAVE\'s stock firmware', 'This FM-1 reports FM-1_016, M-VAVE\'s stock firmware V16. It can\'t take kits from here, and Frank × FM-1, which can, hasn\'t been tried with V16. Read V15 and V16 in step 3 of <a href="Frank%20%C3%97%20FM-1.html">Frank × FM-1</a> before you change anything.', 'bad', true);
    } else { away = ''; deviceLine('Couldn\'t connect', explain(e), 'bad'); }
  } finally { busy = false; connecting = false; busyNote(null); renderButtons(); }
}

/* A transfer's progress fills its own button in KB's red, as the mockups have it. */
function progress(v) {
  const b = progressOn && $(progressOn);
  if (!b) return;
  b.classList.add('reading');
  b.style.setProperty('--p', (Math.max(0, Math.min(1, v)) * 100).toFixed(1) + '%');
  b.querySelector('span').textContent = (progressOn === 'write' ? 'Writing' : 'Reading') + ' · ' + Math.floor(Math.max(0, Math.min(1, v)) * 100) + '%';
}
function progressEnd() {
  for (const id of ['write', 'backupKit', 'addHeld']) { const b = $(id); b.classList.remove('reading'); b.style.removeProperty('--p'); }
  progressOn = null;
}
function dropConfirm() { const c = $('confirm'); c.hidden = true; c.innerHTML = ''; pendingWrite = null; }
/* Cancel puts the focus back on Write, where the question came from. */
function closeConfirm(back) { dropConfirm(); renderButtons(); if (back && !$('write').disabled) $('write').focus({preventScroll: true}); }
/* What a write question was asked about: the link, the firmware's identity and what it can hold, and
   the bank as last read. The write goes only if a fresh read still finds all of it. */
const unitNow = () => JSON.stringify({ident, several: !!caps && caps.several, most: caps ? caps.most : 0,
  state: unit ? unit.state : -1, crcs: unit && unit.kits ? unit.kits.map(k => k.crc) : []});

async function backupKits() {
  if (busy || !linkUp() || installing()) return;
  closeConfirm();
  if (!claim('reading')) return;
  busy = true; abort = new AbortController(); progressOn = 'backupKit'; renderButtons();
  say('Reading the FM-1\'s kits...', true, 'lib');
  try {
    const data = await withLink(() => caps && caps.several ? T.readBank(lib, progress, abort.signal) : lib.samplesRead(progress, abort.signal));
    const parsed = L.read(data);
    /* Named as Frank × FM-1 names the same file (the commissioning critic, 2026-11-09). */
    lastBackup = {data, name: 'FM-1 kits backup ' + stamp() + '.fm1s'};
    const r = await deliver(lastBackup.name, octets(data), false);
    if (r) {
      lastBackup.inFile = true; file(parsed.kits.map(k => k.crc));
      backedUp = true; sayFresh(handedOver(r) + ' It holds ' + plural(parsed.kits.length, 'kit') + '.', false, 'lib');
      if (r.how === 'download' && hasDialog()) say('Save backup again puts a copy where you choose.', true, 'lib');
    } else sayFresh('The backup was read but not saved. Press Save backup again.', false, 'lib');
  } catch (e) {
    sayFresh(abort && abort.signal.aborted ? 'Backup canceled. The FM-1 wasn\'t changed.' : 'Backup stopped: ' + (lostLink(e) ? 'USB came loose.' : explain(e)) + ' The FM-1 wasn\'t changed.', false, 'lib');
  } finally { busy = false; abort = null; progressEnd(); busyNote(null); renderButtons(); }
}

/* The FM-1's kits as a starting point (the commissioning critic, 2026-11-09): its bank read as Back up reads
   it, and its kits added to Your kits and put first on the FM-1 list in the FM-1's order, with the list's
   other kits after them, so one kit goes on beside what's there in one step rather than Back up, Open
   backup here, then Add. A kit already in the library is found by its CRC, not added twice, and takes the
   FM-1's screen name. Kits read this way are in no file: they count as kept while the FM-1 holds them and
   the list still does (kept), and Library's Undo takes the step back. */
async function addHeld() {
  if (busy || !linkUp() || !unit || unit.state !== 2 || installing()) return;
  closeConfirm();
  if (!claim('reading')) return;
  busy = true; abort = new AbortController(); progressOn = 'addHeld'; renderButtons();
  say('Reading the FM-1\'s kits...', true, 'lib');
  try {
    const data = await withLink(() => caps && caps.several ? T.readBank(lib, progress, abort.signal) : lib.samplesRead(progress, abort.signal));
    const parsed = L.read(data), kits = library.kits.slice(), mine = [];
    let added = 0;
    parsed.kits.forEach((k, i) => {
      const at = kits.findIndex(x => x.crc === k.crc);
      let e;
      if (at < 0) {
        const name = k.name || (parsed.kits.length === 1 ? 'FM-1 kit' : 'FM-1 kit ' + (i + 1));
        e = newEntry(k.bank, name, k.name || defaultScreen(name, kits.length + 1), 'From the FM-1');
        kits.push(e); added++;
      } else { e = k.name ? {...kits[at], screen: k.name} : kits[at]; kits[at] = e; }
      if (!mine.includes(e.id)) mine.push(e.id);
    });
    const list = mine.concat(library.list.filter(id => !mine.includes(id))), off = Math.max(0, list.length - L.KITS);
    libRemember();
    library = {kits, list: list.slice(0, L.KITS)}; arranged = false;
    /* In words that read right for one kit and for several (the critic's second pass, 2026-11-09). */
    const one = mine.length === 1, rest = library.list.length - mine.length;
    sayFresh((one ? 'The FM-1\'s kit is first on the FM-1 list' : 'The FM-1\'s ' + mine.length + ' kits are first on the FM-1 list, in its order') +
      (rest ? ', with ' + (rest === 1 ? 'the list\'s other kit' : 'the list\'s other ' + rest + ' kits') + ' after ' + (one ? 'it' : 'them') : '') + '.', false, 'lib');
    /* The FM-1 can hold one kit twice; the list holds each kit once, so a write leaves one copy (the question
       names the copy that goes). */
    const copies = parsed.kits.length - mine.length;
    if (copies) say(copies === 1 ? 'One kit on the FM-1 is a second copy of another, and the list holds each kit once.' : copies + ' kits on the FM-1 are copies of others, and the list holds each kit once.', true, 'lib');
    if (added < mine.length) say(plural(mine.length - added, 'kit') + ' already in the library ' + (mine.length - added === 1 ? 'was' : 'were') + ' found, not added twice.', true, 'lib');
    if (off) say(plural(off, 'kit') + ' went off the end of the list, which holds 16, and stay' + (off === 1 ? 's' : '') + ' in the library.', true, 'lib');
    if (!listFits()) say('The list is ' + L.over(listBytes()) + ' over now; take a kit off it.', true, 'lib');
  } catch (e) {
    sayFresh(abort && abort.signal.aborted ? 'Stopped. Nothing was added, and the FM-1 wasn\'t changed.' : 'Couldn\'t read the FM-1\'s kits: ' + (lostLink(e) ? 'USB came loose.' : explain(e)) + ' The FM-1 wasn\'t changed.', false, 'lib');
  } finally { busy = false; abort = null; progressEnd(); busyNote(null); render(); }
}

/* The bank is made when the write is asked for, so what's written is what the question names, whatever
   is edited before the click. The question names the FM-1's kits it erases, those not on the list by
   their CRC, and asks for a backup only when the FM-1 holds a kit to back up (the commissioning critic,
   2026-11-09). It takes the focus on its Cancel, as Frank × FM-1's questions do, and is announced as an
   alert dialog. */
function askWrite() {
  if (busy || working || !linkUp() || installing()) return;
  const entries = listEntries(), several = caps.several;
  if (!entries.length) return;
  let data;
  try { data = several ? L.pack(entries.map(e => ({bank: e.bank, name: e.screen}))) : entries[0].bank; } catch (e) { return say(tr(e), false, 'lib'); }
  const going = several ? entries : [entries[0]];
  pendingWrite = {data, several, ids: going.map(e => e.id), screens: going.map(e => e.screen), list: library.list, link: lib, about: unitNow()};
  renderButtons();
  const c = $('confirm'), names = going.map(e => esc(e.screen || e.name)).join(', ');
  const holds = !!unit && unit.state === 2 && !!unit.kits && unit.kits.length > 0, nag = holds && !backedUp;
  const crcs = going.map(e => e.crc), n = holds ? unit.kits.length : 0;
  /* Copies count: an FM-1 holding one kit twice keeps as many as the list holds, and the rest are named as
     erased (the critic's second pass, 2026-11-09). */
  const keeps = {}, kept = new Set();
  for (const c of crcs) keeps[c] = (keeps[c] || 0) + 1;
  /* A copy that keeps its name on the list is the one kept, so the Erases line names the name that goes (the
     critic's fourth pass: writing TWO over ONE and TWO had said "Erases TWO"). */
  if (holds) going.forEach(e => {
    const i = unit.kits.findIndex((k, j) => !kept.has(j) && k.crc === e.crc && k.name === (e.screen || e.name));
    if (i >= 0) { kept.add(i); keeps[e.crc]--; }
  });
  const gone = holds ? unit.kits.map((k, i) => kept.has(i) ? null : keeps[k.crc] > 0 ? (keeps[k.crc]--, null) : k.name || (n === 1 ? 'the kit it holds now' : 'kit ' + (i + 1))).filter(Boolean) : [];
  c.innerHTML = '<h3 id="cTitle">' + (several ? 'Write ' + plural(going.length, 'kit') + ' to the FM-1?' : 'Write ' + esc(entries[0].name) + ' to the FM-1?') + '</h3>' +
    '<div id="cText"><p>' + (several ? names + '. It replaces every kit on the FM-1, in every project that uses them,' : 'This firmware holds one kit, so the rest of the list stays here. It replaces the FM-1\'s kit, in every project that uses it,') +
    ' and stops playback while it writes. The projects themselves stay.</p>' +
    (gone.length || nag ? '<p class="gone">' + (gone.length ? '<b>Erases ' + gone.map(esc).join(', ') + '.</b>' : '') + (nag ? (gone.length ? ' ' : '') + 'You haven\'t backed up what the FM-1 holds now.' : '') + '</p>' : '') +
    '</div><div class="btns">' +
    (nag ? '<button class="btn line" type="button" id="cBackup"><span>Back up first</span></button>' : '') +
    '<button class="btn" type="button" id="cWrite"><span>Write</span><i aria-hidden="true">&#x2192;</i></button><button class="btn line" type="button" id="cNo"><span>Cancel</span></button></div>';
  c.hidden = false;
  c.scrollIntoView({block: 'nearest', behavior: matchMedia('(prefers-reduced-motion: reduce)').matches ? 'auto' : 'smooth'});
  $('cNo').focus({preventScroll: true});
  $('cNo').onclick = () => closeConfirm(true);
  if ($('cBackup')) $('cBackup').onclick = async () => { await backupKits(); if (backedUp) askWrite(); };
  $('cWrite').onclick = () => { const job = pendingWrite; closeConfirm(); toCaption('lib'); writeKits(job); };
}
async function writeKits(job) {
  if (!job || busy || !linkUp() || installing() || !claim('writing')) return;
  busy = true; renderButtons();
  try { await writeUnderNote(job); } finally { busyNote(null); renderButtons(); }
}
async function writeUnderNote(job) {
  /* The question answers for the FM-1 it was asked about and nothing else: the same link, and a fresh
     read of the bank that still finds what the question saw. */
  let same = job.link === lib;
  if (same) {
    try { await withLink(readUnit); same = unitNow() === job.about; } catch (_) { same = false; }
  }
  if (!same) {
    sayFresh(!linkUp() ? 'Nothing was written: USB came loose first. Connect again, then write.' : 'Nothing was written: the FM-1 isn\'t the one the question was about, or its kits changed since. Check Already on the FM-1, then write again.', false, 'lib');
    busy = false; renderButtons(); renderLibrary();
    return;
  }
  progressOn = 'write';
  say('Writing ' + plural(job.ids.length, 'kit') + '. Keep USB and power connected until it\'s done.', true, 'lib');
  /* From here what the FM-1 held is going, and any backup is of what it held before. Its kits count
     as kept again only once a read of its bank says it holds them. */
  held = {crcs: [], names: null};
  let ok = false, stage = 'before', stopped = '';
  try {
    let retries = 0;
    if (job.several) retries = (await withLink(() => T.writeBank(lib, job.data, progress))).busy;
    else { stage = 'begin'; await withLink(() => lib.samplesWrite(job.data, progress)); }
    ok = true;
    sayFresh(plural(job.ids.length, 'kit') + ' written and checked: the read-back matches.' + (retries ? ' The FM-1\'s flash was busy at the end, so finish went ' + plural(retries + 1, 'time') + '.' : ''), false, 'lib');
    /* A write that worked leads on to playing the kits (the commissioning critic, 2026-11-09). */
    say('If the FM-1 still plays the 808, press EDIT on it and turn PRESETS left to your kit.', true, 'lib');
    say('Next: <a href="Frank%20%C3%97%20FM-1.html#play">Play, step 05 of Frank × FM-1</a>, shows every move on the FM-1.', true, 'lib', true);
    deviceLine('FM-1 connected', plural(job.ids.length, 'kit') + ' written and checked.', 'on');
  } catch (e) {
    if (e && e.stage) stage = e.stage;
    stopped = 'Write stopped: ' + transferError(e);
  } finally {
    if (ok || stage !== 'before') backedUp = false;
    /* The kit list is read again while still busy, so nothing else starts a transfer in between. */
    if (linkUp()) await withLink(readUnit).catch(() => {});
    busy = false; progressEnd();
    if (!ok) {
      /* begin erases the bank's commit word before the first byte (app/samples.c), so a write that
         stopped after it leaves no kit until a commit; before it, nothing changed; after the commit,
         the new bank is in even though its check failed. With USB still up, the FM-1's own state says
         which. M-VAVE's one-kit writer doesn't say how far it got, so it counts as begun. The reason and
         what the FM-1 holds now are said together, as one caption. */
      sayFresh(stopped, false, 'lib');
      if (stage === 'before') say('The FM-1 wasn\'t changed.', true, 'lib');
      else if (!linkUp()) say(stage === 'committed' ? 'The new kits were in before USB came loose. Connect again to check them under Already on the FM-1.'
        : 'The FM-1 has no kit until a write finishes, unless the write hadn\'t begun. Plug it back in and connect: Already on the FM-1 shows what it holds.', true, 'lib');
      else if (unit && unit.state === 2) say('The FM-1 reads a whole bank: Already on the FM-1 shows which. Write again to be sure it\'s this list.', true, 'lib');
      else say('The FM-1 has no kit to play until a write finishes. Write again.', true, 'lib');
    }
    renderButtons(); renderLibrary();
  }
}

/* ---------------------------------------------------------------- wiring */
/* Files dropped anywhere else on the page go in as they would on the add box, or, in the library, as
   they would on the kit list. A slot dragged off the slots is left alone. */
window.addEventListener('dragover', e => e.preventDefault());
/* Enter held down presses a button once. The focus can move to another button while it's down. */
window.addEventListener('keydown', e => { if (e.repeat && e.key === 'Enter' && e.target.closest && e.target.closest('button, a')) e.preventDefault(); }, true);
window.addEventListener('drop', e => {
  e.preventDefault();
  if (e.target && e.target.closest && e.target.closest('#slots, #detail, #addBox, #klist')) return;    // their own handlers have it
  if (!e.dataTransfer || ![...(e.dataTransfer.types || [])].includes('Files')) return;
  if (view === 'lib') { const take = dropped(e.dataTransfer); take().then(openKitFiles).catch(err => say(tr(err))); }
  else onDrop(e.dataTransfer, null);
});
/* Leaving mid-transfer can leave the FM-1's bank half written, and the page keeps no audio: a kit is
   lost on leaving unless it's in a file or on the FM-1. */
const unsaved = () => busy || editorUnsaved() || library.kits.some(e => !kept(e)) || (library.list.length > 0 && !listKept());
window.addEventListener('beforeunload', e => { if (unsaved()) { e.preventDefault(); e.returnValue = ''; } });
if (IS_IOS) { $('pickAny').removeAttribute('accept'); $('pickBank').removeAttribute('accept'); }  // iOS grays out extensions it can't map to a type
$('tabKit').onclick = () => showView('kit');
$('tabLib').onclick = () => { showView('lib'); renderLibrary(); };
for (const tab of [$('tabKit'), $('tabLib')]) tab.onkeydown = e => { if (e.key === 'ArrowRight' || e.key === 'ArrowLeft') { const v = view === 'kit' ? 'lib' : 'kit'; showView(v); $(v === 'kit' ? 'tabKit' : 'tabLib').focus(); } };
$('next').onclick = () => { showView('lib'); renderLibrary(); $('tabLib').focus(); };
let nameArmed = true;     // typing a name is one undo step
$('kitName').onfocus = () => { nameArmed = true; };
$('kitName').oninput = e => { if (nameArmed) { remember(); nameArmed = false; $('undo').disabled = working; } kit = {...kit, name: e.target.value}; dirty = true; };
$('addBox').onclick = () => { if (working) return say('Still reading the last samples.', true); $('pickAny').click(); };
$('addBox').ondragover = e => { e.preventDefault(); $('addBox').classList.add('over'); };
$('addBox').ondragleave = () => $('addBox').classList.remove('over');
$('addBox').ondrop = e => { e.preventDefault(); $('addBox').classList.remove('over'); onDrop(e.dataTransfer, null); };
$('pickAny').onchange = e => { const f = [...e.target.files]; e.target.value = ''; onPick(f, null); };
$('pickWav').onchange = e => { const f = [...e.target.files]; e.target.value = ''; onPick(f, pickFor); };
$('undo').onclick = () => { const h = undoStack.pop(); if (!h) return; stopAll(); unsayEditor(); kit = h; dirty = h.clean == null; say('Undone.', true, 'kit'); render(); if ($('undo').disabled) $('addBox').focus({preventScroll: true}); };
$('preview').onclick = () => previewWith('kit', kitPcms, kit.name || 'the kit').catch(e => say(tr(e)));
$('addLib').onclick = addFromEditor;
$('save').onclick = () => saveKit().catch(e => say(tr(e)));
for (const id of ['grooveKit', 'grooveLib']) $(id).onchange = e => { grooveAt = Number(e.target.value); grooveOptions(); stopAll(); };

$('libUndo').onclick = () => {
  const h = libUndo.pop();
  if (!h) return;
  stopAll();
  library = h.library; arranged = h.arranged;
  unsay('kit');     // what Build a kit last said about the library may be undone now
  /* Undoing Save kit to library takes the kit out of the library and puts it back in the editor, unsaved
     as it was, so it isn't left only in the editor's undo. */
  if (h.editor) {
    const left = editorOnly(), sure = filed.has(h.editor.crc);      // put in a file since
    remember();
    kit = sure ? {...h.editor.kit, src: h.editor.crc} : {...h.editor.kit}; dirty = h.editor.dirty && !sure; selected = 0;
    say('Undone: ' + (kit.name || 'the kit') + ' is back in the editor' + (linked() ? ', and the library has it as it was before.' : ' and out of the library.'), false, 'lib');
    if (left) say('The kit that was in the editor isn\'t saved anywhere. Undo under Build a kit brings it back.', true, 'lib');
  } else say('Undone.', true, 'lib');
  render();
  if ($('libUndo').disabled) $('libOpen').focus({preventScroll: true});
};
$('libOpen').onclick = () => $('pickBank').click();
$('pickBank').onchange = e => { const f = [...e.target.files]; e.target.value = ''; openKitFiles(f.map(x => fileEntry(x))).catch(err => say(tr(err))); };
$('klist').ondragover = e => { e.preventDefault(); $('klist').classList.add('over'); };
$('klist').ondragleave = () => $('klist').classList.remove('over');
$('klist').ondrop = e => { e.preventDefault(); $('klist').classList.remove('over'); const take = dropped(e.dataTransfer); take().then(openKitFiles).catch(err => say(tr(err))); };
$('klist').onclick = e => {
  const b = e.target.closest('button');
  if (!b) return;
  if (b.dataset.play) { const en = entryOf(Number(b.dataset.play)); if (en) previewWith(en.id, () => entryPcms(en), en.name).catch(err => say(tr(err))); }
  else if (b.dataset.add) addToList(Number(b.dataset.add));
  else if (b.dataset.edit) editEntry(Number(b.dataset.edit));
  else if (b.dataset.del) {
    /* The focus goes to the kit that takes its place, or to the caption. */
    const at = [...$('klist').querySelectorAll('[data-del]')].indexOf(b);
    removeEntry(Number(b.dataset.del));
    const left = $('klist').querySelectorAll('[data-del]');
    (left[Math.min(at, left.length - 1)] || $('lCap')).focus({preventScroll: true});
  }
};
const setHover = e => { const row = e.target.closest('.kr'), id = row && row.dataset.id ? Number(row.dataset.id) : null; if (id !== hoverId) { hoverId = id; renderLibMeter(); } };
$('klist').addEventListener('mouseover', setHover);
$('klist').addEventListener('focusin', setHover);
$('klist').addEventListener('mouseleave', () => { hoverId = null; renderLibMeter(); });
$('onlist').onclick = e => {
  const b = e.target.closest('button');
  if (!b) return;
  const at = n => { const el = $('onlist').querySelector(n); if (!el || el.disabled) return false; el.focus(); return true; };
  if (b.dataset.up) { const n = Number(b.dataset.up); moveOnList(n, -1); at('[data-up="' + (n - 1) + '"]') || at('[data-down="' + (n - 1) + '"]'); }
  else if (b.dataset.down) { const n = Number(b.dataset.down); moveOnList(n, 1); at('[data-down="' + (n + 1) + '"]') || at('[data-up="' + (n + 1) + '"]'); }
  else if (b.dataset.off) {
    const n = Number(b.dataset.off);
    offList(n);
    const left = $('onlist').querySelectorAll('[data-off]');
    (left[Math.min(n, left.length - 1)] || $('lCap')).focus({preventScroll: true});
  }
};
let nameField = null;
$('onlist').addEventListener('focusout', () => { nameField = null; });
/* A screen name as typed: capitals, only what the FM-1's face draws, 10 at most. */
$('onlist').oninput = e => {
  const f = e.target.closest('[data-name]');
  if (!f) return;
  const v = L.plain(f.value).toUpperCase().replace(/[^\x20-\x5f]/g, '').slice(0, L.NAME_CHARS);
  if (v !== f.value) { const at = f.selectionStart; f.value = v; f.setSelectionRange(Math.min(at, v.length), Math.min(at, v.length)); }
  if (f !== nameField) { nameField = f; libRemember(); $('libUndo').disabled = false; }     // one undo step a field, until it loses focus
  setEntry(Number(f.dataset.name), {screen: v});
  arranged = false;
  renderDevice();
  renderCaptions();
};
$('onClear').onclick = () => { if (!library.list.length) return; libRemember(); library = {...library, list: []}; arranged = false; say('The FM-1 list is clear. The kits stay in the library; Undo puts them back.'); render(); toCaption('lib'); };
$('write').onclick = askWrite;
$('saveLib').onclick = () => saveLibrary().catch(e => say(tr(e)));
$('connect').onclick = () => connect(false);
$('backupKit').onclick = backupKits;
$('addHeld').onclick = addHeld;
$('saveBackup').onclick = async () => { const r = lastBackup && await deliver(lastBackup.name, octets(lastBackup.data)); if (r) { backedUp = true; lastBackup.inFile = true; file(L.read(lastBackup.data).kits.map(k => k.crc)); say(handedOver(r), false, 'lib'); } };
$('openBackup').onclick = () => {
  if (!lastBackup) return;
  const parsed = L.read(lastBackup.data);
  if (parsed.indexed) restoreLibrary(parsed, 'the FM-1 backup', !!lastBackup.inFile); else addKitFile(parsed.kits[0].bank, lastBackup.name, !!lastBackup.inFile);
};
$('cancel').onclick = () => { if (abort) abort.abort(); };
/* The rows beside On the FM-1 follow what the boxes hold, which the window's width and the fonts change. */
window.addEventListener('resize', () => { if (!$('viewLib').hidden) layoutOnFm(); tabsInView(); });
document.querySelector('.top .steps').addEventListener('scroll', tabsFade, {passive: true});
if (WIDE.addEventListener) WIDE.addEventListener('change', layoutOnFm);
if (document.fonts && document.fonts.ready) document.fonts.ready.then(layoutOnFm);
/* The build's license texts sit inside the footer's own Licenses and notices, under a name of their own. */
for (const s of document.querySelectorAll('.legal details > summary')) s.textContent = 'Full license texts';

if (!MIDI_OK) $('top').classList.add('nomidi');
grooveOptions();
showView('kit');
if (MIDI_OK) deviceLine('FM-1 not connected', HOW);
else deviceLine('This browser can\'t talk to the FM-1', 'Build kits and save the library here, then write it from Chrome on a Mac or PC.');
if (MIDI_OK) installChanged();
render();
