/* SPDX-License-Identifier: MIT
 * SEA5, the FM-1's sample codec, in JavaScript for Frank × FM-1's kit page.
 * Copyright (c) 2025 Dani Biró; modifications (c) 2026 M-VAVE; JavaScript port (c) 2026 Sample Found.
 *
 * A line-for-line port of M-VAVE's web/synth/sea_encode.h (the encoder their workbench runs on an
 * imported WAV), web/synth/sea_decode.c (their simulator's decoder) and the sample_dqt table in
 * web/synth/sample_metadata.inc, copied by script, never retyped. page/test/run.sh holds both
 * directions to those C files byte for byte. The unit's own decoder is in M-VAVE's closed engine.
 *
 * Every product below stays under 2^53, so plain numbers carry the C code's 64-bit sums exactly,
 * and an arithmetic shift of a sum becomes Math.floor of a division by its power of two.
 *
 * SEA codec attribution and the MIT terms: THIRD_PARTY.md (github.com/Daninet/sea-codec). */
(() => {
  'use strict';
  const FRAMES = 320, GROUP = 20, BITS = 5, LIMIT = 32, CHUNK = 28 + FRAMES * BITS / 8;
  const DQT = new Int16Array([
  1,-1,3,-3,5,-5,7,-7,9,-9,11,-11,13,-13,15,-15,
  17,-17,19,-19,21,-21,23,-23,25,-25,27,-27,29,-29,31,-31,
  4,-4,13,-13,23,-23,33,-33,43,-43,53,-53,63,-63,73,-73,
  83,-83,93,-93,103,-103,113,-113,123,-123,133,-133,143,-143,155,-155,
  11,-11,35,-35,63,-63,91,-91,119,-119,147,-147,175,-175,203,-203,
  231,-231,259,-259,287,-287,315,-315,343,-343,371,-371,399,-399,434,-434,
  21,-21,70,-70,126,-126,182,-182,238,-238,294,-294,350,-350,406,-406,
  462,-462,518,-518,574,-574,630,-630,686,-686,742,-742,798,-798,868,-868,
  36,-36,120,-120,216,-216,312,-312,408,-408,504,-504,600,-600,696,-696,
  792,-792,888,-888,984,-984,1080,-1080,1176,-1176,1272,-1272,1368,-1368,1488,-1488,
  56,-56,188,-188,338,-338,488,-488,638,-638,788,-788,938,-938,1088,-1088,
  1238,-1238,1388,-1388,1538,-1538,1688,-1688,1838,-1838,1988,-1988,2138,-2138,2325,-2325,
  81,-81,270,-270,486,-486,702,-702,918,-918,1134,-1134,1350,-1350,1566,-1566,
  1782,-1782,1998,-1998,2214,-2214,2430,-2430,2646,-2646,2862,-2862,3078,-3078,3348,-3348,
  113,-113,375,-375,675,-675,975,-975,1275,-1275,1575,-1575,1875,-1875,2175,-2175,
  2475,-2475,2775,-2775,3075,-3075,3375,-3375,3675,-3675,3975,-3975,4275,-4275,4650,-4650,
  149,-149,498,-498,896,-896,1294,-1294,1692,-1692,2090,-2090,2488,-2488,2886,-2886,
  3284,-3284,3682,-3682,4080,-4080,4478,-4478,4876,-4876,5274,-5274,5672,-5672,6169,-6169,
  193,-193,643,-643,1157,-1157,1671,-1671,2185,-2185,2699,-2699,3213,-3213,3727,-3727,
  4241,-4241,4755,-4755,5269,-5269,5783,-5783,6297,-6297,6811,-6811,7325,-7325,7967,-7967,
  242,-242,808,-808,1454,-1454,2100,-2100,2746,-2746,3392,-3392,4038,-4038,4684,-4684,
  5330,-5330,5976,-5976,6622,-6622,7268,-7268,7914,-7914,8560,-8560,9206,-9206,10013,-10013,
  299,-299,995,-995,1791,-1791,2587,-2587,3383,-3383,4179,-4179,4975,-4975,5771,-5771,
  6567,-6567,7363,-7363,8159,-8159,8955,-8955,9751,-9751,10547,-10547,11343,-11343,12338,-12338,
  362,-362,1208,-1208,2174,-2174,3140,-3140,4106,-4106,5072,-5072,6038,-6038,7004,-7004,
  7970,-7970,8936,-8936,9902,-9902,10868,-10868,11834,-11834,12800,-12800,13766,-13766,14973,-14973,
  434,-434,1445,-1445,2601,-2601,3757,-3757,4913,-4913,6069,-6069,7225,-7225,8381,-8381,
  9537,-9537,10693,-10693,11849,-11849,13005,-13005,14161,-14161,15317,-15317,16473,-16473,17918,-17918,
  512,-512,1705,-1705,3069,-3069,4433,-4433,5797,-5797,7161,-7161,8525,-8525,9889,-9889,
  11253,-11253,12617,-12617,13981,-13981,15345,-15345,16709,-16709,18073,-18073,19437,-19437,21142,-21142,
  598,-598,1993,-1993,3587,-3587,5181,-5181,6775,-6775,8369,-8369,9963,-9963,11557,-11557,
  13151,-13151,14745,-14745,16339,-16339,17933,-17933,19527,-19527,21121,-21121,22715,-22715,24707,-24707,
  ]);
  /* Exact floor(65536 / scale), the fixed SEA5 scale table. */
  const RECIPROCAL = [65536,13107,4681,2340,1365,873,606,436,329,255,202,164,135,113,96,82];
  const sat = x => x > 32767 ? 32767 : x < -32768 ? -32768 : x;
  const predict = s => Math.floor((s[0] * s[4] + s[1] * s[5] + s[2] * s[6] + s[3] * s[7]) / 8192);
  function update(s, pcm, residual) {
    const delta = residual >> 4;
    for (let i = 0; i < 4; ++i) s[4 + i] = sat(s[4 + i] + (s[i] < 0 ? -delta : delta));
    s[0] = s[1]; s[1] = s[2]; s[2] = s[3]; s[3] = pcm;
  }
  function penalty(s) {
    const v = Math.floor((s[4] * s[4] + s[5] * s[5] + s[6] * s[6] + s[7] * s[7]) / 262144) - 0x8ff;
    return v > 0 ? v * v : 0;
  }
  function divide(v, reciprocal) {
    const n = Math.floor((v * reciprocal + 32768) / 65536);
    return n + Math.sign(v) - Math.sign(n);
  }
  /* The quantizer: a scaled residual from -32 to 32 to its 5-bit code. */
  const QUANT = new Uint8Array(2 * LIMIT + 1);
  {
    let x = LIMIT - 1;
    QUANT[0] = x;
    for (let i = 1; i < LIMIT; i += 2) { QUANT[i] = QUANT[i + 1] = x; x -= 2; }
    x = 0;
    for (let i = LIMIT; i < 2 * LIMIT; i += 2) { QUANT[i] = QUANT[i + 1] = x; x += 2; }
    QUANT[2 * LIMIT] = x - 2;
  }

  /* Mono 16-bit PCM (an Int16Array) to whole 228-byte chunks, the last padded with silence. */
  function encode(input) {
    const frames = input.length;
    if (!frames || frames > 0x1000000) throw Error('SEA5 needs between 1 and 16,777,216 frames');
    const blocks = Math.ceil(frames / FRAMES), data = new Uint8Array(blocks * CHUNK);
    const state = [0, 0, 0, 0, 0, 0, -8192, 16384], trial = new Array(8), best = new Array(8);
    const codes = new Uint8Array(GROUP), bestCodes = new Uint8Array(GROUP);
    let previous = 0;
    for (let block = 0; block < blocks; ++block) {
      const at0 = block * CHUNK;
      data[at0] = 1; data[at0 + 1] = 0x40 | BITS; data[at0 + 2] = GROUP; data[at0 + 3] = 0x5a;
      for (let i = 0; i < 8; ++i) { const u = state[i] & 0xffff; data[at0 + 4 + 2 * i] = u & 255; data[at0 + 5 + 2 * i] = u >> 8; }
      for (let group = 0; group < FRAMES / GROUP; ++group) {
        let bestRank = Infinity, bestSf = 0;
        for (let search = 0; search < 16; ++search) {
          const sf = (search + previous) & 15, reciprocal = RECIPROCAL[sf];
          for (let k = 0; k < 8; ++k) trial[k] = state[k];
          let rank = 0, i;
          for (i = 0; i < GROUP; ++i) {
            const position = block * FRAMES + group * GROUP + i;
            const pcm = position < frames ? input[position] : 0;
            const prediction = predict(trial);
            let scaled = divide(pcm - prediction, reciprocal);
            if (scaled > LIMIT) scaled = LIMIT;
            if (scaled < -LIMIT) scaled = -LIMIT;
            const q = QUANT[LIMIT + scaled], residual = DQT[(sf << BITS) + q];
            const reconstructed = sat(prediction + residual), error = pcm - reconstructed;
            rank += error * error + penalty(trial);
            if (rank > bestRank) break;
            codes[i] = q;
            update(trial, reconstructed, residual);
          }
          if (i === GROUP && rank < bestRank) {
            bestRank = rank; bestSf = sf;
            for (let k = 0; k < 8; ++k) best[k] = trial[k];
            bestCodes.set(codes);
          }
        }
        for (let k = 0; k < 8; ++k) state[k] = best[k];
        previous = bestSf;
        data[at0 + 20 + (group >> 1)] |= bestSf << ((group & 1) ? 0 : 4);
        for (let i = 0; i < GROUP; ++i) {
          const at = (group * GROUP + i) * BITS, packed = bestCodes[i] << (11 - (at & 7));
          data[at0 + 28 + (at >> 3)] |= packed >> 8;
          if ((at & 7) > 3) data[at0 + 29 + (at >> 3)] |= packed & 255;
        }
      }
    }
    return data;
  }

  /* Whole chunks back to 320 frames each of 16-bit PCM. A chunk that isn't SEA5 throws. */
  function decode(data) {
    if (!(data instanceof Uint8Array) || data.length % CHUNK) throw Error('SEA5 data is not whole 228-byte chunks');
    const chunks = data.length / CHUNK, pcm = new Int16Array(chunks * FRAMES), s = new Array(8);
    for (let c = 0; c < chunks; ++c) {
      const at0 = c * CHUNK;
      if (data[at0] !== 1 || data[at0 + 1] !== (0x40 | BITS) || data[at0 + 2] !== GROUP || data[at0 + 3] !== 0x5a)
        throw Error('a chunk does not decode as SEA5');
      for (let i = 0; i < 8; ++i) { const v = data[at0 + 4 + 2 * i] | data[at0 + 5 + 2 * i] << 8; s[i] = v < 32768 ? v : v - 65536; }
      for (let g = 0; g < FRAMES / GROUP; ++g) {
        const scale = (data[at0 + 20 + (g >> 1)] >> ((g & 1) ? 0 : 4)) & 15;
        for (let i = 0; i < GROUP; ++i) {
          const at = (g * GROUP + i) * BITS;
          let code = 0;
          for (let b = 0; b < BITS; ++b) code = (code << 1) | ((data[at0 + 28 + ((at + b) >> 3)] >> (7 - (at + b) % 8)) & 1);
          const residual = DQT[(scale << BITS) + code], value = sat(predict(s) + residual), delta = residual >> 4;
          for (let j = 0; j < 4; ++j) s[4 + j] = sat(s[4 + j] + (s[j] < 0 ? -delta : delta));
          s[0] = s[1]; s[1] = s[2]; s[2] = s[3]; s[3] = value;
          pcm[c * FRAMES + g * GROUP + i] = value;
        }
      }
    }
    return pcm;
  }

  globalThis.SEA5 = {encode, decode, FRAMES, CHUNK};
})();
