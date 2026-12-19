// Faithful TypeScript port of apps/orcsdr-tab5/ui/dead_air_veil26.hpp & dead_air_veil26.cpp
//
// VEIL-26 is an OPTIONAL deterministic symbolic transformation of real measured RF numbers
// (frequency_hz, level_dbfs) into symbols (letter, dictionary word, gematria sums).
// It is NOT a signal detector, NOT a classifier, and NOT a recovered RF message.
// All outputs are strictly INTERPRETED; inputs are clearly cited so results are reproducible.

export const VEIL26_ALGORITHM = 'VEIL26-v1';
export const VEIL26_DICTIONARY_ID = 'placeholder-0'; // Matches native dead_air_veil26.hpp:23 provenance gap
export const VEIL26_QUANT_LOG = 'freq_log_v1';
export const VEIL26_QUANT_SPECTRAL = 'spectral_v1';
export const VEIL26_WORD_COUNT = 32;
export const VEIL26_MAX_INTENTION = 24;
export const VEIL26_LETTER_TAIL = 32;

// Verbatim placeholder dictionary from apps/orcsdr-tab5/ui/dead_air_veil26.cpp:9-13
export const VEIL26_DICTIONARY: readonly string[] = [
  'ANCHOR', 'BEACON', 'CIPHER', 'DRIFT', 'ECHO', 'FATHOM', 'GLASS', 'HOLLOW',
  'INK', 'JUNCTION', 'KEYSTONE', 'LANTERN', 'MERIDIAN', 'NEEDLE', 'ORBIT', 'PRISM',
  'QUIET', 'RIVER', 'SIGNAL', 'THRESHOLD', 'UMBRA', 'VESSEL', 'WINDOW', 'XENON',
  'YIELD', 'ZENITH', 'AMBER', 'BRIDGE', 'COMPASS', 'DELTA', 'EMBER', 'FLINT',
] as const;

// Elder Futhark display mapping (24 runes) - display-only, never alters canonical engine state
export const ELDER_FUTHARK_RUNES: readonly { glyph: string; name: string }[] = [
  { glyph: 'ᚠ', name: 'FEHU' }, { glyph: 'ᚢ', name: 'URUZ' }, { glyph: 'ᚦ', name: 'THURISAZ' },
  { glyph: 'ᚨ', name: 'ANSUZ' }, { glyph: 'ᚱ', name: 'RAIDO' }, { glyph: 'ᚲ', name: 'KENAZ' },
  { glyph: 'ᚷ', name: 'GEBO' }, { glyph: 'ᚹ', name: 'WUNJO' }, { glyph: 'ᚺ', name: 'HAGALAZ' },
  { glyph: 'ᚾ', name: 'NAUTHIZ' }, { glyph: 'ᛁ', name: 'ISA' }, { glyph: 'ᛃ', name: 'JERA' },
  { glyph: 'ᛇ', name: 'EIHWAZ' }, { glyph: 'ᛈ', name: 'PERTHRO' }, { glyph: 'ᛉ', name: 'ALGIZ' },
  { glyph: 'ᛊ', name: 'SOWILO' }, { glyph: 'ᛏ', name: 'TIWAZ' }, { glyph: 'ᛒ', name: 'BERKANO' },
  { glyph: 'ᛖ', name: 'EHWAZ' }, { glyph: 'ᛗ', name: 'MANNAZ' }, { glyph: 'ᛚ', name: 'LAGUZ' },
  { glyph: 'ᛜ', name: 'INGWAZ' }, { glyph: 'ᛞ', name: 'DAGAZ' }, { glyph: 'ᛟ', name: 'OTHALA' },
] as const;

const SHA256_K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
]);

function rotr(x: number, n: number): number {
  return ((x >>> n) | (x << (32 - n))) >>> 0;
}

