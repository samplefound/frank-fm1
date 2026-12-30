/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * KB × FM-1's preview grooves, written by tools/genpreview/run.sh from app/generate, the
 * FM-1's own Generate engine. Don't edit it here: run that again after any change to app/generate.
 * page/test/run.sh regenerates it and fails on any difference.
 *
 * One groove from each of the statistics' four sets, the lowest groove number from that set
 * that hits every pad the set writes, so the ghost notes and the funk set's pedal hat are heard.
 * Each plays as a new FM-1 starts Generate: the groove's own takes, every density As played, Feel
 * Mechanical, Timing 0, at 120 BPM. hits holds the player's hits before it routes them to the kit, as
 * tick, Generate pad, MIDI velocity, in the player's order; ticks are 960 to the quarter, from
 * the start of the 7680-tick loop. Statistics from the Groove MIDI Dataset (Google LLC, CC BY 4.0). */
globalThis.FM1Grooves = {tempo: 120, ticksPerQuarter: 960, loop: 7680, feel: 'Mechanical', grooves: [
  {number: 3, name: 'Quartz_Noodle', style: 'funk', hits: [2160,0,41, 5760,0,24, 960,2,105, 1920,2,83, 2880,2,90, 3600,2,69, 4320,2,93, 4800,2,103, 5760,2,88, 6720,2,104, 0,4,109, 480,4,103, 1680,4,88, 1920,4,98, 2400,4,103, 4320,4,91, 4560,4,86, 6240,4,104, 6960,4,98, 960,5,118, 2880,5,127, 4800,5,124, 6720,5,112, 0,6,100, 240,6,48, 720,6,53, 960,6,107, 1440,6,74, 1680,6,70, 1920,6,79, 2880,6,109, 3840,6,84, 4080,6,55, 4320,6,69, 4560,6,53, 5040,6,53, 6240,6,74, 6720,6,109, 6960,6,58, 7200,6,71, 1200,7,84, 0,8,17, 240,8,28, 2160,8,48, 2640,8,42, 3120,8,43, 5760,8,23, 6000,8,37, 7440,8,50]},
  {number: 12, name: 'Slick_Roller', style: 'hiphop', hits: [7200,0,14, 0,4,124, 1440,4,97, 1680,4,83, 1920,4,105, 4560,4,81, 5280,4,102, 5520,4,85, 960,5,127, 4800,5,127, 6720,5,127, 0,6,117, 240,6,46, 960,6,116, 1440,6,66, 1680,6,44, 2400,6,75, 2640,6,62, 3360,6,95, 3840,6,104, 4080,6,36, 4800,6,103, 5280,6,74, 5520,6,39, 5760,6,94, 6000,6,61, 6240,6,85, 6480,6,55, 6720,6,97, 480,7,108, 7440,8,27]},
  {number: 9, name: 'Lunar_Mosey', style: 'soul', hits: [3600,0,47, 0,4,122, 1680,4,84, 3120,4,119, 3840,4,108, 4320,4,116, 5760,4,100, 6240,4,110, 6960,4,118, 960,5,114, 2880,5,116, 5520,5,103, 6720,5,116, 0,6,84, 960,6,107, 1440,6,80, 1680,6,75, 2400,6,85, 2640,6,72, 2880,6,122, 3360,6,89, 3840,6,98, 4320,6,83, 4800,6,110, 5280,6,79, 5520,6,69, 5760,6,72, 6240,6,85, 6720,6,119, 7200,6,90, 480,7,99, 3600,7,67, 1200,8,17, 2400,8,17]},
  {number: 2, name: 'Broken_Jive', style: 'notebook', hits: [0,4,102, 1680,4,95, 3840,4,110, 5760,4,98, 7440,4,107, 960,5,110, 4800,5,112, 6720,5,102, 0,6,95, 480,6,103, 960,6,93, 1440,6,109, 1920,6,105, 2400,6,103, 2880,6,108, 3120,6,93, 3360,6,103, 3840,6,94, 4800,6,100, 5280,6,99, 5760,6,109, 6240,6,104, 6720,6,94, 1200,7,107, 3600,8,33, 5280,8,46, 5520,8,44, 6960,8,38]}
]};
