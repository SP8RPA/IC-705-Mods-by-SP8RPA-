/* IC-705 Mods -- Modified firmware by SP8RPA.  Copyright (C) 2026 SP8RPA.  Terms: see LICENSE.md
 * Container format after SQ6EMM's open tools (MIT, licenses/MIT-sq6emm.txt).
 * Runs in the browser (page + worker) and in Node.  Same result as tools/make_firmware.py. */
(function (root) {
  'use strict';
  const STOCK = '132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b';
  const STEP1 = '0b9e5d25fe9aeeaf9242d49f676cb689ce4eb79b843ae417b509ecf9a108b49b';
  const STEP2 = 'e6997ff3e3774f45ef924328440e7b8a68bbdd9799d3b5e4a10fc4188713a695';
  const START = 0x64, STORED = 0x9C0000, BOOT = 0x10000, SUB = 0x262000, KEY = 0x19, DSP = 2097152;

  const u32 = (b, o) => (b[o] | b[o + 1] << 8 | b[o + 2] << 16 | b[o + 3] << 24) >>> 0;
  const put32 = (b, o, v) => { b[o] = v; b[o + 1] = v >>> 8; b[o + 2] = v >>> 16; b[o + 3] = v >>> 24; };
  const same = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
  function cat(...p) {
    const out = new Uint8Array(p.reduce((n, x) => n + x.length, 0));
    let o = 0;
    for (const x of p) { out.set(x, o); o += x.length; }
    return out;
  }

  const MK = Array.from({ length: 64 }, (_, i) => Math.floor(Math.abs(Math.sin(i + 1)) * 4294967296) | 0);
  const MS = [7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21];
  function md5(d) {
    const n = d.length, p = new Uint8Array(((n + 8 >> 6) + 1) * 64);
    p.set(d); p[n] = 128; put32(p, p.length - 8, n * 8 >>> 0); put32(p, p.length - 4, Math.floor(n / 536870912));
    let a = 0x67452301, b = 0xefcdab89 | 0, c = 0x98badcfe | 0, e = 0x10325476;
    const w = new Int32Array(p.buffer);
    for (let o = 0; o < w.length; o += 16) {
      let A = a, B = b, C = c, D = e;
      for (let i = 0; i < 64; i++) {
        let f, g;
        if (i < 16) { f = B & C | ~B & D; g = i; } else if (i < 32) { f = D & B | ~D & C; g = 5 * i + 1 & 15; }
        else if (i < 48) { f = B ^ C ^ D; g = 3 * i + 5 & 15; } else { f = C ^ (B | ~D); g = 7 * i & 15; }
        const t = A + f + MK[i] + w[o + g] | 0, s = MS[(i >> 4) * 4 + (i & 3)];
        A = D; D = C; C = B; B = B + (t << s | t >>> 32 - s) | 0;
      }
      a = a + A | 0; b = b + B | 0; c = c + C | 0; e = e + D | 0;
    }
    const r = new Uint8Array(16);
    [a, b, c, e].forEach((v, i) => put32(r, 4 * i, v));
    return r;
  }
  async function sha256(d) {
    const h = new Uint8Array(await root.crypto.subtle.digest('SHA-256', d));
    return Array.from(h, x => x.toString(16).padStart(2, '0')).join('');
  }

  function decipher(d, prev) {
    const o = new Uint8Array(d.length);
    for (let i = 0; i < d.length; i++) o[i] = prev = d[i] ^ (prev + START + i - KEY & 255);
    return o;
  }
  function encipher(d, prev) {
    const o = new Uint8Array(d.length);
    for (let i = 0; i < d.length; i++) { o[i] = d[i] ^ (prev + START + i - KEY & 255); prev = d[i]; }
    return o;
  }
  function bootIv(s) {
    let last = 255;
    for (let i = BOOT - 1; i >= 0; i--) last = (s[i] ^ last) - (START + i) + KEY & 255;
    return last;
  }
  function unpack(s, n) {
    const ring = new Uint8Array(4096), out = new Uint8Array(n);
    let cur = 0xFEE, pos = 0, flags = 0, w = 0;
    while (w < n) {
      if (pos >= s.length) throw new Error('truncated data');
      flags >>= 1;
      if (!(flags & 256)) flags = s[pos++] | 0xFF00;
      if (flags & 1) { out[w++] = ring[cur] = s[pos++]; cur = cur + 1 & 4095; } else {
        const ix = s[pos] | (s[pos + 1] & 0xF0) << 4, ln = (s[pos + 1] & 15) + 3;
        pos += 2;
        for (let j = 0; j < ln && w < n; j++) { out[w++] = ring[cur] = ring[ix + j & 4095]; cur = cur + 1 & 4095; }
      }
    }
    return [out, pos];
  }

  function chains(n) { return { head: new Int32Array(1 << 24).fill(-1), prev: new Int32Array(n) }; }
  const key3 = (t, o) => t[o] | t[o + 1] << 8 | t[o + 2] << 16;

  function packMain(d) {
    const n = d.length, { head, prev } = chains(n), out = new Uint8Array(n + (n >> 3) + 16);
    let w = 0, fp = 0, nf = 0, pos = 0, chain = 64;
    while (pos < n) {
      let bl = 0, bs = -1;
      if (pos + 3 <= n) {
        for (let src = head[key3(d, pos)]; src >= 0 && src >= pos - 4078; src = prev[src]) {
          const lim = Math.min(18, n - pos, pos - src);
          if (lim <= bl) continue;
          let ln = 0;
          while (ln < lim && d[src + ln] === d[pos + ln]) ln++;
          if (ln > bl) { bl = ln; bs = src; if (ln === 18) break; }
          if (--chain <= 0) { chain = 64; break; }
        }
      }
      if (!nf) { fp = w++; out[fp] = 0; }
      let take = 1;
      if (bl >= 3) {
        const ix = 0xFEE + bs & 4095;
        out[w++] = ix; out[w++] = ix >> 4 & 0xF0 | bl - 3; take = bl;
      } else { out[fp] |= 1 << nf; out[w++] = d[pos]; }
      nf = nf + 1 & 7;
      for (const e = pos + take; pos < e; pos++) if (pos + 3 <= n) { const k = key3(d, pos); prev[pos] = head[k]; head[k] = pos; }
    }
    return out.slice(0, w);
  }

  /* packs the audio-processor image into exactly `size` bytes: its length may not change */
  function packExact(t, size) {
    const n = t.length, { head, prev } = chains(n), L = new Uint8Array(n), K = new Int32Array(n);
    for (let o = 0; o + 3 <= n; o++) {
      const k3 = key3(t, o);
      for (let k = head[k3]; k >= 0 && k >= o - 4078; k = prev[k]) {
        const mx = Math.min(18, n - o, o - k);
        let ln = 3;
        while (ln < mx && t[k + ln] === t[o + ln]) ln++;
        if (ln > L[o]) { L[o] = ln; K[o] = k; }
        if (ln === 18) break;
      }
      prev[o] = head[k3]; head[k3] = o;
    }
    const cost = new Int32Array(n + 1), ch = new Uint8Array(n);
    for (let i = n - 1; i >= 0; i--) {
      let c = cost[i + 1] + 9, p = 0;
      for (let l = 3; l <= L[i]; l++) if (cost[i + l] + 17 < c) { c = cost[i + l] + 17; p = l; }
      cost[i] = c; ch[i] = p;
    }
    let toks = 0, body = 0;
    for (let i = 0; i < n; i += ch[i] || 1) { toks++; body += ch[i] ? 2 : 1; }
    const spare = size - body - (toks + 7 >> 3);
    let k = -1, m = -1;
    for (let mm = 0; mm < 4 && k < 0; mm++) for (let kk = 0; kk < spare + 2; kk++)
      if (kk + 2 * mm + (toks + kk + mm + 7 >> 3) - (toks + 7 >> 3) === spare) { k = kk; m = mm; break; }
    if (spare < 0 || k < 0) throw new Error('audio-processor program does not fit');
    const out = new Uint8Array(size + 64);
    let w = 0, fp = 0, nf = 0;
    const emit = (l, v) => {
      if (!nf) { fp = w++; out[fp] = 0; }
      if (l === 1) { out[fp] |= 1 << nf; out[w++] = v; } else { out[w++] = v; out[w++] = v >> 4 & 0xF0 | l - 3; }
      nf = nf + 1 & 7;
    };
    for (let i = 0; i < n; i += ch[i] || 1) {
      const l = ch[i], v = 0xFEE + K[i] & 4095;
      if (!l) emit(1, t[i]);
      else if (l >= 6 && m > 0) { emit(3, v); emit(l - 3, v + 3 & 4095); m--; }
      else if (l >= 4 && k > 0 && m === 0) { emit(l - 1, v); emit(1, t[i + l - 1]); k--; }
      else emit(l, v);
    }
    if (w !== size) throw new Error('wrong packed length');
    return out.slice(0, w);
  }

  /* changes single bytes inside the packed stream; everything else stays exactly as Icom packed it */
  function replaceLiterals(s, changes) {
    const want = new Map(changes), out = s.slice();
    let pos = 0, flags = 0, done = 0;
    while (done < DSP) {
      flags >>= 1;
      if (!(flags & 256)) flags = s[pos++] | 0xFF00;
      if (flags & 1) { if (want.has(done)) { out[pos] = want.get(done); want.delete(done); } pos++; done++; } else { done += (s[pos + 1] & 15) + 3; pos += 2; }
    }
    if (want.size) throw new Error('unexpected audio-processor layout');
    return out;
  }
  function withDsp(dat, changes, literal) {
    const off = START + u32(dat, 0x38) + 16 + u32(dat, 0x44) + u32(dat, 0x4C) + 16, size = u32(dat, 0x54);
    const part = dat.subarray(off, off + size);
    if (u32(dat, 0x58) !== DSP || !same(md5(part), dat.subarray(off + size, off + size + 16))) throw new Error('audio-processor part not recognised');
    const iv = (part[0] ^ 255) - 0x4B & 255, stream = decipher(part, iv), [img, used] = unpack(stream, DSP);
    for (const [o, v] of changes) img[o] = v;
    const c = encipher(literal ? replaceLiterals(stream, changes) : cat(packExact(img, used), stream.subarray(used)), iv);
    return cat(dat.subarray(0, off), c, md5(c), dat.subarray(off + size + 16));
  }
  async function withMain(dat, patch) {
    const stored = dat.subarray(START, START + STORED);
    if (!same(md5(stored), dat.subarray(START + STORED, START + STORED + 16))) throw new Error('main part not recognised');
    const iv = bootIv(stored), plain = decipher(stored, iv);
    const [img] = unpack(plain.subarray(BOOT + 8, BOOT + 8 + u32(plain, BOOT)), u32(plain, BOOT + 4));
    if (await sha256(img) !== patch.image_sha256 || patch.append_at !== patch.base + img.length) throw new Error('main program is not E1.40');
    for (const [a, w] of patch.words) put32(img, a - patch.base, w);
    const full = cat(img, Uint8Array.from(atob(patch.append_b64), x => x.charCodeAt(0))), s = packMain(full);
    if (BOOT + 8 + s.length > SUB) throw new Error('main program does not fit');
    const body = new Uint8Array(STORED).fill(255);
    body.set(plain.subarray(0, BOOT)); put32(body, BOOT, s.length); put32(body, BOOT + 4, full.length);
    body.set(s, BOOT + 8); body.set(plain.subarray(SUB), SUB);
    const c = encipher(body, iv);
    return cat(dat.subarray(0, START), c, md5(c), dat.subarray(START + STORED + 16));
  }

  const err = (en, pl) => Object.assign(new Error(en), { pl });
  async function fromZip(z) {
    let e = z.length - 22;
    while (e >= 0 && u32(z, e) !== 0x06054b50) e--;
    if (e < 0) throw err('This zip file is damaged.', 'Ten plik zip jest uszkodzony.');
    for (let p = u32(z, e + 16), i = z[e + 10] | z[e + 11] << 8; i > 0 && u32(z, p) === 0x02014b50; i--) {
      const nl = z[p + 28] | z[p + 29] << 8, xl = z[p + 30] | z[p + 31] << 8, cl = z[p + 32] | z[p + 33] << 8;
      const name = new TextDecoder().decode(z.subarray(p + 46, p + 46 + nl));
      if (/(^|\/)705E140\.dat$/i.test(name)) {
        const l = u32(z, p + 42), a = l + 30 + (z[l + 26] | z[l + 27] << 8) + (z[l + 28] | z[l + 29] << 8);
        const raw = z.subarray(a, a + u32(z, p + 20));
        if (!z[p + 10]) return raw.slice();
        return new Uint8Array(await new Response(new Blob([raw]).stream().pipeThrough(new DecompressionStream('deflate-raw'))).arrayBuffer());
      }
      p += 46 + nl + xl + cl;
    }
    throw err('There is no 705E140.dat in this zip.', 'W tym pliku zip nie ma 705E140.dat.');
  }

  async function build(input, step1Patch, mainPatch, dspPatch, log) {
    let dat = input[0] === 0x50 && input[1] === 0x4B ? await fromZip(input) : input;
    if (await sha256(dat) !== STOCK) throw err("This is not Icom's original 705E140.dat (European IC-705, firmware 1.40).", 'To nie jest oryginalny plik 705E140.dat (europejskie IC-705, firmware 1.40).');
    log('Making STEP1.dat', 'Robię STEP1.dat');
    const h = dat.slice(); h[0x23] = 0x37;
    const step1 = withDsp(await withMain(h, step1Patch), [[0x40002, 0x37], [0x4B430, 0x3A]], true);
    log('Making STEP2.dat', 'Robię STEP2.dat');
    const step2 = withDsp(await withMain(dat, mainPatch), dspPatch.bytes);
    log('Checking both files', 'Sprawdzam oba pliki');
    if (await sha256(step1) !== STEP1 || await sha256(step2) !== STEP2) throw err("The result differs from the author's files. Nothing was saved.", 'Wynik różni się od plików autora. Nic nie zapisano.');
    return { step1, step2 };
  }

  let CT;
  function crc32(d) {
    if (!CT) CT = Uint32Array.from({ length: 256 }, (_, i) => { for (let k = 0; k < 8; k++) i = i & 1 ? 0xEDB88320 ^ i >>> 1 : i >>> 1; return i; });
    let c = -1;
    for (let i = 0; i < d.length; i++) c = CT[(c ^ d[i]) & 255] ^ c >>> 8;
    return ~c >>> 0;
  }
  /* plain (uncompressed) zip */
  function zip(files) {
    const parts = [], dir = [];
    let off = 0;
    for (const [name, data] of files) {
      const nm = new TextEncoder().encode(name), h = new Uint8Array(30), c = new Uint8Array(46);
      put32(h, 0, 0x04034b50); h[4] = 20; h[7] = 8; h[12] = 0x21; h[13] = 0x5C;
      put32(h, 14, crc32(data)); put32(h, 18, data.length); put32(h, 22, data.length); h[26] = nm.length;
      put32(c, 0, 0x02014b50); c[4] = 20; c.set(h.subarray(4, 30), 6); put32(c, 42, off);
      parts.push(h, nm, data); dir.push(c, nm); off += 30 + nm.length + data.length;
    }
    const d = cat(...dir), e = new Uint8Array(22);
    put32(e, 0, 0x06054b50); e[8] = e[10] = files.length; put32(e, 12, d.length); put32(e, 16, off);
    return cat(...parts, d, e);
  }

  root.IC705 = { build, zip };
  if (typeof module !== 'undefined') module.exports = root.IC705;
  if (typeof WorkerGlobalScope !== 'undefined') root.onmessage = async ev => {
    try {
      const { input, step1Patch, mainPatch, dspPatch, files } = ev.data;
      const r = await build(input, step1Patch, mainPatch, dspPatch, (en, pl) => root.postMessage({ log: [en, pl] }));
      root.postMessage({ log: ['Packing', 'Pakuję'] });
      const z = zip([['IC-705/STEP1.dat', r.step1], ['IC-705/STEP2.dat', r.step2], ...files]);
      root.postMessage({ zip: z }, [z.buffer]);
    } catch (e) { root.postMessage({ error: [e.message, e.pl || 'Coś poszło nie tak: ' + e.message] }); }
  };
})(typeof self !== 'undefined' ? self : globalThis);