// Synchronous FIPS 180-4 SHA-256 matching dead_air_veil26.cpp:27-88
export function veil26Sha256(bytes: Uint8Array): Uint8Array {
  const h = new Uint32Array([
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
  ]);
  const bitLen = BigInt(bytes.length) * 8n;
  const padLen = ((56 - ((bytes.length + 1) % 64)) + 64) % 64;
  const padded = new Uint8Array(bytes.length + 1 + padLen + 8);
  padded.set(bytes, 0);
  padded[bytes.length] = 0x80;
  for (let i = 0; i < 8; i++) {
    padded[padded.length - 1 - i] = Number((bitLen >> BigInt(i * 8)) & 0xffn);
  }

  const w = new Uint32Array(64);
  for (let offset = 0; offset < padded.length; offset += 64) {
    for (let i = 0; i < 16; i++) {
      w[i] =
        ((padded[offset + i * 4] << 24) |
          (padded[offset + i * 4 + 1] << 16) |
          (padded[offset + i * 4 + 2] << 8) |
          padded[offset + i * 4 + 3]) >>>
        0;
    }
    for (let i = 16; i < 64; i++) {
      const s0 = (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >>> 3)) >>> 0;
      const s1 = (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >>> 10)) >>> 0;
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
    }

    let [a, b, c, d, e, f, g, hh] = h;
    for (let i = 0; i < 64; i++) {
      const t1 =
        (hh +
          ((rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) >>> 0) +
          (((e & f) ^ (~e & g)) >>> 0) +
          SHA256_K[i] +
          w[i]) >>>
        0;
      const t2 =
        (((rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) >>> 0) +
          (((a & b) ^ (a & c) ^ (b & c)) >>> 0)) >>>
        0;
      hh = g;
      g = f;
      f = e;
      e = (d + t1) >>> 0;
      d = c;
      c = b;
      b = a;
      a = (t1 + t2) >>> 0;
    }
    h[0] = (h[0] + a) >>> 0;
    h[1] = (h[1] + b) >>> 0;
    h[2] = (h[2] + c) >>> 0;
    h[3] = (h[3] + d) >>> 0;
    h[4] = (h[4] + e) >>> 0;
    h[5] = (h[5] + f) >>> 0;
    h[6] = (h[6] + g) >>> 0;
    h[7] = (h[7] + hh) >>> 0;
  }

  const out = new Uint8Array(32);
  for (let i = 0; i < 8; i++) {
    out[i * 4] = (h[i] >>> 24) & 0xff;
    out[i * 4 + 1] = (h[i] >>> 16) & 0xff;
    out[i * 4 + 2] = (h[i] >>> 8) & 0xff;
    out[i * 4 + 3] = h[i] & 0xff;
  }
  return out;
}

// First four bytes, big-endian, of SHA-256("VEIL26-v1:" + intention)
export function veil26SeedState(intention: string): number {
  const truncated = intention.slice(0, VEIL26_MAX_INTENTION);
  const input = new TextEncoder().encode(`${VEIL26_ALGORITHM}:${truncated}`);
  const digest = veil26Sha256(input);
  return ((digest[0] << 24) | (digest[1] << 16) | (digest[2] << 8) | digest[3]) >>> 0;
}

// Python round() (round-half-to-even), matching dead_air_veil26.cpp:100-105
export function veil26PyRound(value: number): number {
  if (!Number.isFinite(value)) return 0;
  const floor = Math.floor(value);
  const frac = value - floor;
  if (frac > 0.5) return floor + 1;
  if (frac < 0.5) return floor;
  return Math.abs(floor) % 2 === 0 ? floor : floor + 1;
}

export interface Veil26Codes {
  frequency: number;
  level: number;
}

export function veil26QuantizeSpectral(frequencyHz: number, rmsAmplitude: number): Veil26Codes {
  return {
    frequency: veil26PyRound(frequencyHz * 100.0),
    level: veil26PyRound(rmsAmplitude * 10000.0),
  };
}

