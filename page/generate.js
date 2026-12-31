/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Frank x FM-1's page script: the steps, and the FM-1. What it runs, backing it up, installing
 * Frank, the way back to M-VAVE's stock V15, and Play's step-through of every move on the unit.
 *
 * Every transfer is M-VAVE's own code from sdk/, inlined unchanged and hash-checked by page/build.py:
 * FM1Web.Updater installs, exactly as M-VAVE's firmware page drives it (sdk/Update.html.in): a normal
 * connect, force only over stock V15, then install(). FM1Web.Library reads the kits and the project,
 * and FM1Samples checks what comes back. FM1Web.prepare checks the embedded firmware before the FM-1
 * is ever asked anything. One job runs at a time (busy). */
'use strict';
const $ = id => document.getElementById(id);
const esc = s => String(s).replace(/[&<>"']/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]));
/* M-VAVE's messages are Chinese at the source; FM1I18n (sdk/I18n.js) gives their own English. */
const tr = e => { const m = String(e && e.message || e); return globalThis.FM1I18n ? FM1I18n.t(m) : m; };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const le32 = (p, at) => (p[at] | p[at + 1] << 8 | p[at + 2] << 16 | p[at + 3] << 24) >>> 0;
const STOCK = 'FM-1_015';
const V16 = 'FM-1_016';     // M-VAVE's newer stock firmware (2026-10-21), which lays the chip out its own way
const NAME = 'Frank × FM-1';

/* ---------------------------------------------------------------- the steps
   One step shows at a time, each opened by its tab, by Next in the rail or by The way back at the foot.
   Four steps have a tick, which lights Next in the app's color and counts in the cell after the tabs.
   The ticks live in this browser only (a builder's call). */
const PANELS = {start: 'p-start', backup: 'p-backup', install: 'p-install', kit: 'p-kit', play: 'p-play', back: 'p-back'};
const ORDER = ['start', 'backup', 'install', 'kit', 'play'];
const TICKED = ['start', 'backup', 'install', 'kit'];
const TAB = {start: 'Welcome', backup: 'Back up', install: 'Install', kit: 'Your kits', play: 'Play'};
let done = {}, current = null;
/* The step ticks belong to one firmware build (2026-11-08): opened for a new release, the page starts on
   Welcome with every box clear, Back up included, since a firmware change is when backing up matters. Every page
   before kept them under one name, fm1page-done, which carried them from release to release; it's let go. */
const TICKS = 'fm1page-done-' + ((typeof FM1_FIRMWARE !== 'undefined' && FM1_FIRMWARE && FM1_FIRMWARE.package && FM1_FIRMWARE.package.build_id) || 'none');
try { localStorage.removeItem('fm1page-done'); done = JSON.parse(localStorage.getItem(TICKS) || '{}') || {}; } catch (_) { done = {}; }
function tick(step, value) {
  done[step] = value;
  try { localStorage.setItem(TICKS, JSON.stringify(done)); } catch (_) {}
  renderRail();
}
function renderRail() {
  document.querySelectorAll('[data-go]').forEach(b => {
    const k = b.dataset.go;
    if (k === current) b.setAttribute('aria-current', 'step'); else b.removeAttribute('aria-current');
    if (!b.classList.contains('step')) return;
    b.classList.toggle('done', !!done[k]);
    let sq = b.querySelector('.sq');
    if (done[k] && !sq) { sq = document.createElement('span'); sq.className = 'sq g'; sq.setAttribute('role', 'img'); sq.setAttribute('aria-label', 'done'); b.append(sq); }
    if (!done[k] && sq) sq.remove();
  });
  document.querySelectorAll('[data-done]').forEach(i => { i.checked = !!done[i.dataset.done]; });
  $('count').textContent = TICKED.filter(k => done[k]).length + '/' + TICKED.length;
  /* Next names the step after this one, and lights once this step's tick is checked; Play and The way back
     have none, so the cell is hatched. It ticks nothing itself. */
  const at = ORDER.indexOf(current), after = at >= 0 && at < ORDER.length - 1 ? ORDER[at + 1] : null, next = $('next');
  $('nx').classList.toggle('none', !after);
  next.disabled = !after;
  next.dataset.next = after || '';
  if (after) next.firstChild.textContent = 'Next: ' + TAB[after];
  next.classList.toggle('acc', !!after && !!done[current]);
  tabInView();
}
/* On a phone the tabs scroll sideways (generate.html, under 901 px): the current one is scrolled into view,
   clear of the fade, and the row fades at its right edge (.more) while there are tabs past it (punch list 12,
   2026-11-09). On a wider screen the row has no box of its own, so nothing scrolls. */
const tabs = document.querySelector('.top .steps');
const tabsMore = () => tabs.classList.toggle('more', tabs.scrollLeft + tabs.clientWidth < tabs.scrollWidth - 1);
function tabInView() {
  const at = tabs.querySelector('.step[aria-current]');
  if (at && tabs.scrollWidth > tabs.clientWidth) {
    const row = tabs.getBoundingClientRect(), tab = at.getBoundingClientRect(), fade = 32;
    if (tab.left < row.left) tabs.scrollLeft -= row.left - tab.left;
    else if (tab.right > row.right - fade) tabs.scrollLeft += tab.right - (row.right - fade);
  }
  tabsMore();
}
tabs.addEventListener('scroll', tabsMore, {passive: true});
window.addEventListener('resize', tabInView);
function go(step) {
  if (!PANELS[step]) step = 'start';
  const was = current;
  current = step;
  Object.entries(PANELS).forEach(([k, id]) => { $(id).hidden = k !== step; });
  renderRail();
  try { history.replaceState(null, '', '#' + step); } catch (_) {}
  if (step === 'play') playStart(); else if (was === 'play') playStop();
}
/* Next and The way back open their step from its top, with the focus on its headline for a keyboard. */
function show(step) {
  go(step);
  const panel = $(PANELS[step]), h = panel.querySelector('h1'), top = panel.getBoundingClientRect().top;
  if (top < 0 || top > innerHeight * .6) window.scrollTo(0, 0);
  h.tabIndex = -1;
  h.focus({preventScroll: true});
}
document.querySelectorAll('.step[data-go]').forEach(b => b.onclick = () => go(b.dataset.go));
document.querySelectorAll('.cta [data-go]').forEach(b => b.onclick = () => show(b.dataset.go));
$('next').onclick = () => { if ($('next').dataset.next) show($('next').dataset.next); };
window.addEventListener('hashchange', () => { const h = location.hash.slice(1); if (PANELS[h] && h !== current) go(h); });
document.querySelectorAll('[data-done]').forEach(i => i.onchange = () => tick(i.dataset.done, i.checked));
/* build.py's notices come as a roll-up of their own; inside the footer's, they open with it. */
document.querySelectorAll('.legal details').forEach(d => { d.open = true; });

/* ---------------------------------------------------------------- what can go wrong
   Every message M-VAVE's code on this page can raise, with what it means and what to do next, in the
   order the code meets them. page/test/generate.py holds this table to sdk/WebUpdate.js and sdk/Samples.js:
   a message they can raise here with no entry fails the test. A key ending in a colon or a space is a
   prefix, since M-VAVE adds a name or number after it. */
/* A write cut short: in its first part the FM-1 is still in its own firmware, in its second in update
   mode, and the page shows which once it connects. failed() puts in the step's own button. */
const RESUME = 'page:resume';
const RESUME_GENERATE = 'Keep this page open, plug the FM-1 back in if it came loose, and press Connect FM-1. If it says it\'s in update mode, Install Frank finishes the write. If not, install again.';
const RESUME_V15 = 'Keep this page open, plug the FM-1 back in if it came loose, and press Connect FM-1. If it says it\'s in update mode, Restore original V15 finishes the write. If not, restore again.';
const COPY = 'Nothing was sent to the FM-1. Download this page again. If it still fails, the copy you have isn\'t a whole Frank × FM-1 page.';
const AGAIN = 'Connect again and retry. Nothing on the FM-1 changed.';
const ADVICE = [
  ['page:no-midi', 'This browser can\'t talk to the FM-1.', 'Installing and backing up need Chrome on a Mac or PC.'],
  ['page:no-sysex', 'Chrome didn\'t allow the SysEx messages the FM-1 needs.', 'Allow MIDI for this page (the icon in the address bar), then connect again.'],
  ['page:denied', 'Chrome needs permission to talk to the FM-1.', 'Allow MIDI for this page (the icon in the address bar), then connect again.'],
  ['page:slow', 'Connecting took too long.', 'Check the USB cable, close other apps that use MIDI and unplug other MIDI devices, then connect again.'],
  ['page:insecure', 'This page has to be opened from an https:// address, or as a file on this computer, so Chrome can check its firmware.', 'Open it that way and try again.'],
  ['page:no-firmware', 'This page carries no firmware.', COPY],
  ['page:changed', 'The FM-1 reports something different from when it connected.', 'What it runs now is shown above. Check it, then try again.'],
  ['page:assemble', 'KB × FM-1 kept reading or writing the FM-1 for a minute, so nothing was written.', 'Let it finish there, then try again.'],
  ['打开 MIDI 端口超时；请关闭其他 MIDI 软件或网页后重试。', 'Chrome couldn\'t open the FM-1\'s MIDI port in time.', 'Close other apps and browser tabs that use MIDI, M-VAVE\'s pages and KB × FM-1 included, then connect again.'],
  ['关闭 MIDI 端口超时；请重新插拔 USB 后连接。', 'Chrome couldn\'t close the FM-1\'s MIDI port.', 'Unplug the FM-1\'s USB cable, plug it back in, then connect again.'],
  ['MIDI 端口过多，请断开不相关设备后重试', 'Too many MIDI ports are connected for the page to find the FM-1 among them.', 'Unplug other MIDI devices, then connect again.'],
  ['检测到多台可能的升级设备，无法确认目标', 'More than one device answered, so the page can\'t tell which one is the FM-1.', 'Leave one FM-1 plugged in and nothing else that speaks MIDI, then connect again.'],
  ['浏览器未发现完整的 MIDI 输入和输出。请连接开机的 FM1 USB-MIDI 接口，再重新连接。', 'Chrome doesn\'t see the FM-1.', 'Plug it in with a USB cable that carries data (some only charge), switch it on, then connect again.'],
  ['已发现 MIDI 端口，但无法匹配 FM1 输入和输出。请查看连接详情，只保留目标 FM1 后重试。', 'Chrome sees MIDI ports, but none it can pair up as an FM-1.', 'Unplug other MIDI devices so only the FM-1 is left, then connect again.'],
  ['已找到 MIDI 端口，但设备未回复型号。请关闭其他 MIDI 软件和更新网页，重新开机并插拔 USB 后重试；强制烧录也需要设备先响应。', 'The FM-1\'s port is there, but the FM-1 didn\'t answer.', 'Close other MIDI apps and update pages, switch the FM-1 off and on, unplug and replug USB, then connect again.'],
  ['设备身份响应无效', 'The FM-1\'s reply about its firmware didn\'t make sense.', 'Switch it off and on, replug USB and connect again. If it keeps happening, its firmware doesn\'t speak M-VAVE\'s update protocol and this page can\'t update it.'],
  ['设备升级协议不匹配', 'This FM-1\'s firmware answers in an update protocol other than M-VAVE\'s.', 'This page can\'t update it. Return it to stock V15 with the tool its firmware came with.'],
  ['设备使用未知的升级程序', 'This FM-1\'s firmware reports an updater this page doesn\'t know.', 'This page can\'t update it. Return it to stock V15 with the tool its firmware came with.'],
  ['设备正在处理另一次升级', 'The FM-1 says it\'s busy with another update.', 'Close other update pages, switch the FM-1 off and on, then connect again.'],
  ['设备未响应；当前固件可能尚未支持网页更新', 'The FM-1 didn\'t answer in time.', 'Switch it off and on, replug USB, then connect again.'],
  ['USB 连接已断开', 'The USB connection dropped.', 'Plug the FM-1 back in and connect again.'],
  ['设备响应过多，已停止升级', 'The FM-1 sent more replies than expected, so the page stopped.', 'Let any other page or app that talks to the FM-1 finish, KB × FM-1 included, then try again.'],
  ['正在更新', 'An update is already running on this page.', 'Wait for it to finish.'],
  ['协议数据过长', 'The page built a message too long for the FM-1.', 'Nothing was sent. Reload the page and try again.'],
  ['文件协议参数无效', 'The page built a message the FM-1 can\'t take.', 'Nothing was sent. Reload the page and try again.'],
  ...['固件包长度无效', '固件身份无效', '固件包头校验失败', '芯片型号或包目录无效', '固件目录校验失败', '固件条目越界', '固件存储长度无效',
    '固件条目重叠', '固件内容校验失败：', '固件主镜像或升级程序格式不兼容', 'Flash 镜像无效', '升级程序缺失或无效', '原厂音色数据无效',
    '网页固件信息无效', '原厂固件校验失败', '固件配置无效', '网页内的固件 SHA-256 校验失败', '固件与升级程序不匹配']
    .map(k => [k, 'This page\'s copy of the firmware failed its own check.', COPY]),
  ['请先连接设备', 'The FM-1 isn\'t connected.', 'Connect it, then try again.'],
  ['强制烧录尚未确认', 'The page lost track of the first-install mode.', 'Connect again, then press Install Frank.'],
  ['请重新连接设备', 'The connection has to be made again.', 'Press Connect FM-1.'],
  ['设备已识别；请开启强制烧录并重新连接', 'This FM-1\'s firmware needs M-VAVE\'s force flash, which this page uses only over stock V15.', 'Go back to stock V15 first (The way back), then install Frank.'],
  ['设备身份已改变，请重新连接', 'The FM-1 reports different firmware from when it connected.', 'Connect again so the page can check what it runs.'],
  ['设备状态已改变，请重新连接', 'The FM-1\'s update state changed since it connected.', 'Connect again so the page can check what it runs.'],
  ['设备已经是这个版本', 'This FM-1 already runs this build.', 'There\'s nothing to install.'],
  ['设备拒绝此固件包', 'The FM-1 turned this firmware down before anything was written.', 'Nothing changed on the FM-1. Switch it off and on and try once more. If it refuses again, go back to stock V15 first (The way back), then install Frank.'],
  ['升级超过最长等待时间，尚未完成', 'The write took longer than M-VAVE\'s updater allows, and didn\'t finish.', RESUME],
  ['设备停止请求数据，升级未完成', 'The FM-1 stopped asking for data partway through.', RESUME],
  ['USB 意外断开；重新连接同一设备后用此网页重试', 'The USB connection dropped during the write.', RESUME],
  ['设备请求长度无效', 'The FM-1 asked for data that isn\'t in this firmware.', RESUME],
  ['设备的升级阶段不匹配', 'The FM-1 asked for data that isn\'t in this firmware.', RESUME],
  ['设备读取超出固件包范围', 'The FM-1 asked for data that isn\'t in this firmware.', RESUME],
  ['等待设备重连超时；请保留这个更新网页，重新连接同一台设备后重试', 'The FM-1 didn\'t come back after restarting.', RESUME],
  ['设备已重启，但固件版本校验不一致', 'The FM-1 restarted, but it doesn\'t report the firmware this page sent.', 'Connect again to see what it runs, and try once more. If it still doesn\'t match, go back to stock V15 (The way back).'],
  ['恢复音色需要原厂 V15', 'Putting the factory voices back needs the FM-1 on stock V15.', 'Connect again. If it runs V15, press Restore original V15 again to put the voices back.'],
  ['设备拒绝恢复原厂音色', 'The FM-1 turned the factory voices down.', 'V15 itself is on the FM-1. Connect again and press Restore original V15 to try the voices again.'],
  ['原厂音色恢复未完成；请重新连接原厂 V15 后重试', 'Not all of the factory voices went back.', 'V15 itself is on the FM-1. Connect again and press Restore original V15 to try the voices again.'],
  ['请只连接一台 FM1', 'More than one FM-1 is plugged in.', 'Leave one plugged in, then connect again.'],
  ['未找到支持项目库的 FM1 USB MIDI', 'Chrome doesn\'t see an FM-1 that can send its kits and project.', 'Plug it in and connect again. Stock V15 can\'t send them at all.'],
  ['当前固件未支持这个项目库', 'The firmware on this FM-1 doesn\'t offer M-VAVE\'s project library.', 'Only Frank and M-VAVE\'s Open firmware can send their kits and project.'],
  ['设备文件长度无效', 'The FM-1 reported a length the page doesn\'t expect.', AGAIN],
  ['设备扩展能力回复无效', 'The FM-1\'s reply about what its firmware supports didn\'t make sense.', AGAIN],
  ['请先连接项目库', 'The FM-1\'s project library isn\'t connected.', AGAIN],
  ['文件传输正在进行', 'Another transfer is still running.', 'Wait for it to finish.'],
  ['USB 已断开，当前操作未完成', 'The USB connection dropped before the transfer finished.', 'Plug the FM-1 back in and connect again. Nothing on the FM-1 changed.'],
  ['设备回复不完整', 'The FM-1\'s reply was cut short.', AGAIN],
  ['该项目槽为空', 'That project slot is empty.', 'There\'s nothing in it to save.'],
  ['旧采样库占用了扩展存储空间，请先备份并缩小采样库', 'An old sample bank overlaps storage the firmware needs.', 'Back up the kits, then write a smaller bank with KB × FM-1.'],
  ['内存不足，当前项目保持不变', 'The FM-1 ran short of memory. Its project is unchanged.', 'Switch it off and on, then connect again and retry.'],
  ['文件或参数无效，当前项目保持不变', 'The FM-1 turned the request down. Its project is unchanged.', AGAIN],
  ['设备操作失败：', 'The FM-1 reported an error.', AGAIN],
  ['设备未响应；请检查 USB 或固件是否支持项目库', 'The FM-1 didn\'t answer the project library.', 'Check USB and connect again. Stock V15 has no project library, so nothing can be read from it.'],
  ['文件片段不完整', 'Part of a file came back short.', AGAIN],
  ...['项目长度无效', '项目调音数据无效', '项目备份格式无效'].map(k => [k, 'The project the FM-1 sent doesn\'t check out.', AGAIN]),
  ...['采样库长度无效', '采样库格式无效', '采样库校验失败', '采样库保留字段无效', '采样槽 ', 'SEA5 数据块无效', '采样库包含多余数据']
    .map(k => [k, 'The kits read back don\'t pass their own check, so no file was saved.', 'Connect again and back up again.']),
  ['设备采样状态回复无效，未写入采样库', 'The FM-1\'s reply about its sample bank didn\'t make sense.', AGAIN],
  ['设备采样区信息不匹配，未写入采样库', 'The FM-1\'s reply about its sample bank didn\'t make sense.', AGAIN],
];
/* The updater's own phases, as M-VAVE's code names them. */
const PHASES = {
  '准备升级程序': 'Preparing the FM-1\'s updater',
  '等待升级设备重新连接': 'Waiting for the FM-1 to restart in update mode, where its screen stays dark',
  '写入固件': 'Writing the firmware. The FM-1\'s screen stays dark until it\'s done',
  '重启并核对新版本': 'The FM-1 is restarting, and the page is checking what it runs',
  '更新完成': 'Done',
  '正在恢复四个原厂音色库': 'Writing the 128 factory voices',
};
function adviceFor(e) {
  if (e && (e.name === 'SecurityError' || e.name === 'NotAllowedError')) return entry('page:denied');
  const m = String(e && e.message || e);
  const hit = ADVICE.find(([k]) => m === k || (/[：: ]$/.test(k) && m.startsWith(k)));
  return hit ? {what: hit[1], next: hit[2], source: m} : {what: tr(e) + '.', next: 'Connect again and retry. If it keeps happening, note the message above.', source: m, unknown: true};
}
const entry = key => { const a = ADVICE.find(([k]) => k === key); return {what: a[1], next: a[2], source: key}; };
const pageError = key => Error(key);

/* ---------------------------------------------------------------- the firmware this page carries
   page/build.py embeds the laptop's package as FM1_FIRMWARE; FM1Web.prepare checks it again here, the
   firmware and the stock V15 image both, before the Connect button is live. */
const FW = typeof FM1_FIRMWARE === 'undefined' ? null : FM1_FIRMWARE;     // a top-level const, not a window property
let pkg = null, stockPkg = null, fwError = null, stockError = null;
async function loadFirmware() {
  try {
    if (!FW || !FW.package) throw pageError('page:no-firmware');
    if (!window.isSecureContext || !globalThis.crypto || !crypto.subtle) throw pageError('page:insecure');
    pkg = await FM1Web.prepare(FW.package);
  } catch (e) { fwError = e; }
  try {
    if (FW && FW.package && FW.package.stock) stockPkg = await FM1Web.prepare(FW.package.stock);
    else throw pageError('page:no-firmware');
  } catch (e) { stockError = e; }
  render();
}

/* ---------------------------------------------------------------- the FM-1
   unit is what the FM-1 said it runs at the last connect, or null:
     stock    M-VAVE's stock V15 (FM-1_015), which needs M-VAVE's force flash for the first install
     update   firmware with M-VAVE's Open updater and another build: Open itself, or another Frank
     same     this page's build of Frank
     loader   update mode, waiting for the rest of a firmware write
     unknown  anything else, which this page doesn't install over */
let access = null, updater = null, library = null, unit = null, busy = false, writing = false;
let connecting = false, connectError = null, unplugged = false, abort = null;
let known = false;    // an FM-1 has been connected on this page
let port = null;      // the MIDI input a finished job last spoke through: its link is closed, but the FM-1 is still on it
const chrome152Mac = () => /Macintosh/.test(navigator.userAgent) && /Chrome\/152\./.test(navigator.userAgent);
/* Chrome on a Mac or PC: Web MIDI with SysEx. Firefox and phones are turned away, since only Chrome has
   flashed an FM-1 (a builder's call). */
const midiOk = () => !!navigator.requestMIDIAccess && /Chrome\//.test(navigator.userAgent) && !/Android|iPhone|iPad|iPod|Mobile/.test(navigator.userAgent);

/* What a connect found, whichever package and force it was made with: a forced connect calls stock
   V15 and anything without M-VAVE's capability reply "legacy", and only this page's build is "same". */
function classify(r) {
  const id = r.identity;
  if (r.resume) return {kind: 'loader', identity: id};
  if (r.legacy || r.migration) return {kind: id === STOCK ? 'stock' : 'unknown', identity: id};
  return {kind: pkg && r.current === pkg.build_id ? 'same' : 'update', identity: id, build: r.current};
}
const sameUnit = (a, b) => !!a && !!b && a.kind === b.kind && a.identity === b.identity && (a.build || '') === (b.build || '');
/* The page's Updater for a plain connect: Frank's package, or V15's when Frank's failed its check,
   so the way back still works from a page whose own firmware doesn't. */
const basis = () => pkg || stockPkg;
/* M-VAVE's updater, ota.bin, answers to its name as ota-FM-1_015, which is all WebUpdate.js waits for
   from it, or, as on the unit on 2026-10-27 updating 1.0 to 1.1 beta 1, as ota-FM1C_ and the first 16
   hex digits of the build it was armed with, the name WebUpdate.js gives an Open loader. The page then
   waited for the first name, timed out, and left the FM-1 in update mode until it was unplugged. The
   pinned file stays as it is (sdk/manifest.json); each Updater this page makes for Frank's package
   takes either name, waiting for update mode and connecting to it to finish a write. */
function updaterFor(a, p, status) {
  const u = new FM1Web.Updater(a, p, status);
  const tagged = p && p.build_id ? 'ota-FM1C_' + p.build_id.slice(0, 16) : null;
  if (!tagged || tagged === p.loaderIdentity) return u;
  const waitFor = u.waitFor.bind(u), connect = u.connect.bind(u);
  u.waitFor = async function (identity, legacyLoader = false) {
    if (identity !== p.loaderIdentity || legacyLoader) return waitFor(identity, legacyLoader);
    const end = Date.now() + this.timing.reconnect;
    while (Date.now() < end) {
      let device = null;
      try { device = await this.discover(this.force); }
      catch (e) { if (e.code === 'AMBIGUOUS') throw e; }
      if (device) {
        if (device.identity === identity || device.identity === tagged) { this.link = device.link; this.identity = device.identity; return; }
        await device.link.close();
      }
      await new Promise(done => setTimeout(done, this.timing.settle));
    }
    throw new Error('等待设备重连超时；请保留这个更新网页，重新连接同一台设备后重试');   // M-VAVE's own words, so adviceFor knows them
  };
  u.connect = async function (options) {
    const r = await connect(options);
    if (r && r.migration && r.identity === tagged) { this.mode = 'loader'; return {resume: true, identity: r.identity}; }
    return r;
  };
  return u;
}
async function midiAccess() {
  if (access) return access;
  if (!midiOk()) throw pageError('page:no-midi');
  const a = await navigator.requestMIDIAccess({sysex: true});
  if (!a.sysexEnabled) throw pageError('page:no-sysex');
  a.addEventListener('statechange', () => setTimeout(portsChanged, 50));
  return (access = a);
}
/* M-VAVE's page gives a connect 12 s, and clears the link's signal once it holds, so a later timer can't
   stop a write (sdk/Update.html.in beginConnection and endConnection). Here the 12 s start once Chrome
   has granted MIDI, so reading its prompt doesn't use them up. */
async function linked(open) {
  const ctl = new AbortController(), timer = setTimeout(() => ctl.abort(pageError('page:slow')), 12000);
  try {
    const result = await open(ctl.signal);
    return result;
  } finally { clearTimeout(timer); }
}
async function release() {
  const u = updater, l = library;
  updater = library = null;
  await Promise.allSettled([u && u.disconnect(), l && l.disconnect()]);
}
/* A link is let go once its ports report disconnected, never in the middle of a job, whose own error
   says what happened; each job looks again when it ends. */
function portsChanged() {
  if (busy) return;
  const lost = x => x && x.link && x.link.lost;
  if (lost(updater) || lost(library) || unit && !updater && !library && port && port.state === 'disconnected') {
    release();
    unit = null; port = null; unplugged = true;
  }
  render();
}
async function connect() {
  if (busy || !basis()) return;
  connectError = null; unplugged = false;
  const kept = unit;
  if (chrome152Mac()) {
    await release(); unit = null;
    connectError = {what: 'Chrome needs an update.', next: 'Chrome 152 on a Mac garbles messages to the FM-1. Update Chrome, then connect.'};
    return render();
  }
  busy = connecting = true; unit = null; render();
  try {
    await release();
    const a = await midiAccess();
    const u = updaterFor(a, basis(), () => {});
    let r;
    try { r = await linked(signal => u.connect({force: false, signal})); }
    catch (e) { e.diagnostics = u.diagnostics; throw e; }
    if (u.link) u.link.signal = undefined;
    updater = u; unit = classify(r);
    port = u.link && u.link.input;
    showing = null; colorNote = '';
    /* What an earlier job said was about the FM-1 as it was then; the header says what this one runs. One
       that was unplugged since, or answers otherwise, can be another FM-1, and nothing in what it says tells two
       with the same firmware apart, so step 2's files and both boxes start again. */
    newJob();
    if (known && !sameUnit(kept, unit) && unit.kind !== 'loader') newUnit();
    known = true;
    if (unit.kind !== 'loader') { fromStock(false); finishV15(false); }
    ticksFit();
    if (unit.kind === 'same' && !assembleBusy()) { try { showing = (await (await useLibrary()).query(24))[0]; } catch (_) {} }
  } catch (e) { unit = null; connectError = withDetails(adviceFor(e), e); }
  finally { busy = connecting = false; portsChanged(); }
}
function withDetails(a, e) {
  const d = e && e.diagnostics;
  if (d && (d.inputs || d.outputs)) a.details = 'Chrome sees MIDI in: ' + (d.inputs.join(', ') || 'none') + '; MIDI out: ' + (d.outputs.join(', ') || 'none') + '.';
  return a;
}
/* The project library, for the backups and the kit check: the updater's link is let go first, as M-VAVE's
   page does when it switches between them.
   Every page's MIDI link hears every reply the FM-1 sends, KB x FM-1's included. M-VAVE's Link
   (sdk/WebUpdate.js) keeps up to 32 it hasn't read, and one more sets an error, FLOOD, that every later
   read throws, since its own code never clears it. The library link this page keeps after a backup or the
   kit check sits unread, so while KB x FM-1 writes kits it fills, and the next backup here would stop
   at once (punch list item 1, 2026-11-09). So
   before each transfer on a link it kept, the page empties that link's queue and its error (calm): what
   piled up there was another page's. If a transfer still meets FLOOD, replies came faster than it read
   them, so the page connects the library again, once, and runs the transfer again from its start; each one
   only reads. The link stays open between transfers, since its ports are how the page sees an unplug. */
const FLOOD = '设备响应过多，已停止升级';      // M-VAVE's own words, so adviceFor knows them
function calm(link) { link.queue.length = 0; link.error = null; }
async function useLibrary(fresh) {
  if (!fresh && library && library.link && !library.link.lost) { calm(library.link); return library; }
  await release();
  const l = new FM1Web.Library(await midiAccess());
  await linked(signal => l.connect({signal}));
  if (l.link) l.link.signal = undefined;
  return (library = l);
}
async function withLibrary(job) {
  try { return await job(await useLibrary()); }
  catch (e) {
    if (String(e && e.message) !== FLOOD) throw e;
    return job(await useLibrary(true));
  }
}

/* ---------------------------------------------------------------- one job's messages
   Each job shows in its own step: b the backups, i the install, r the way back. While it runs, its button
   fills in the app's color and its caption names what it's doing (JOB); when it ends, the caption goes back
   to what the FM-1 runs, and what happened stays in the box under it: Err for what went wrong and what to
   do next, Done for a write that finished. */
const JOB = {b: null, i: null, r: null};
const BUTTON = {i: 'install', r: 'restore'};
function fill(button, value, label) {
  const b = $(button);
  b.classList.add('reading');
  b.style.setProperty('--p', Math.max(0, Math.min(100, value || 0)) + '%');
  b.querySelector('span').textContent = label;
}
function unfill(button) { const b = $(button); b.classList.remove('reading'); b.style.removeProperty('--p'); }
/* M-VAVE's updater phases, short on the button, whole in the caption. */
const PHASE_SHORT = {'准备升级程序': 'Preparing', '等待升级设备重新连接': 'Restarting', '写入固件': 'Writing',
  '重启并核对新版本': 'Restarting', '更新完成': 'Done', '正在恢复四个原厂音色库': 'Voices'};
function working(area, short, text, value) {
  JOB[area] = [short, text];
  fill(BUTTON[area], value, short + (value > 0 && value < 100 ? ' · ' + value + '%' : ''));
  render();
}
function phase(area, text, value) {
  working(area, PHASE_SHORT[text] || 'Writing', (PHASES[text] || tr(text)) + '. Keep USB and power connected until the page says it\'s done', value);
}
function idle(area) { JOB[area] = null; if (BUTTON[area]) unfill(BUTTON[area]); }
function newJob() { clearArea('i'); clearArea('r'); }
/* An install over stock that was cut off is still a first install when it's finished from update mode,
   after a reload too. */
let overStock = false;
try { overStock = sessionStorage.getItem('fm1-over-stock') === '1'; } catch (_) {}
/* A restore begun over firmware this page won't install over (V16, or someone else's) and cut off: that firmware
   is still there, so only Restore original V15 may finish the write. Kept over a reload, as the one above. */
let v15Cut = false;
try { v15Cut = sessionStorage.getItem('fm1-finish-v15') === '1'; } catch (_) {}
function finishV15(on) { v15Cut = on; try { if (on) sessionStorage.setItem('fm1-finish-v15', '1'); else sessionStorage.removeItem('fm1-finish-v15'); } catch (_) {} }
function fromStock(on) { overStock = on; try { if (on) sessionStorage.setItem('fm1-over-stock', '1'); else sessionStorage.removeItem('fm1-over-stock'); } catch (_) {} }
function untick() { $('iBacked').checked = $('rBacked').checked = false; }
function newUnit() {
  newJob(); untick(); clearArea('b'); bNote = null; line('sKits', ''); line('sProj', '');
  $('bFig').querySelectorAll('.sheet').forEach(x => x.classList.remove('saved'));
  if (done.backup) tick('backup', false);
}
/* The Install and kits ticks hold only while the connected FM-1 runs this build. */
function ticksFit() { if (!/^(same|loader)$/.test(unit.kind)) for (const k of ['install', 'kit']) if (done[k]) tick(k, false); }
function clearArea(area) {
  $(area + 'Err').hidden = true; $(area + 'Err').innerHTML = '';
  const g = $(area + 'Done'); if (g) { g.hidden = true; g.innerHTML = ''; }
}
function failed(area, e) {
  const a = e && e.what ? e : adviceFor(e), box = $(area + 'Err'), next = a.next === RESUME ? (area === 'r' ? RESUME_V15 : RESUME_GENERATE) : a.next;
  box.innerHTML = '<b>' + esc(a.what) + '</b> ' + esc(next) + (a.unknown || a.details ? '<small>' + esc(a.details || a.source) + '</small>' : '');
  box.hidden = false;
}
function good(area, html) { const g = $(area + 'Done'); g.innerHTML = html; g.hidden = false; }
function caption(id, label, text, ok) {
  $(id).innerHTML = (ok ? '<span class="sq g" role="img" aria-label="done"></span>' : '') + esc(label) + ' · <b>' + esc(text) + '</b>';
}
/* A confirmation answers for the unit it was asked about and nothing else. One is open at a time, in place
   of the step's own button; it closes the moment the page's view of the FM-1 changes (render), and Yes
   looks again before it runs: the job then connects afresh and writes only if the FM-1 still says what the
   question named. The question is "Ready for Frank x FM-1?" and nothing more (settled 2026-11-08). Escape cancels it. */
const asked = {i: null, r: null};
function closeConfirms() {
  for (const area of ['i', 'r']) { asked[area] = null; $(area + 'Confirm').hidden = true; $(area + 'Confirm').innerHTML = ''; }
}
function confirmBox(area, title, body, yes, ready, run) {
  closeConfirms();
  const c = $(area + 'Confirm');
  c.innerHTML = '<h3>' + esc(title) + '</h3>' + body.map(p => '<p>' + esc(p) + '</p>').join('') +
    '<div class="btns"><button class="btn sm" type="button" id="' + area + 'Yes"><span>' + esc(yes) + '</span><i aria-hidden="true">&#x2192;</i></button>' +
    '<button class="btn sm line solo" type="button" id="' + area + 'No"><span>Cancel</span></button></div>';
  c.hidden = false;
  asked[area] = unit;
  render();
  $(area + 'No').onclick = () => { closeConfirms(); render(); $(BUTTON[area]).focus({preventScroll: true}); };
  c.onkeydown = e => { if (e.key === 'Escape') $(area + 'No').click(); };
  $(area + 'Yes').onclick = () => {
    const about = asked[area];
    closeConfirms();
    if (about !== unit || !ready()) return render();
    run(about);
  };
  $(area + 'No').focus({preventScroll: true});
}

/* ---------------------------------------------------------------- files out
   A download can't report whether it was kept, so the page says it was handed to the browser. */
function deliver(name, bytes) {
  const url = URL.createObjectURL(new Blob([bytes], {type: 'application/octet-stream'})), a = document.createElement('a');
  a.href = url; a.download = name;
  document.body.appendChild(a); a.click(); a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1500);
}
function stamp() { const d = new Date(), z = n => String(n).padStart(2, '0'); return d.getFullYear() + '-' + z(d.getMonth() + 1) + '-' + z(d.getDate()) + ' ' + z(d.getHours()) + z(d.getMinutes()); }
const fileSafe = s => String(s).replace(/[\/\\:*?"<>|\x00-\x1f]+/g, '_').trim();

/* ---------------------------------------------------------------- back up
   The kits: the whole sample bank, byte for byte, never parsed into one kit and written out again.
   Command 11 reports kit 1 (what M-VAVE's tools read as the bank); Frank's command 23 reports the
   whole bank, and firmware without it (M-VAVE's Open, Frank before several kits) holds one kit, which
   is then the whole bank. Every kit in it is held to its own CRC, and the index after kit 1 to its
   own (app/samples.c), before the file is handed over. Each file's line sits under its button, and the
   picture marks a file saved. */
async function bankState(lib) {
  let info, state;
  for (let i = 0; i < 12; i++) {
    info = await lib.query(11); state = FM1Samples.status(info);
    if (state !== 1 && state !== 3) break;     // 1 checking its bank, 3 writing one
    await sleep(500);
  }
  if (state !== 2) return {state};
  const first = le32(info, 1);
  let x;
  try { x = await lib.query(23); }
  catch (e) { if (e.deviceCode !== 71) throw e; return {state, first, total: first, kits: 1}; }    // 71: no such command here
  if (x.length !== 8) throw Error('设备采样区信息不匹配，未写入采样库');
  return x[0] === 2 ? {state, first, total: le32(x, 1), kits: x[5]} : {state: x[0]};
}
function verifyBank(data, first) {
  FM1Samples.read(data.slice(0, first));
  if (data.length === first) return 1;
  const fail = () => { throw Error('采样库格式无效'); };
  if (data.length < first + 288) fail();
  const v = new DataView(data.buffer, data.byteOffset), head = new DataView(data.buffer, data.byteOffset + first, 288);
  if (head.getUint32(0, true) !== 0x4c314d46 || head.getUint32(4, true) !== 1 || head.getUint32(8, true) !== data.length ||
      head.getUint32(16, true) !== v.getUint32(12, true)) fail();
  const kits = head.getUint32(20, true), index = data.slice(first, first + 288);
  index.fill(0, 12, 16);
  if (kits < 1 || kits > 16 || FM1Web.crc32(index) !== head.getUint32(12, true) || head.getUint32(32, true) !== 0) fail();
  let at = first + 288;
  for (let k = 1; k < kits; k++) {
    if (head.getUint32(32 + k * 16, true) !== at || at + 512 > data.length) fail();
    const bytes = v.getUint32(at + 8, true);
    if (bytes > data.length - at) fail();
    FM1Samples.read(data.slice(at, at + bytes));
    at += bytes;
  }
  if (at !== data.length) fail();
  return kits;
}
/* One file's line under its button: what came of it, a green square when a file was saved. */
function line(id, text, saved, label) {
  $(id).innerHTML = text ? (saved ? '<span class="sq g" role="img" aria-label="saved"></span>' : '') + (label ? '<b>' + esc(label) + '</b>' : '') + '<span>' + esc(text) + '</span>' : '';
}
let bNote = null;     // what the last backup handed over, for the caption: [label, text]
async function backupKits() {
  if (busy || !canBackup() || assembleBusy()) return;
  busy = true; clearArea('b'); bNote = null; line('sKits', ''); $('bFig').querySelector('.sheet.k').classList.remove('saved');
  abort = new AbortController();
  JOB.b = ['Reading', 'The FM-1\'s kits. Keep it plugged in'];
  $('bFig').classList.add('rk'); fill('backupKits', 0, 'Reading'); render();
  try {
    const {bank, data, canceled} = await withLibrary(async lib => {
      const bank = await bankState(lib);
      if (bank.state !== 2) return {bank};
      if (bank.first < 512 || bank.total < bank.first || bank.total > 466944) throw Error('设备采样区信息不匹配，未写入采样库');
      const data = new Uint8Array(bank.total);
      for (let at = 0; at < bank.total; at += 64) {
        if (abort.signal.aborted) return {bank, canceled: true};
        const n = Math.min(64, bank.total - at), part = await lib.query(15, [at & 255, (at >>> 8) & 255, (at >>> 16) & 255, at >>> 24, n]);
        if (part.length !== n) throw Error('文件片段不完整');
        data.set(part, at);
        const pc = Math.floor((at + n) * 100 / bank.total);
        fill('backupKits', (at + n) * 100 / bank.total, 'Reading · ' + pc + '%');
      }
      return {bank, data};
    });
    if (bank.state === 0) return line('sKits', 'The FM-1 has no kit yet, so there\'s nothing in its sample bank to save.');
    if (bank.state === 4) return line('sKits', 'Its sample bank fails its own check, so there\'s nothing readable to save. Frank plays the built-in 808 until a kit is written.');
    if (bank.state !== 2) return line('sKits', 'The FM-1 is still busy with its sample bank. Wait a moment and try again.');
    if (canceled) return line('sKits', 'Canceled. Nothing was saved, and the FM-1 wasn\'t changed.');
    /* "FM-1 kits backup", the name KB x FM-1 gives the same file (punch list 12, 2026-11-09). */
    const kits = verifyBank(data, bank.first), name = 'FM-1 kits backup ' + stamp() + '.fm1s';
    deliver(name, data);
    line('sKits', name, true, kits + (kits === 1 ? ' kit' : ' kits'));
    $('sKits').title = data.length.toLocaleString('en-US') + ' bytes, each kit checked against its own CRC';
    $('bFig').querySelector('.sheet.k').classList.add('saved');
    bNote = ['Downloaded', 'Each kit checked against its own CRC. Check the file arrived in your downloads'];
  } catch (e) { line('sKits', ''); failed('b', e); }
  finally { busy = false; abort = null; JOB.b = null; unfill('backupKits'); $('bFig').classList.remove('rk'); portsChanged(); }
}
async function backupProject() {
  if (busy || !canBackup() || assembleBusy()) return;
  busy = true; clearArea('b'); bNote = null; line('sProj', ''); $('bFig').querySelector('.sheet.p').classList.remove('saved');
  JOB.b = ['Reading', 'The FM-1\'s project'];
  $('bFig').classList.add('rp'); fill('backupProject', 0, 'Reading'); render();
  try {
    const payload = await withLibrary(lib => lib.download(0));
    const file = FM1Web.projectFile(payload), title = fileSafe(String.fromCharCode(...payload.slice(3836, 3848)).replace(/\0.*$/s, '').trim());
    const name = 'FM-1 project ' + (title ? title + ' ' : '') + stamp() + '.fm1';
    deliver(name, file);
    line('sProj', name, true);
    $('bFig').querySelector('.sheet.p').classList.add('saved');
    bNote = ['Downloaded', 'Check the file arrived in your downloads'];
  } catch (e) { line('sProj', ''); failed('b', e); }
  finally { busy = false; JOB.b = null; unfill('backupProject'); $('bFig').classList.remove('rp'); portsChanged(); }
}
const canBackup = () => !!unit && (unit.kind === 'same' || unit.kind === 'update');

/* ---------------------------------------------------------------- install
   As M-VAVE's page does it: Updater.connect, then install(). A stock V15 unit is connected again with
   force, M-VAVE's route for its own Open firmware over stock (the first install, as beta 1
   went on 2026-10-23); everything else is a normal connect. The FM-1 is connected again right before the
   write, since a backup may have taken its ports since, and it must say exactly what the confirmation
   named (kind, identity and build), so the write goes where the question said. What force flashing risks
   is in Over stock V15, and the caption names the force flash before the question is asked. */
const canInstall = () => !busy && !assembleBusy() && !!pkg && !!unit && ['stock', 'update', 'loader'].includes(unit.kind) && !(unit.kind === 'loader' && v15Cut) && $('iBacked').checked;
/* While this page writes firmware, an install, an update, a resume or a restore, through the checks after it,
   it says so to KB × FM-1 in the same browser, which then sends the FM-1 nothing and waits: the
   commissioning critic found KB asking the FM-1 who it was 2.4 s into a firmware write (2026-11-09).
   The note is in localStorage, which the two pages share on samplefound.com and as files in Chrome. It's
   stamped every 10 s, so KB counts one 3 minutes old as left by a page that closed, and it goes in a
   finally, or when this page is closed. */
const WRITING = 'fm1-writing', WRITING_BEAT = 10000;
let beat = 0, noting = false;
function writingNote(what) {
  clearInterval(beat);
  noting = !!what;
  try {
    if (what) {
      const put = () => localStorage.setItem(WRITING, JSON.stringify({at: Date.now(), what}));
      put(); beat = setInterval(put, WRITING_BEAT);
    } else localStorage.removeItem(WRITING);
  } catch (_) {}
}
window.addEventListener('pagehide', () => { if (noting) writingNote(null); });
/* The note the other way: KB × FM-1 in this browser, in the middle of a transfer of its own (a kit write,
   or a read), leaves fm1-assemble-busy, stamped every 10 s (assemble.js busyNote). While it's there this page
   doesn't start an install, an update, a resume, a restore or a backup, and the step's caption says why;
   it never stops a write of its own that has started (the critic's third pass, 2026-11-09). A note 3 minutes
   old is left by a page that closed. */
const ASM_NOTE = 'fm1-assemble-busy', NOTE_STALE = 180000;
function assembleBusy() {
  try { const v = JSON.parse(localStorage.getItem(ASM_NOTE) || 'null'); return v && typeof v.at === 'number' && Date.now() - v.at < NOTE_STALE ? v : null; } catch (_) { return null; }
}
const assembleWhy = () => { const v = assembleBusy(); return v ? 'Wait: KB × FM-1 is ' + (v.what === 'writing' ? 'writing' : 'reading') : ''; };
let asmTimer = 0;
function assembleChanged() {
  clearTimeout(asmTimer);
  const v = assembleBusy();
  if (v) asmTimer = setTimeout(assembleChanged, Math.max(50, v.at + NOTE_STALE - Date.now() + 50));
  render();
}
window.addEventListener('storage', e => { if (e.key === ASM_NOTE || e.key === null) assembleChanged(); });
/* Looking at a note and leaving one isn't one step across two pages, so a read KB × FM-1 starts on a timer
   of its own (its reconnect, or its re-read while the bank settles) can begin just as Yes is pressed here.
   KB backs off when it finds this page's note after leaving its own; and this page looks again just
   before it writes, waiting up to a minute for KB's note to go, with nothing written until it has
   (the critic's third pass, 2026-11-09). */
async function afterAssemble(area) {
  const end = Date.now() + 60000;
  while (assembleBusy()) {
    if (Date.now() > end) throw pageError('page:assemble');
    working(area, 'Waiting', assembleWhy().replace(/^Wait: /, '') + '. This page writes once it\'s done', 0);
    await sleep(100);
  }
}
/* The FM-1 a job found isn't the one its question named. */
function changedTo(now) { unit = now; if (now.kind !== 'loader') newUnit(); ticksFit(); }
function askInstall() {
  if (!canInstall()) return;
  confirmBox('i', 'Ready for ' + NAME + '?', unit.kind === 'loader' ? ['Go on only if it was Frank\'s install or update that stopped. After anything else, restore V15 first, on The way back.'] : [], unit.kind === 'update' ? 'Update' : 'Install', canInstall, runInstall);
}
async function runInstall(about) {
  if (busy) return;
  busy = writing = true; clearArea('i'); clearArea('r');     // an install ends what a restore said, and the other way
  writingNote('install');
  try {
    working('i', 'Checking', 'The page reads the FM-1 again before writing', 0);
    let ok = false;
    try {
      const force = about.kind === 'stock';
      await release();
      const a = await midiAccess();
      const u = updaterFor(a, pkg, (text, value) => { if (u.link) port = u.link.input; phase('i', text, value); });
      const r = await linked(signal => u.connect({force, signal}));
      if (u.link) u.link.signal = undefined;
      updater = u;
      const now = classify(r);
      if (!sameUnit(now, about)) { port = u.link && u.link.input; await release(); changedTo(now); throw pageError('page:changed'); }
      try { await afterAssemble('i'); } catch (e) { await release(); throw e; }
      if (force) fromStock(true);
      await u.install({force});
      ok = true;
      unit = {kind: 'same', identity: pkg.product, build: pkg.build_id};
    } catch (e) {
      if (!/^page:(changed|assemble)$/.test(String(e && e.message))) unit = null;
      failed('i', e);
    } finally { updater = null; writing = false; }
    if (ok) {
      untick();     // the next write asks about its backup again
      tick('install', true);
      working('i', 'Checking', 'Frank is installed, and the FM-1 reports this build. Checking its kits', 100);
      good('i', '<b>Installed</b> ' + await kitsAfterInstall(overStock) + await colorAfterInstall(overStock) + '<br>' + RECONNECT);
      fromStock(false);
    }
  } finally { writingNote(null); }
  idle('i');
  busy = false; portsChanged();
}
/* After an update M-VAVE's page writes its own eight built-in samples when the FM-1 reports no readable
   bank (FM1EnsureSamples, sdk/Update.html.in line 699), which takes the 2 MB simulator. This page leaves
   the sample area alone (a builder's call): Frank's firmware plays its 808 while it has no kit
   (app/samples.c state 0, app/screen.c), and a new user's own kits go on with KB x FM-1. It only
   asks the FM-1, read-only, what it holds now. With no kit, the step 2 backup is how kits come back,
   through KB x FM-1's own labels, except after an install over stock, which has no kits to back up.
   Its answer is HTML, built from fixed words and a count. The done message is two short lines: the kits,
   then the reconnect line (punch list item 10, 2026-11-09). */
/* The install restarts the FM-1, which ends any link a page had, and each page connects on its own (found on the
   first try of the rebuilt pages, 2026-11-09). An KB x FM-1 that was connected connects again on its own
   once this page's note goes (writingNote), so the line says so (the commissioning critic, 2026-11-09). */
const RECONNECT = 'On to kits? KB &#xD7; FM-1 reconnects on its own if it was connected; otherwise press <span class="ui">Connect FM-1</span> there.';
const KITS_BACK = 'If you saved a kits file in step 2, it goes back through KB &#xD7; FM-1: <span class="ui">Library</span>, <span class="ui">Add kit files</span>, <span class="ui">Write</span>.';
async function kitsAfterInstall(fromStock) {
  const back = fromStock ? '' : ' ' + KITS_BACK;
  for (let attempt = 0; attempt < 10; attempt++) {
    try {
      const bank = await bankState(await useLibrary());
      if (bank.state === 2) return 'Its ' + (bank.kits === 1 ? 'kit is' : (bank.kits | 0) + ' kits are') + ' still on it.';
      if (bank.state === 0) return 'No kit yet, so Frank plays the built-in 808.' + back;
      if (bank.state === 4) return 'Its sample bank fails its own check, so Frank plays the built-in 808.' + back;
    } catch (_) { await release(); }
    await sleep(500);
  }
  return 'Its kits couldn\'t be read just now, which doesn\'t affect the install.';
}

/* ---------------------------------------------------------------- the screen's colors
   The firmware holds every color set (app/palettes.h, which page/build.py reads into SETS: a name, then BG,
   LANE, BEAT, ROW, HEAD, INK, DIM, KICK, SNARE, HATS, GHOSTS and EXTRA), and command 24 picks one by its
   place: no byte asks which shows, one byte sets it, and the FM-1 answers with the set and keeps it by
   itself. So the firmware file is the same for every color, and a new color needs no install.
     chosen   the set picked on this page, or null; it goes to the FM-1 once an install is checked
     showing  the set a connected FM-1 says it shows, or null when it hasn't said
   An update over a Frank with colors of its own keeps them unless one was picked here. */
const SETS = /*@palettes*/;
const START = 1;      // Neon, what the firmware shows until it's sent a color (START_SET, app/screen.c)
let chosen = null, showing = null, colorNote = '';
/* A set as the FM-1's GEN screen shows it, small: the name's line, the four lanes and the knobs' chips. */
function setPicture(c) {
  const [, bg, lane, beat, row, head, ink, dim, ...parts] = c, r = (x, y, w, h, f) => '<rect x="' + x + '" y="' + y + '" width="' + w + '" height="' + h + '" fill="' + f + '"/>';
  let s = r(0, 0, 112, 112, bg) + r(6, 7, 26, 4, ink) + r(84, 7, 22, 4, dim) + r(6, 19, 58, 7, ink);
  [[0, 5, 8, 13], [4, 12], [0, 2, 4, 6, 8, 10, 12, 14], [3, 7, 10]].forEach((hits, i) => {
    const y = 37 + i * 12;
    s += r(6, y + 2, 14, 4, parts[i]) + r(26, y, 80, 9, lane);
    for (let b = 0; b < 16; b += 8) s += r(26 + b * 5, y, 20, 9, beat);
    for (const h of hits) s += r(27 + h * 5, y + 1, 4, 7, parts[i]);
  });
  s += r(26 + 6 * 5, 35, 1, 49, head);
  for (let i = 0; i < 4; i++) s += r(6 + i * 26, 91, 22, 14, i ? lane : row) + r(9 + i * 26, 96, 12, 4, i ? dim : ink);
  return '<svg viewBox="0 0 112 112" shape-rendering="crispEdges" aria-hidden="true">' + s + '</svg>';
}
$('iSets').innerHTML = SETS.map((c, i) => '<label><input type="radio" name="screen" value="' + i + '">' + setPicture(c) +
  '<span class="lbl"><i aria-hidden="true"></i>' + esc(c[0]) + '</span></label>').join('');
$('iSets').onchange = e => pickColor(+e.target.value);
/* The FM-1 answers 67, busy, while it starts up or its flash is in use, so a call is tried again for a while. */
async function screenColor(set) {
  for (let attempt = 0; ; attempt++) {
    try { return (await withLibrary(l => l.query(24, set === undefined ? [] : [set])))[0]; }
    catch (e) {
      if (e.deviceCode === 71 || attempt === 24) throw e;
      if (e.deviceCode === undefined) await release();
      await sleep(500);
    }
  }
}
async function pickColor(set) {
  chosen = set; colorNote = '';
  if (!unit || unit.kind !== 'same' || busy || assembleBusy()) return render();
  busy = true; render();
  try { showing = await screenColor(set); chosen = null; colorNote = SETS[set][0] + ' is on the FM-1, and it keeps it.'; }
  catch (e) { colorNote = 'The FM-1 didn\'t take the color. Connect it again and pick once more.'; }
  busy = false; portsChanged();
}
/* After an install: the color picked here goes on, and the FM-1 says which it shows. Over stock V15 the page
   shows Neon as picked before anyone picks, so Neon goes on: an FM-1 that ran Frank before can still hold the
   color it had then, since V15 leaves that part of its flash alone. */
async function colorAfterInstall(fromStock) {
  const set = chosen === null && fromStock ? START : chosen;
  try { showing = await screenColor(set === null ? undefined : set); chosen = null; return ''; }
  catch (_) { return set === null ? '' : ' The screen color didn\'t go on: pick it again above.'; }
}
function renderColors() {
  const same = !!unit && unit.kind === 'same', on = chosen !== null ? chosen : same ? showing : unit && (unit.kind === 'update' || unit.kind === 'loader' && !overStock) ? null : START;
  $('iSets').querySelectorAll('input').forEach((x, i) => { x.checked = i === on; x.disabled = busy; });
  $('iSetNote').textContent = colorNote || (same ? 'Pick one and the FM-1 changes at once. There\'s nothing to install.' :
    on === null ? 'An update keeps the color you picked last, unless you pick one here.' : 'Goes on with the install. Change it here any time, with no new install.');
}

/* ---------------------------------------------------------------- the way back
   M-VAVE's own Restore original V15: their pinned V15 image, always with force, as their page selects it
   (chooseFirmware sets force for the stock package). On a unit already on V15 their install() only
   writes the 128 factory voices into the four banks. The forced connect right before the write must
   find what the confirmation named, as the install's does. Its question keeps one line, the erase, since
   it's the one thing a restore can't take back (a builder's call). */
const canRestore = () => !busy && !assembleBusy() && !!stockPkg && !!unit && $('rBacked').checked;
function askRestore() {
  if (!canRestore()) return;
  const voicesOnly = unit.kind === 'stock';
  confirmBox('r', voicesOnly ? 'Ready for the 128 factory voices?' : 'Ready for stock V15?',
    voicesOnly ? [] : ['This erases every kit and project on the FM-1.'].concat(wording(unit) === 'v16' ? ['Going from V16 to V15 hasn\'t been tried here, and presets, sounds or fonts can come out garbled. This page can\'t put V16 back.'] : unit.kind === 'unknown' ? ['Presets, sounds or fonts can come out garbled after other firmware, and this page can\'t put that firmware back.']
      : unit.kind === 'loader' ? ['If it ran V16 or other firmware, this page can\'t put that back, and presets, sounds or fonts can come out garbled.'] : []),
    voicesOnly ? 'Restore the voices' : 'Restore V15', canRestore, runRestore);
}
async function runRestore(about) {
  if (busy) return;
  busy = writing = true; clearArea('r'); clearArea('i');
  writingNote('restore');
  try {
    working('r', 'Checking', 'The page reads the FM-1 again before writing', 0);
    let ok = false;
    const over = about.kind === 'unknown' || about.kind === 'loader';   // what was there before may leave things garbled
    try {
      await release();
      const a = await midiAccess();
      const u = new FM1Web.Updater(a, stockPkg, (text, value) => { if (u.link) port = u.link.input; phase('r', text, value); });
      const r = await linked(signal => u.connect({force: true, signal}));
      if (u.link) u.link.signal = undefined;
      updater = u;
      // Other firmware can answer a forced connect with more than a plain one saw, so it matches by name.
      const now = classify(r);
      if (about.kind === 'unknown' ? now.identity !== about.identity : !sameUnit(now, about)) { port = u.link && u.link.input; await release(); changedTo(now); throw pageError('page:changed'); }
      try { await afterAssemble('r'); } catch (e) { await release(); throw e; }
      if (about.kind === 'unknown') finishV15(true);
      await u.install({force: true});
      ok = true;
      unit = {kind: 'stock', identity: STOCK}; fromStock(false); finishV15(false);
    } catch (e) {
      if (!/^page:(changed|assemble)$/.test(String(e && e.message))) unit = null;
      failed('r', e);
    } finally { updater = null; writing = false; }
    if (ok) {
      /* The FM-1 runs stock V15 now, so Frank isn't installed, and writing V15 erased the kits: their ticks
         go (punch list item 8, 2026-11-09). A voices-only restore on V15 leaves the kits tick alone. */
      untick();
      tick('install', false);
      if (about.kind !== 'stock') tick('kit', false);
      good('r', about.kind === 'stock' ? '<b>Restored</b> The 128 factory voices are back. Select a voice on the FM-1 to play.'
        : over ? '<b>Restored</b> Stock V15 is on the FM-1, with its 128 factory voices, and Frank can go on now (step 3). If presets, sounds or fonts look garbled, <a href="https://quixotic7.github.io/MvaveFM1Unbricker/#guide-settings" target="_blank" rel="noopener noreferrer">this guide</a> says what to try.'
        : '<b>Restored</b> Stock V15 is back, with its 128 factory voices. The FM-1 runs M-VAVE\'s firmware again.');
    }
  } finally { writingNote(null); }
  idle('r');
  busy = false; portsChanged();
}

/* ---------------------------------------------------------------- what the page shows
   The header: the status picture next to Connect FM-1, and how to connect in pictures until an FM-1 is
   connected, when the cell is hatched. Its words stay in the page for screen readers (devState, devNote),
   and come into view when they're advice: an error, an FM-1 unplugged, firmware this page can't install
   over, or this page's own firmware failing its check. */
const UNIT = {
  stock: u => ['FM-1 connected: stock V15', 'It runs M-VAVE\'s stock firmware (' + u.identity + ').'],
  same: () => ['FM-1 connected: ' + NAME, 'It already runs the build on this page.'],
  update: u => ['FM-1 connected', 'It runs M-VAVE\'s Open firmware, Wren × FM-1 or another build of ' + NAME + ' (' + u.identity + ', build ' + String(u.build).slice(0, 16) + ').'],
  loader: () => ['FM-1 in update mode', 'A firmware write didn\'t finish, and the FM-1 is waiting for the rest.'],
  unknown: u => ['FM-1 connected: other firmware', 'It runs ' + u.identity + ', which this page doesn\'t install over. The way back can try stock V15.'],
  v16: () => ['FM-1 connected: stock V16', 'It runs M-VAVE\'s newer stock firmware. Frank goes on over V15 and hasn\'t been tried with V16. Read V15 and V16 in step 3 before you change anything.'],
};
/* V16 is treated as any firmware this page doesn't install over, but it's named for what it is. */
const wording = u => u.kind === 'unknown' && u.identity === V16 ? 'v16' : u.kind;
const HOW = 'Plug the FM-1 in by USB, switch it on, press Connect FM-1, and allow MIDI if Chrome asks.';
function device(state, note, look) {
  const st = $('st'), n = $('note'), c = $('connect');
  $('devState').textContent = state;
  $('devNote').textContent = note;
  st.className = 'st' + (look.st ? ' ' + look.st : '');
  st.title = state;
  n.className = 'note ' + look.note + (look.bad ? ' bad' : '');
  $('devNote').className = look.note === 'words' ? '' : 'vh';
  const on = look.button === 'crt';
  c.className = 'btn2 ' + (on ? 'crt' : 'ink');
  c.firstChild.textContent = look.label || (on ? 'Connected' : 'Connect FM-1');
  c.title = on ? 'Connect again' : '';
}
/* Each step's caption: what the FM-1 runs, as that step sees it. An update names this page's release, since
   an older saved copy of the page offers Update over a newer build too, which would take the FM-1 back to
   the page's own (punch list 12, 2026-11-09). RELEASE is what page/build.py set in the firmware's facts. */
const RELEASE = $('fwRelease').textContent.trim();
const INSTALL_NOTE = {
  stock: ['Stock V15', 'The first install goes through M-VAVE\'s force flash'],
  update: ['Update', 'Installs ' + NAME + ' ' + RELEASE + ' over the build on the FM-1'],
  same: ['Installed', 'This FM-1 already runs this build of Frank. There\'s nothing to install'],
  loader: ['Update mode', 'A firmware write didn\'t finish. If it was Frank\'s install or update, Install Frank finishes it. After anything else, restore V15 first (The way back)'],
  cut: ['Update mode', 'A V15 restore didn\'t finish. Restore original V15 finishes it (The way back), then Frank can go on'],
  unknown: ['Other firmware', 'Coming from someone else\'s custom firmware? Go back to stock V15 first (The way back), then install Frank'],
  v16: ['Stock V16', 'Frank installs over stock V15, and going from V16 to V15 hasn\'t been tried here. Read V15 and V16'],
};
const BACKUP_NOTE = {
  stock: ['Stock V15', 'Nothing on a stock FM-1 can be saved from here'],
  update: ['Back up', 'Nothing on the FM-1 changes'],
  same: ['Back up', 'Nothing on the FM-1 changes'],
  loader: ['Update mode', 'Nothing can be read until the write finishes (step 3 if it was Frank\'s install or update, The way back if not)'],
  unknown: ['Other firmware', 'Only Frank and M-VAVE\'s Open firmware can send their kits and project'],
  v16: ['Stock V16', 'This page can\'t save anything from a stock FM-1'],
};
const RESTORE_NOTE = {
  stock: ['Stock V15', 'It already runs V15. Restoring puts its 128 factory voices back'],
  same: ['Frank', 'Restoring puts stock V15 back and erases its kits and projects'],
  update: ['Open or Frank', 'Restoring puts stock V15 back and erases its kits and projects'],
  loader: ['Update mode', 'Restoring puts stock V15 back and erases its kits and projects'],
  unknown: ['Other firmware', 'Restoring tries M-VAVE\'s force flash, which needs that firmware to speak M-VAVE\'s update protocol'],
  v16: ['Stock V16', 'Going from V16 to V15 hasn\'t been tried here, and this page can\'t put V16 back'],
};
const NOMIDI = 'Installing and backing up need Chrome on a Mac or PC. The steps on this page read fine anywhere.';
/* What a step's picture shows of the FM-1: on, lit, Frank's lanes, the cable running. */
function picture(fig, area) {
  const live = !!unit && unit.kind !== 'unknown', run = !!JOB[area] && writing;
  fig.classList.toggle('on', live || run);
  fig.classList.toggle('lit', live && unit.kind !== 'loader' && !run);
  fig.classList.toggle('gen', live && unit.kind === 'same' && !run);
  fig.classList.toggle('run', run);
}
function render() {
  for (const area of ['i', 'r']) if (asked[area] && asked[area] !== unit) closeConfirms();
  const c = $('connect'), ok = midiOk();
  $('top').classList.toggle('nomidi', !ok);
  c.hidden = !ok;
  if (!ok) device('This browser can\'t install Frank', NOMIDI, {note: 'how'});
  else {
    c.disabled = busy || !basis();
    if (connecting) device('Connecting...', 'Allow MIDI if Chrome asks. Keep the FM-1 plugged in.', {st: 'busy', note: 'how', label: 'Connecting'});
    else if (connectError) device('Couldn\'t connect', connectError.what + ' ' + connectError.next + (connectError.details ? ' ' + connectError.details : ''), {st: 'bad', note: 'words', bad: true});
    else if (unplugged) device('FM-1 unplugged', 'Plug it back in and connect again.', {st: 'bad', note: 'words', bad: true});
    else if (unit) {
      const [s, n] = UNIT[wording(unit)](unit);
      device(s, n, {st: 'on' + (unit.kind === 'loader' ? ' dark' : unit.kind === 'unknown' ? ' alien' : ''), note: unit.kind === 'unknown' ? 'words' : 'hatch', bad: unit.kind === 'unknown', button: 'crt'});
    }
    else if (fwError && stockError) device('FM-1 not connected', 'The page can\'t connect: its firmware failed its check (step 3).', {note: 'words', bad: true});
    else if (fwError && stockPkg) device('FM-1 not connected', 'Frank\'s firmware on this page failed its check (step 3), so it can\'t install Frank. The way back still works.', {note: 'words', bad: true});
    else if (!basis()) device('FM-1 not connected', 'Checking this page\'s firmware first.', {note: 'how'});
    else device('FM-1 not connected', HOW, {note: 'how'});
  }
  const away = !ok ? 'Needs Chrome on a Mac or PC' : 'Connect the FM-1 at the top of the page';
  // The firmware this page carries: its release (page/build.py fills it from app/screen.c, the release the
  // FX screen's last line shows) is in the page, and its build id comes from the package.
  if (FW && FW.package) {
    $('fwBuild').textContent = String(FW.package.build_id || '').slice(0, 16);
    $('fwBuild').title = String(FW.package.build_id || '');
  }
  const f = fwError ? adviceFor(fwError) : stockError ? adviceFor(stockError) : null;
  $('fwState').textContent = f ? f.what + ' ' + f.next : pkg && stockPkg ? 'Checked in this browser: the firmware, its updater and the stock V15 image pass M-VAVE\'s own checks.' : 'Checking the firmware on this page...';
  $('fwSq').className = 'sq' + (f ? ' r' : pkg && stockPkg ? ' g' : '');
  // Back up.
  const canB = canBackup();
  $('bFig').classList.toggle('on', canB);
  /* While KB × FM-1 is in a transfer, each step's caption, under its buttons, says so (assembleBusy). */
  const wait = assembleWhy(), waiting = wait ? ['KB × FM-1', wait] : null;
  $('backupKits').disabled = $('backupProject').disabled = busy || !canB || !!wait;
  for (const [id, label] of [['backupKits', 'Back up the kits'], ['backupProject', 'Back up the project']])
    if (!$(id).classList.contains('reading')) $(id).querySelector('span').textContent = label;
  $('bCancel').hidden = !abort;
  const bc = JOB.b || waiting || bNote || (unit ? BACKUP_NOTE[wording(unit)] : ['Back up', away]);
  caption('bCap', bc[0], bc[1], bc === bNote);
  // Install.
  renderColors();
  picture($('iFig'), 'i');
  if (!JOB.i) $('install').querySelector('span').textContent = 'Install Frank';
  $('install').disabled = !canInstall() || !$('iConfirm').hidden;
  $('iBacked').disabled = busy;
  // Stock V15 can't be backed up from here (step 2 says so), so its box doesn't ask for a backup (punch list 11).
  $('iBackedText').textContent = unit && /^(stock|v16)$/.test(wording(unit)) ? 'I\'ve saved what I can (step 2)' : 'I\'ve backed up (step 2)';
  $('iGo').hidden = !$('iConfirm').hidden;
  const ic = JOB.i || waiting || (!pkg && fwError ? ['Firmware', adviceFor(fwError).what.replace(/\.$/, '')] : unit ? INSTALL_NOTE[unit.kind === 'loader' && v15Cut ? 'cut' : wording(unit)] : ['Install', away]);
  caption('iCap', ic[0], ic[1], !JOB.i && !!unit && unit.kind === 'same');
  // The way back.
  picture($('rFig'), 'r');
  if (!JOB.r) $('restore').querySelector('span').textContent = unit && unit.kind === 'stock' ? 'Restore the factory voices' : 'Restore original V15';
  $('restore').disabled = !canRestore() || !$('rConfirm').hidden;
  $('rBacked').disabled = busy;
  $('rGo').hidden = !$('rConfirm').hidden;
  const rc = JOB.r || waiting || (unit ? RESTORE_NOTE[wording(unit)] : ['The way back', away]);
  caption('rCap', rc[0], rc[1], false);
}

/* ---------------------------------------------------------------- Play
   Every move on the FM-1 as a step, one example each: open one and it plays on the faceplate, a move at a
   time, with numbered squares as an IKEA sheet has them. A ring points at a button, then the button goes down
   and up once, as the ring leaves it: a press looks like one press. Twice goes down twice (its x2 above the
   button), a tap four times, a hold goes down and stays, and a turn swings the knob's pointer once, with an
   arc. A move away from the FM-1 (k "do") is a card over the faceplate, in a drawing and a few words. Only the
   move in progress shows: 1.3 s a move on steps of one or two moves, and on longer ones 1.3 s for the press
   that opens the screen and 3.75 s for every move after it, with a key still held or left on lit. As each
   move lands, the FM-1's own screen, drawn by tools/screens/play.sh, changes to what it shows after it, and
   what changed flashes in a white box. It loops until another step opens, and runs only while Play shows.
   Where a browser asks for less motion the moves still follow each other, or only the last would show, with
   nothing swinging or blinking (the style's reduced-motion rule).
   Every move is one the firmware was really sent: page/test/play/moves.txt, written by tools/screens/play.c.
   The steps began as the approved mockup's (mockups/tecmo-look/generate-play.html); the ones without Frank and
   for recording were added 2026-12-29. Each screen is named for its
   PNG in page/img/play, which page/build.py inlines as SHOTS. The last step records his notes: page/build.py
   leaves it out, with every line of the page marked data-midi, around a firmware that sends none. */
const STEPS = [{"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "presets", "k": "turn", "img": "gen-groove", "box": [[5, 27, 232, 40]], "n": null}], "cap": "GEN · <b>PRESETS picks the groove</b>", "fx": false, "slow": false}, {"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "algorithm", "k": "turn", "img": "gen-feel", "box": [[5, 166, 118, 20]], "n": null}], "cap": "GEN · <b>ALGORITHM sets the Feel</b>", "fx": false, "slow": false}, {"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "select", "k": "turn", "img": "gen-tempo", "box": [[5, 1, 78, 25]], "n": null}], "cap": "GEN · <b>SELECT sets the tempo</b>", "fx": false, "slow": false}, {"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "k1", "k": "turn", "img": "gen-take1", "box": [[5, 27, 232, 20], [4, 187, 58, 48]], "n": null}, {"c": "k2", "k": "turn", "img": "gen-take2", "box": [[5, 27, 232, 20], [62, 187, 58, 48]], "n": null}, {"c": "k3", "k": "turn", "img": "gen-take3", "box": [[5, 27, 232, 20], [120, 187, 58, 48]], "n": null}, {"c": "k4", "k": "turn", "img": "gen-take4", "box": [[5, 27, 232, 20], [178, 187, 60, 48]], "n": null}], "cap": "GEN · <b>K1 to K4: the kick, snare, hats and ghosts takes</b>", "fx": false, "slow": false}, {"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "octp", "k": "press", "img": "gen-dens0", "box": [[4, 187, 234, 48]], "n": null}, {"c": "k1", "k": "turn", "img": "gen-dens1", "box": [[5, 27, 232, 20], [4, 187, 58, 48]], "n": null}, {"c": "k2", "k": "turn", "img": "gen-dens2", "box": [[5, 27, 232, 20], [62, 187, 58, 48]], "n": null}, {"c": "k3", "k": "turn", "img": "gen-dens3", "box": [[5, 27, 232, 20], [120, 187, 58, 48]], "n": null}, {"c": "k4", "k": "turn", "img": "gen-dens4", "box": [[5, 27, 232, 20], [178, 187, 60, 48]], "n": null}], "cap": "GEN · <b>OCT+ turns K1 to K4 to densities, OCT- back</b>", "fx": false, "slow": false}, {"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "mkick", "k": "press", "img": "gen-mute1", "box": [[5, 72, 232, 20], [4, 187, 58, 48]], "n": null}, {"c": "msnare", "k": "press", "img": "gen-mute2", "box": [[5, 94, 232, 20], [62, 187, 58, 48]], "n": null}, {"c": "mhats", "k": "press", "img": "gen-mute3", "box": [[5, 116, 232, 20], [120, 187, 58, 48]], "n": null}, {"c": "mghosts", "k": "press", "img": "gen-mute4", "box": [[5, 138, 232, 20], [178, 187, 60, 48]], "n": null}], "cap": "GEN · <b>The MUTE keys mute the kick, snare, hats and ghosts</b>", "fx": false, "slow": false}, {"start": "kit-sdx", "f": [{"c": "edit", "k": "press", "n": null}, {"c": "presets", "k": "turn", "img": "kit-cr78", "box": [[5, 25, 230, 24]], "n": null}], "cap": "KIT · <b>PRESETS steps through your kits, then the 808</b>", "fx": false, "slow": false}, {"start": "kit-snare", "f": [{"c": "edit", "k": "press", "n": null}, {"c": "select", "k": "turn", "img": "kit-ghsnare", "box": [[0, 99, 237, 18]], "n": null}], "cap": "KIT · <b>SELECT, or a part key, picks the part</b>", "fx": false, "slow": false}, {"start": "kit-ghsnare", "f": [{"c": "edit", "k": "press", "n": null}, {"c": "k1", "k": "turn", "img": "kit-tune", "box": [[0, 99, 237, 18], [4, 187, 58, 48]], "n": null}, {"c": "k2", "k": "left", "img": "kit-level", "box": [[0, 99, 237, 18], [62, 187, 58, 48]], "n": null}, {"c": "k3", "k": "left", "img": "kit-len", "box": [[0, 99, 237, 18], [120, 187, 58, 48]], "n": null}, {"c": "k4", "k": "turn", "img": "kit-pan", "box": [[0, 82, 237, 35], [178, 187, 60, 48]], "n": null}], "cap": "KIT · <b>K1 to K4: tune, level, length and the track's pan</b>", "fx": false, "slow": false}, {"start": "kit-pan", "f": [{"c": "edit", "k": "press", "n": null}, {"c": "octp", "k": "press", "img": "kit-sends", "box": [[4, 187, 234, 48]], "n": null}, {"c": "k1", "k": "turn", "img": "kit-rev", "box": [[0, 82, 237, 35], [4, 187, 58, 48]], "n": null}, {"c": "k2", "k": "turn", "img": "kit-dly", "box": [[0, 82, 237, 35], [62, 187, 58, 48]], "n": null}, {"c": "k3", "k": "turn", "img": "kit-choke", "box": [[0, 99, 237, 18], [120, 187, 58, 48]], "n": null}], "cap": "KIT · <b>OCT+: the track's reverb and delay sends, the part's choke</b>", "fx": false, "slow": false}, {"start": "kit-edited", "f": [{"c": "edit", "k": "press", "n": null}, {"c": "glo", "k": "twice", "img": "kit-reset", "box": [[5, 25, 230, 24]], "n": null}], "cap": "KIT · <b>GLO twice resets it, twice again undoes it</b>", "fx": false, "slow": false}, {"start": "fx", "f": [{"c": "fx", "k": "press", "n": null}, {"c": "k1", "k": "turn", "img": "fx-rev", "box": [[5, 47, 232, 19], [4, 187, 58, 48]], "n": null}, {"c": "k2", "k": "turn", "img": "fx-dly", "box": [[5, 64, 232, 19], [62, 187, 58, 48]], "n": null}, {"c": "k3", "k": "turn", "img": "fx-fdbk", "box": [[5, 81, 232, 19], [120, 187, 58, 48]], "n": null}, {"c": "k4", "k": "turn", "img": "fx-return", "box": [[5, 98, 232, 19], [178, 187, 60, 48]], "n": null}], "cap": "FX · <b>K1 to K4: reverb time, delay time, feedback, return</b>", "fx": false, "slow": false}, {"start": "fx", "f": [{"c": "fx", "k": "press", "n": null}, {"c": "select", "k": "left", "img": "fx-sync", "box": [[5, 115, 232, 19]], "n": null}], "cap": "FX · <b>SELECT turns delay sync on and off</b>", "fx": false, "slow": false}, {"start": "fx", "f": [{"c": "fx", "k": "press", "n": null}, {"c": "algorithm", "k": "turn", "img": "fx-clock", "box": [[5, 132, 232, 19]], "n": null}], "cap": "FX · <b>ALGORITHM right, and an app's MIDI clock starts and stops Frank, even after a night switched off. Left, and PLAY does</b>", "fx": false, "slow": false}, {"start": "fx", "f": [{"c": "fx", "k": "press", "n": null}, {"c": "presets", "k": "turn", "img": "fx-timing", "box": [[5, 149, 232, 19]], "n": null}], "cap": "FX · <b>PRESETS sets Frank's Timing</b>", "fx": false, "slow": false}, {"start": "gen-stopped", "f": [{"c": "play", "k": "press", "img": "gen-playing", "box": [[84, 3, 16, 20], [70, 71, 168, 88]], "n": null}, {"c": "play", "k": "press", "img": "gen-stopped", "box": [[84, 3, 16, 20], [70, 71, 168, 88]], "n": null}], "cap": "Every screen · <b>PLAY starts Frank from the loop's first beat, and stops him</b>", "fx": false, "slow": false}, {"start": "gen-stopped", "f": [{"c": "seq", "k": "tap", "img": "gen-tap", "box": [[5, 1, 78, 25], [5, 27, 232, 20]], "n": null}], "cap": "Every screen · <b>SEQ taps the tempo</b>", "fx": false, "slow": false}, {"start": "gen-unsaved", "f": [{"c": "save", "k": "press", "img": "gen-saved", "box": [[5, 27, 232, 20]], "n": null}], "cap": "Every screen · <b>SAVE saves</b>", "fx": false, "slow": false}, {"start": "kit-keys", "f": [{"c": "kick", "k": "press", "img": "kit-key1", "box": [[0, 48, 237, 18]], "n": null}, {"c": "ghkick", "k": "press", "img": "kit-key2", "box": [[0, 65, 237, 18]], "n": null}, {"c": "snare", "k": "press", "img": "kit-key3", "box": [[0, 82, 237, 18]], "n": null}, {"c": "ghsnare", "k": "press", "img": "kit-key4", "box": [[0, 99, 237, 18]], "n": null}, {"c": "clhat", "k": "press", "img": "kit-key5", "box": [[0, 116, 237, 18]], "n": null}, {"c": "ophat", "k": "press", "img": "kit-key6", "box": [[0, 133, 237, 18]], "n": null}, {"c": "pdhat", "k": "press", "img": "kit-key7", "box": [[0, 150, 237, 18]], "n": null}, {"c": "extra", "k": "press", "img": "kit-key8", "box": [[0, 167, 237, 18]], "n": null}], "cap": "Every screen · <b>The part keys play the kit on any screen; on KIT each picks its row</b>", "fx": false, "slow": false}, {"start": "gen-fx", "f": [{"c": "fx2", "k": "hold", "img": "gen-fx02", "cap": "#2 DELAY · <b>Repeats that ring on after you let go, in four characters</b>", "n": "2"}, {"c": "fx3", "k": "hold", "img": "gen-fx03", "cap": "#3 LOOP 1/8 · <b>Repeats the next 1/8 until you let go</b>", "n": "3"}, {"c": "fx4", "k": "hold", "img": "gen-fx04", "cap": "#4 ROLL · <b>A roll that builds over a bar; K3 picks it, or Flam</b>", "n": "4"}, {"c": "fx5", "k": "hold", "img": "gen-fx05", "cap": "#5 SPIN · <b>Stutters each 8th and turns the beat around you</b>", "n": "5"}, {"c": "fx6", "k": "hold", "img": "gen-fx06", "cap": "#6 LOW-PASS · <b>Sweeps the highs away over a beat</b>", "n": "6"}, {"c": "fx7", "k": "hold", "img": "gen-fx07", "cap": "#7 ECHO · <b>Clean repeats that ring on after you let go</b>", "n": "7"}, {"c": "fx8", "k": "hold", "img": "gen-fx08", "box": [[70, 71, 168, 88]], "cap": "#8 FILL · <b>Busier drums; K3 also has Strip, Drop, Cut, Half-time, Repeats</b>", "n": "8"}, {"c": "fx9", "k": "hold", "img": "gen-fx09", "cap": "#9 HIGH-PASS · <b>Sweeps the lows away over a beat</b>", "n": "9"}, {"c": "fx10", "k": "hold", "img": "gen-fx10", "cap": "#10 CASSETTE · <b>Tape warble, saturation and softened highs</b>", "n": "10"}, {"c": "fx11", "k": "hold", "img": "gen-fx11", "cap": "#11 BITCRUSH · <b>Grit, from light to heavy</b>", "n": "11"}, {"c": "fx12", "k": "hold", "img": "gen-fx12", "cap": "#12 PHASER · <b>A sweep locked to the beat</b>", "n": "12"}, {"c": "fx13", "k": "hold", "img": "gen-fx13", "cap": "#13 TAPE STOP · <b>Slows the beat to a stop</b>", "n": "13"}, {"c": "fx14", "k": "hold", "img": "gen-fx14", "cap": "#14 PITCH DOWN · <b>Steps the kit down a semitone at a time</b>", "n": "14"}, {"c": "fx15", "k": "hold", "img": "gen-fx15", "cap": "#15 PITCH UP · <b>Steps the kit up a semitone at a time</b>", "n": "15"}], "cap": "Punch-in FX · <b>Hold an effect key: it plays while the key is down</b>", "fx": true, "slow": true}, {"start": "gen-fx", "f": [{"c": "hold", "k": "hold", "n": null}, {"c": "fx12", "k": "press", "after": {"open": ["fx12"]}, "n": null}, {"c": "fx10", "k": "press", "after": {"open": ["fx10"]}, "n": null}, {"c": "fx7", "k": "press", "img": "gen-stacked", "after": {"open": ["fx7"], "close": ["hold"]}, "n": null}], "cap": "Punch-in FX · <b>Effects pressed while #1 HOLD is down stay on, stacked; HOLD alone clears them</b>", "fx": true, "slow": false}, {"start": "gen-fx", "f": [{"c": "fx11", "k": "hold", "n": null}, {"c": "k4", "k": "turn", "img": "gen-crush", "box": [[5, 27, 232, 20]], "n": null}], "cap": "Punch-in FX · <b>While an effect is held, K4 sets how much</b>", "fx": true, "slow": false}, {"start": "gen-fx", "f": [{"c": "fx5", "k": "hold", "n": null}, {"c": "k3", "k": "turn", "img": "gen-spin", "box": [[5, 27, 232, 20]], "n": null}], "cap": "Punch-in FX · <b>While an effect is held, K3 picks its option</b>", "fx": true, "slow": false}, {"start": "fx-wet", "f": [{"c": "fx", "k": "press", "n": null}, {"c": "glo", "k": "twice", "img": "fx-wet-reset", "box": [[5, 27, 232, 20]], "n": null}], "cap": "Punch-in FX · <b>GLO twice on GEN or FX resets every amount and option, twice again undoes it</b>", "fx": true, "slow": false}, {"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "arp", "k": "press", "img": "gen-random", "box": [[5, 27, 232, 40]], "n": null}], "cap": "GEN · <b>ARP jumps to a random groove</b>", "fx": false, "slow": false}, {"start": "gen", "f": [{"c": "home", "k": "press", "n": null}, {"c": "lfo", "k": "press", "img": "gen-jump", "box": [[5, 27, 232, 40]], "n": null}, {"c": "env", "k": "press", "img": "gen", "box": [[5, 27, 232, 40]], "n": null}], "cap": "GEN · <b>LFO jumps 10 grooves on, ENV 10 back</b>", "fx": false, "slow": false}, {"start": "gen-playing", "f": [{"c": "play", "k": "press", "n": null, "img": "gen-stopped", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}, {"c": "kick", "k": "press", "n": null}, {"c": "clhat", "k": "press", "n": null}, {"c": "snare", "k": "press", "n": null}, {"c": "play", "k": "press", "n": null, "img": "gen-playing", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}], "cap": "Every screen · <b>With Frank playing, PLAY stops him. The part keys are yours, with him or without</b>", "fx": false, "slow": false}, {"start": "gen-playing", "f": [{"c": "home", "k": "press", "n": null}, {"c": "mkick", "k": "press", "n": null, "img": "gen-own", "box": [[5, 72, 232, 20], [4, 187, 58, 48]]}, {"c": "kick", "k": "press", "n": null}, {"c": "mkick", "k": "press", "n": null, "img": "gen-playing", "box": [[5, 72, 232, 20], [4, 187, 58, 48]]}], "cap": "GEN · <b>With Frank playing, mute his kick and play your own while he keeps the rest</b>", "fx": false, "slow": false}, {"start": "gen-stopped", "f": [{"c": null, "k": "do", "pic": "usb", "t": ["Connect the FM-1 to the", "computer by USB-C"], "n": null}, {"c": null, "k": "do", "pic": "plug", "t": ["Put a headphone plug in", "the jack. The FM-1's", "speaker goes quiet"], "n": null}, {"c": null, "k": "do", "pic": "in", "t": ["In your music app, record", "from USB-Audio, in stereo,", "with input monitoring on"], "n": null}, {"c": "home", "k": "press", "n": null}, {"c": null, "k": "do", "pic": "bpm", "t": ["Set the app to the tempo", "on Frank's GEN screen"], "n": null}, {"c": null, "k": "do", "pic": "rec", "t": ["Start recording in the app"], "n": null}, {"c": "play", "k": "press", "n": null, "img": "gen-playing", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}, {"c": "play", "k": "press", "n": null, "img": "gen-stopped", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}, {"c": null, "k": "do", "pic": "stop", "t": ["Stop the app. The take is", "Frank, as you heard him"], "n": null}, {"c": null, "k": "do", "pic": "unplug", "t": ["Take the plug out and turn", "input monitoring off. The", "FM-1's speaker is back"], "n": null}], "cap": "Record · <b>With Frank stopped, start the app and then him. USB carries all he plays, in stereo</b>", "fx": false, "slow": false}, {"start": "gen-stopped", "f": [{"c": null, "k": "do", "pic": "jack", "t": ["Run a stereo cable from the", "3.5 mm jack to a line input.", "The FM-1's speaker goes quiet"], "n": null}, {"c": null, "k": "do", "pic": "jrec", "t": ["Start recording there,", "and listen there too"], "n": null}, {"c": "play", "k": "press", "n": null, "img": "gen-playing", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}, {"c": "play", "k": "press", "n": null, "img": "gen-stopped", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}, {"c": null, "k": "do", "pic": "jstop", "t": ["Stop the recording"], "n": null}, {"c": null, "k": "do", "pic": "unplug", "t": ["Unplug the cable. The FM-1's", "speaker is back"], "n": null}], "cap": "Record · <b>With Frank stopped, start the recorder and then him</b>", "fx": false, "slow": false}, {"start": "gen-stopped", "f": [{"c": null, "k": "do", "pic": "play", "t": ["Play the take back in the app,", "on the computer's speakers"], "n": null}, {"c": "kick", "k": "press", "n": null}, {"c": "clhat", "k": "press", "n": null}, {"c": "snare", "k": "press", "n": null}, {"c": null, "k": "do", "pic": "stop", "t": ["Stop the app"], "n": null}, {"c": "play", "k": "press", "n": null, "img": "gen-playing", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}], "cap": "Record · <b>With Frank stopped, the take plays his part and you play yours. PLAY brings him back</b>", "fx": false, "slow": false}, {"start": "fx", "f": [{"c": null, "k": "do", "pic": "usb", "t": ["Connect the FM-1 to the", "computer by USB-C"], "n": null}, {"c": null, "k": "do", "pic": "in", "t": ["In Logic, open File, Project", "Settings, Synchronization,", "and its MIDI tab"], "n": null}, {"c": null, "k": "do", "pic": "in", "t": ["Pick FM1 Community as the", "destination, and tick Clock"], "n": null}, {"c": "fx", "k": "press", "n": null}, {"c": "algorithm", "k": "turn", "img": "fx-clock", "box": [[5, 132, 232, 19]], "n": null}, {"c": null, "k": "do", "pic": "play", "t": ["Press Play in Logic. Frank", "starts, at Logic's tempo"], "n": null}, {"c": null, "k": "do", "pic": "stop", "t": ["Stop Logic. Frank stops", "with it"], "n": null}, {"c": "algorithm", "k": "left", "img": "fx", "box": [[5, 132, 232, 19]], "n": null}], "cap": "Record · <b>With Frank stopped, turn ALGORITHM right. Logic starts him, sets his tempo and stops him. Leave PLAY alone</b>", "fx": false, "slow": false}, {"start": "gen", "f": [{"c": "sel", "k": "twice", "img": "gen-over", "box": [[5, 27, 232, 132], [5, 165, 232, 20]], "n": null}], "cap": "Every screen · <b>SEL twice gives a random groove and puts the rest of Frank back to the start</b>", "fx": false, "slow": false}, {"start": "gen-stopped", "f": [{"c": null, "k": "do", "pic": "usb", "t": ["Connect the FM-1 to the", "computer by USB-C"], "n": null}, {"c": null, "k": "do", "pic": "in", "t": ["Put a drum kit on a track,", "with FM1 Community as its", "MIDI input"], "n": null}, {"c": null, "k": "do", "pic": "in", "t": ["Match the kit to his notes:", "kick 40, snare 41,", "closed hat 42, open hat 43"], "n": null}, {"c": null, "k": "do", "pic": "in", "t": ["Then the quieter ones:", "ghost kick 36, ghost snare 44,", "pedal hat 38"], "n": null}, {"c": "home", "k": "press", "n": null}, {"c": null, "k": "do", "pic": "bpm", "t": ["Set the app to the tempo", "on Frank's GEN screen"], "n": null}, {"c": null, "k": "do", "pic": "rec", "t": ["Start recording in the app"], "n": null}, {"c": "play", "k": "press", "n": null, "img": "gen-playing", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}, {"c": "play", "k": "press", "n": null, "img": "gen-stopped", "box": [[84, 3, 16, 20], [70, 71, 168, 88]]}, {"c": null, "k": "do", "pic": "stop", "t": ["Stop the app. Frank's part is", "notes you can edit"], "n": null}], "cap": "Record · <b>With Frank stopped, start the app and then him. Only his notes are recorded</b>", "fx": false, "slow": false}], GEO = {"master": ["knob", 105, 100], "select": ["knob", 215, 100], "presets": ["knob", 105, 205], "algorithm": ["knob", 215, 205], "k1": ["knob", 610, 100], "k2": ["knob", 714, 100], "k3": ["knob", 818, 100], "k4": ["knob", 922, 100], "octm": ["btn", 60, 258, 90, 34], "octp": ["btn", 170, 258, 90, 34], "fx": ["btn", 582, 174, 54, 48], "sel": ["btn", 645, 174, 54, 48], "env": ["btn", 708, 174, 54, 48], "lfo": ["btn", 771, 174, 54, 48], "edit": ["btn", 834, 174, 54, 48], "glo": ["btn", 897, 174, 54, 48], "home": ["btn", 582, 236, 54, 48], "save": ["btn", 645, 236, 54, 48], "arp": ["btn", 708, 236, 54, 48], "seq": ["btn", 771, 236, 54, 48], "play": ["btn", 834, 236, 54, 48], "rec": ["btn", 897, 236, 54, 48], "kick": ["btn", 45.0, 455, 40, 110], "mkick": ["btn", 75, 347, 38, 95], "ghkick": ["btn", 103.0, 455, 40, 110], "msnare": ["btn", 133, 347, 38, 95], "snare": ["btn", 161.0, 455, 40, 110], "mhats": ["btn", 191, 347, 38, 95], "ghsnare": ["btn", 219.0, 455, 40, 110], "clhat": ["btn", 277.0, 455, 40, 110], "mghosts": ["btn", 307, 347, 38, 95], "ophat": ["btn", 335.0, 455, 40, 110], "hold": ["btn", 365, 347, 38, 95], "pdhat": ["btn", 393.0, 455, 40, 110], "extra": ["btn", 451.0, 455, 40, 110], "fx2": ["btn", 481, 347, 38, 95], "fx3": ["btn", 509.0, 455, 40, 110], "fx4": ["btn", 539, 347, 38, 95], "fx5": ["btn", 567.0, 455, 40, 110], "fx6": ["btn", 597, 347, 38, 95], "fx7": ["btn", 625.0, 455, 40, 110], "fx8": ["btn", 683.0, 455, 40, 110], "fx9": ["btn", 713, 347, 38, 95], "fx10": ["btn", 741.0, 455, 40, 110], "fx11": ["btn", 771, 347, 38, 95], "fx12": ["btn", 799.0, 455, 40, 110], "fx13": ["btn", 857.0, 455, 40, 110], "fx14": ["btn", 887, 347, 38, 95], "fx15": ["btn", 915.0, 455, 40, 110]}, FXKEYS = ["hold", "fx2", "fx3", "fx4", "fx5", "fx6", "fx7", "fx8", "fx9", "fx10", "fx11", "fx12", "fx13", "fx14", "fx15"];
let playOn = false, playWired = false, playTimers = [], playStep = -1;
function playStop() { playOn = false; playTimers.forEach(clearTimeout); playTimers = []; }
function playStart() {
  if (playOn) return;
  playOn = true;
  const rolls = [...document.querySelectorAll('#p-play .playlist details')];
  if (!playWired) {
    playWired = true;
    /* What the reader has in view, kept as they scroll, so a window that changes shape puts back only that. */
    const openOne = () => rolls.find(x => x.open);
    let turned = 0, inSight = false;
    const look = () => { if (!turned) { const dd = openOne(); inSight = !!dd && playSeen(dd); } };
    rolls.forEach(dd => dd.addEventListener('toggle', () => { if (!playOn) return; playOpen(rolls); if (dd.open) playInView(dd); look(); }));
    rolls[0].open = true;
    /* The list's own scrolling, the keyboard's too, stops below the drawing; and a window turned or resized
       keeps the open item in view if it was. A phone's address bar coming and going is a resize too, and a reader
       who has scrolled on to the rest of the list stays where they are. */
    const fig = $('fpFig'), size = () => { fig.parentNode.style.setProperty('--fig', fig.offsetHeight + 'px'); };
    new ResizeObserver(size).observe(fig); size();
    addEventListener('scroll', look, {passive: true});
    addEventListener('resize', () => {
      clearTimeout(turned);
      turned = setTimeout(() => { const dd = openOne(); if (playOn && dd && inSight && !playSeen(dd)) playInView(dd); turned = 0; look(); }, 150);
    });
  }
  playOpen(rolls);
}
/* The drawing follows whichever item is open. With none open, or a list with no moves, it rests. */
function playOpen(rolls) {
  const open = rolls.find(dd => dd.open), step = open && open.dataset.step;
  if (step === undefined) playRest();
  else if (playStep !== +step || !playTimers.length) play(+step);
}
/* Below 900 px the drawing rides at the top, and opening a move closes the one before, which can pull the new
   one up under it. So it's brought back to just below the drawing when it isn't whole in view. */
const playUnder = () => matchMedia('(max-width:900px)').matches ? Math.max(0, document.querySelector('#p-play .stepfig').getBoundingClientRect().bottom) : 0;
/* Its title can be read: below the drawing where that rides at the top, and above the window's foot. */
function playSeen(dd) {
  const r = dd.querySelector('summary').getBoundingClientRect();
  return r.height > 0 && r.top >= playUnder() - 1 && r.bottom <= innerHeight + 1;
}
function playInView(dd) {
  const fig = document.querySelector('#p-play .stepfig'), at = dd.getBoundingClientRect(), phone = matchMedia('(max-width:900px)').matches, under = phone ? fig.offsetHeight : 0;
  if (at.top >= under && (phone ? at.bottom : at.top + 48) <= innerHeight) return;     // beside the drawing, its title is enough
  window.scrollBy(0, at.top - under);
}
function playRest() {
  playTimers.forEach(clearTimeout); playTimers = []; playStep = -1;
  $('ov').replaceChildren(); $('boxes').replaceChildren();
  $('fpFig').querySelectorAll('.c').forEach(g => g.classList.remove('on', 'open', 'down', 'fxk'));
  $('fp').classList.remove('away');
  $('scr').setAttribute('href', SHOTS.gen);
  const list = document.querySelector('#p-play .playlist details[data-list][open]');
  $('fpCap').innerHTML = list ? esc(list.querySelector('summary').textContent) + ' · <b>Nothing to play here, only a list</b>' : 'GEN · <b>Open a move to watch it</b>';
}
const NS = 'http://www.w3.org/2000/svg';
function play(n) {
  const fig = $('fpFig'), ov = $('ov'), img = $('scr'), boxes = $('boxes'), cap = $('fpCap');
  const by = {}; fig.querySelectorAll('.c').forEach(g => { by[g.dataset.c] = g; });
  const shot = name => SHOTS[name] || '';
  const el = (name, attrs, parent) => { const e = document.createElementNS(NS, name); for (const k in attrs) e.setAttribute(k, attrs[k]); (parent || ov).appendChild(e); return e; };
  function setBoxes(list) {
    while (boxes.firstChild) boxes.removeChild(boxes.firstChild);
    (list || []).forEach(b => { el('rect', {'class': 'box blink', x: 300 + b[0], y: 52 + b[1], width: b[2], height: b[3], rx: 2}, boxes); });
  }
  /* A card for a move away from the FM-1: a computer or a recorder with what to do on it, and the words. */
  function card(f, i) {
    const grp = el('g', {'class': 'gs do'}), g = el('g', {'class': 'pic'}, grp), top = 312 - 22 * f.t.length - 70;
    const d = p => el('path', {d: p}, g), solid = p => el('path', {'class': 'solid', d: p}, g);
    el('rect', {'class': 'card', x: 140, y: 122, width: 720, height: 380, rx: 6}, g);
    const box = f.pic[0] === 'j', pic = box ? f.pic.slice(1) : f.pic;
    if (box) { d('M440 ' + top + 'h120v90h-120zM470 ' + (top + 55) + 'a12 12 0 1 0 .1 0zM530 ' + (top + 55) + 'a12 12 0 1 0 .1 0zM454 ' + (top + 20) + (pic === 'ack' ? 'h92' : 'h26M520 ' + (top + 20) + 'h26')); if (pic === 'ack') d('M440 ' + (top + 45) + 'h-60q-20 0 -20 20v25'); }
    else if (/plug$/.test(pic)) { const x = pic === 'plug' ? 0 : -60, y = top + 40, at = n => 'M' + (n + x) + ' ';
      d('M480 ' + top + 'h130v90h-130zM480 ' + y + 'h10v10h-10' + at(452) + y + 'h20v10h-20z' + at(456) + y + 'v10' + at(464) + y + 'v10' + at(412) + (top + 34) + 'h40v22h-40z'); }
    else {
      d('M430 ' + top + 'h140v84h-140zM410 ' + (top + 98) + 'h180l-14 -14h-152z');
      if (f.pic === 'usb') d('M410 ' + (top + 91) + 'h-60q-24 0 -24 -24v-20M306 ' + (top + 3) + 'h40v44h-40zM318 ' + (top + 14) + 'h16M318 ' + (top + 26) + 'h16');
    }
    const y = top + (box ? 20 : 42);
    if (pic === 'rec') solid(box ? 'M500 ' + (y - 11) + 'a11 11 0 1 0 .1 0z' : 'M500 ' + (y - 18) + 'a18 18 0 1 0 .1 0z');
    if (pic === 'stop') solid(box ? 'M490 ' + (y - 10) + 'h20v20h-20z' : 'M484 ' + (y - 16) + 'h32v32h-32z');
    if (f.pic === 'play') solid('M488 ' + (y - 20) + 'l32 20l-32 20z');
    if (f.pic === 'in') d('M500 ' + (y - 26) + 'v36M486 ' + (y - 4) + 'l14 14l14 -14M474 ' + (y + 24) + 'h52');
    if (f.pic === 'bpm') d('M484 ' + (y + 24) + 'l10 -48h12l10 48zM500 ' + (y + 10) + 'l16 -30');
    f.t.forEach((line, j) => { el('text', {'class': 'say', x: 500, y: top + 160 + j * 44, 'text-anchor': 'middle'}, g).textContent = line; });
    el('rect', {'class': 'n', x: 128, y: 110, width: 36, height: 36}, grp);
    el('text', {'class': 'big', x: 146, y: 135, 'text-anchor': 'middle'}, grp).textContent = String(i + 1);
    return grp;
  }
  function mark(f, i) {
    if (f.k === 'do') return card(f, i);
    const g = GEO[f.c], grp = el('g', {'class': 'gs ' + f.k}), m = f.k === 'left' ? -1 : 1;     // a left turn's arc is the right's mirror
    let x, y;
    if (g[0] === 'knob') {
      x = g[1] - 60; y = g[2] - 12;
      el('path', {'class': 'arc', d: 'M' + (g[1] - 19 * m) + ' ' + (g[2] + 22) + 'A29 29 0 1 ' + (m > 0 ? 1 : 0) + ' ' + (g[1] + 19 * m) + ' ' + (g[2] + 22)}, grp);
      el('path', {'class': 'arc', d: 'M' + (g[1] + 13 * m) + ' ' + (g[2] + 18) + 'L' + (g[1] + 19 * m) + ' ' + (g[2] + 22) + 'L' + (g[1] + 21 * m) + ' ' + (g[2] + 14)}, grp);
    } else {
      x = g[1] - 8; y = g[2] - 14;
      el('rect', {'class': 'ring', x: g[1] - 4, y: g[2] - 4, width: g[3] + 8, height: g[4] + 8, rx: 9}, grp);
    }
    el('rect', {'class': 'n', x, y, width: 24, height: 24}, grp);
    el('text', {x: x + 12, y: y + 17, 'text-anchor': 'middle'}, grp).textContent = f.n || String(i + 1);
    if (f.k === 'twice') el('text', {'class': 'x', x: g[1] + g[3] / 2 + 6, y: g[2] - 7, 'text-anchor': 'middle'}, grp).textContent = '×2';
    return grp;
  }
  const s = STEPS[n];
  playStep = n;
  playTimers.forEach(clearTimeout); playTimers = [];
  while (ov.firstChild) ov.removeChild(ov.firstChild);
  setBoxes(null);
  Object.keys(by).forEach(id => {
    const used = s.f.some(f => f.c === id);
    by[id].classList.toggle('on', used); by[id].classList.remove('open', 'down');
    by[id].classList.toggle('fxk', s.fx && FXKEYS.indexOf(id) >= 0 && !used);
  });
  const marks = s.f.map(mark), key = f => by[f.c] && by[f.c].classList;
  let lit = {};
  /* One press: down as the ring leaves it, then up, unless it's held. */
  function press(f, i, at, last) {
    playTimers.push(setTimeout(() => { marks[i].classList.add('hit'); key(f).add('open', 'down'); }, at));
    if (f.k === 'hold') return;
    playTimers.push(setTimeout(() => {
      key(f).remove('down'); if (!lit[f.c]) key(f).remove('open');
      marks[i].classList.remove('hit'); if (last) marks[i].classList.add('sent');
    }, at + (f.k === 'press' ? 400 : 200)));
  }
  function land(f) {
    if (f.img) img.setAttribute('href', shot(f.img));
    setBoxes(f.box);
    if (f.cap) cap.innerHTML = f.cap;
    if (f.after) {
      (f.after.open || []).forEach(id => { lit[id] = 1; by[id].classList.add('open'); });
      (f.after.close || []).forEach(id => {
        delete lit[id]; by[id].classList.remove('open', 'down');
        s.f.forEach((g, j) => { if (g.c === id) marks[j].classList.remove('go', 'done'); });
      });
    }
  }
  /* the move before goes quiet when the next starts, unless its key is still held down */
  function quiet(j) {
    const p = s.f[j], held = p.k === 'hold' && !s.slow;
    marks[j].classList.remove('go');
    if (held) marks[j].classList.add('done'); else marks[j].classList.remove('done');
    if (!held && p.c) { key(p).remove('down'); if (!lit[p.c]) key(p).remove('open'); }
  }
  const at = [], quick = [];
  let t = 0;
  s.f.forEach((f, i) => {
    quick.push(s.f.length <= 2 || i === 0 && ['home', 'edit', 'fx'].indexOf(f.c) >= 0);
    at.push(t); t += f.k === 'tap' ? 2600 : quick[i] ? 1300 : 3750;
  });
  const END = t, LOOP = END + 2400, landAt = i => at[i] + (s.f[i].k === 'tap' ? 2000 : quick[i] || s.slow ? 800 : 1400);
  (function cycle() {
    img.setAttribute('href', shot(s.start)); setBoxes(null); cap.innerHTML = s.cap; lit = {};
    marks.forEach((m, i) => { m.classList.remove('go', 'done', 'hit', 'sent'); if (s.f[i].c) key(s.f[i]).remove('open', 'down'); });
    s.f.forEach((f, i) => {
      playTimers.push(setTimeout(() => {
        if (i) quiet(i - 1);
        marks[i].classList.add('go'); $('fp').classList.toggle('away', f.k === 'do');
        if (/turn|left/.test(f.k)) { key(f).toggle('left', f.k === 'left'); key(f).add('open'); }
      }, at[i]));
      const hits = {press: [150], hold: [150], twice: [500, 100], tap: [1550, 1050, 550, 50]}[f.k] || [];
      hits.forEach((before, j) => press(f, i, landAt(i) - before, j === hits.length - 1));
      playTimers.push(setTimeout(() => land(f), landAt(i)));
    });
    playTimers.push(setTimeout(() => {
      const j = s.f.length - 1, l = s.f[j];
      marks[j].classList.remove('go'); marks[j].classList.add('done');
      if (l.c && (s.slow || l.k !== 'hold' && !lit[l.c])) key(l).remove('open', 'down');
      $('fp').classList.remove('away');
      if (s.slow) marks[j].classList.remove('done');
    }, END));
    playTimers.push(setTimeout(cycle, LOOP));
  })();
}

/* ---------------------------------------------------------------- wiring */
$('connect').onclick = connect;
$('backupKits').onclick = backupKits;
$('backupProject').onclick = backupProject;
$('bCancel').onclick = () => { if (abort) abort.abort(); };
$('install').onclick = askInstall;
$('restore').onclick = askRestore;
$('iBacked').onchange = $('rBacked').onchange = render;
/* Leaving mid-write can leave the FM-1 in update mode. */
window.addEventListener('beforeunload', e => { if (writing || busy) { e.preventDefault(); e.returnValue = ''; } });
/* A visitor who has ticked the steps so far lands on the first unticked one, then on Play. */
const firstOpen = TICKED.find(k => !done[k]);
go(PANELS[location.hash.slice(1)] ? location.hash.slice(1) : firstOpen || 'play');
assembleChanged();      // render(), and a look again when an KB × FM-1 note already here would go stale
loadFirmware();