export function veil26QuantizeLog(frequencyHz: number, levelDb: number): Veil26Codes {
  let frequency: number;
  if (frequencyHz > 1.0e6) frequency = veil26PyRound(frequencyHz / 1000.0);
  else if (frequencyHz >= 1.0e3) frequency = veil26PyRound(frequencyHz);
  else frequency = veil26PyRound(frequencyHz * 100.0);
  const level = veil26PyRound((levelDb + 160.0) * 10.0);
  return { frequency, level };
}

// state = ((state * 33) ^ (frequency_code * 131) ^ (level_code * 17) ^ frame_index) mod 2^32
// Uses BigInt to guarantee exact unsigned 64-bit / two's-complement parity with C++ uint64_t.
export function veil26StepState(state: number, codes: Veil26Codes, frameIndex: number): number {
  const mask32 = 0xffffffffn;
  const a = BigInt(state >>> 0) * 33n;
  const b = BigInt.asUintN(64, BigInt(Math.trunc(codes.frequency))) * 131n;
  const c = BigInt.asUintN(64, BigInt(Math.trunc(codes.level))) * 17n;
  const idx = BigInt(frameIndex >>> 0);
  return Number((a ^ b ^ c ^ idx) & mask32);
}

function letterIndex(ch: string): number {
  const code = ch.charCodeAt(0);
  if (code >= 97 && code <= 122) return code - 96;
  if (code >= 65 && code <= 90) return code - 64;
  return 0;
}

export function veil26GematriaA1Z26(text: string): number {
  let sum = 0;
  for (let i = 0; i < text.length; i++) sum += letterIndex(text[i]);
  return sum;
}

export function veil26GematriaPythagorean(text: string): number {
  let sum = 0;
  for (let i = 0; i < text.length; i++) {
    const n = letterIndex(text[i]);
    if (n > 0) sum += ((n - 1) % 9) + 1;
  }
  return sum;
}

export function veil26DigitalRoot(value: number): number {
  if (value <= 0) return 0;
  return 1 + ((value - 1) % 9);
}

export interface Veil26Frame {
  index: number;
  stateIn: number;
  state: number;
  codes: Veil26Codes;
  letterNumber: number; // 1..26
  letter: string;
  wordIndex: number; // 0..31
  word: string;
  wordA1Z26: number;
  wordPythagorean: number;
}

export class Veil26Engine {
  intention = '';
  seed = 0;
  state = 0;
  frames = 0;
  gaps = 0;
  letters = '';

  constructor(intention = '') {
    this.reset(intention);
  }

  reset(intention: string): void {
    this.intention = intention.slice(0, VEIL26_MAX_INTENTION);
    this.seed = veil26SeedState(this.intention);
    this.state = this.seed;
    this.frames = 0;
    this.gaps = 0;
    this.letters = '';
  }

  feed(codes: Veil26Codes): Veil26Frame {
    const index = this.frames;
    const stateIn = this.state;
    this.state = veil26StepState(this.state, codes, index);
    this.frames += 1;
    const letterNumber = 1 + (this.state % 26);
    const letter = String.fromCharCode(64 + letterNumber);
    const wordIndex = Math.floor(this.state / 26) % VEIL26_WORD_COUNT;
    const word = VEIL26_DICTIONARY[wordIndex];
    this.letters = (this.letters + letter).slice(-VEIL26_LETTER_TAIL);
    return {
      index,
      stateIn,
      state: this.state,
      codes,
      letterNumber,
      letter,
      wordIndex,
      word,
      wordA1Z26: veil26GematriaA1Z26(word),
      wordPythagorean: veil26GematriaPythagorean(word),
    };
  }

  feedRf(frequencyHz: number, levelDbfs: number): Veil26Frame {
    return this.feed(veil26QuantizeLog(frequencyHz, levelDbfs));
  }

  noteGap(): void {
    this.gaps += 1;
    if (this.letters.length === 0 || this.letters.endsWith('|')) return;
    this.letters = `${this.letters}|`.slice(-VEIL26_LETTER_TAIL);
  }

  sequenceA1Z26(): number {
    return veil26GematriaA1Z26(this.letters);
  }

  sequencePythagorean(): number {
    return veil26GematriaPythagorean(this.letters);
  }
}
