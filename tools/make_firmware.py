#!/usr/bin/env python3
# IC-705 Mods -- Modified firmware by SP8RPA.  Copyright (C) 2026 SP8RPA.  Terms: see LICENSE.md
# Container format after SQ6EMM's open tools (MIT, licenses/MIT-sq6emm.txt).
"""Makes the two update files from YOUR OWN copy of Icom's 705E140.dat (European IC-705, firmware 1.40).

    python3 tools/make_firmware.py 705E140.dat          (or the .zip from Icom)

Writes out/STEP1.dat and out/STEP2.dat.  Read INSTALL.md before using them.  It never talks to a radio.
Robi dwa pliki aktualizacji z TWOJEGO pliku 705E140.dat.  Najpierw przeczytaj INSTALL.md.
"""
import argparse, base64, hashlib, json, struct, sys, zipfile
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
STOCK_SHA256 = "132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b"
STEP1_SHA256 = "0b9e5d25fe9aeeaf9242d49f676cb689ce4eb79b843ae417b509ecf9a108b49b"   # the author's files
STEP2_SHA256 = "e6997ff3e3774f45ef924328440e7b8a68bbdd9799d3b5e4a10fc4188713a695"
START, STORED, BOOT, SUB = 0x64, 0x9C0000, 0x10000, 0x262000
KEY, DSP_LEN = 0x19, 2097152


def md5(b): return hashlib.md5(b).digest()


def decipher(data, prev):
    out = bytearray(len(data))
    for i, c in enumerate(data):
        prev = c ^ ((prev + START + i - KEY) & 255)
        out[i] = prev
    return bytes(out)


def encipher(data, prev):
    out = bytearray(len(data))
    for i, p in enumerate(data):
        out[i] = p ^ ((prev + START + i - KEY) & 255)
        prev = p
    return bytes(out)


def boot_iv(stored):
    last = 0xFF
    for i in range(BOOT - 1, -1, -1):
        last = ((stored[i] ^ last) - (START + i) + KEY) & 255
    return last


def unpack(s, n):
    ring, cur, pos, flags, out = bytearray(4096), 0xFEE, 0, 0, bytearray()
    while len(out) < n:
        flags >>= 1
        if not flags & 256:
            flags = s[pos] | 0xFF00
            pos += 1
        if flags & 1:
            v = s[pos]
            pos += 1
            out.append(v)
            ring[cur] = v
            cur = (cur + 1) & 4095
        else:
            idx, ln = s[pos] | ((s[pos + 1] & 0xF0) << 4), (s[pos + 1] & 15) + 3
            pos += 2
            for j in range(min(ln, n - len(out))):
                v = ring[(idx + j) & 4095]
                out.append(v)
                ring[cur] = v
                cur = (cur + 1) & 4095
    return bytes(out), pos


def pack_main(data):
    """Greedy packing for the main program."""
    n, out, chunk, flags, nf, heads, pos, chain = len(data), bytearray(), bytearray(), 0, 0, {}, 0, 64
    while pos < n:
        bl, bs = 0, -1
        if pos + 3 <= n:
            for src in reversed(heads.get(data[pos:pos + 3], ())):
                if src < pos - 4078:
                    break
                lim = min(18, n - pos, pos - src)
                if lim <= bl:
                    continue
                ln = 0
                while ln < lim and data[src + ln] == data[pos + ln]:
                    ln += 1
                if ln > bl:
                    bl, bs = ln, src
                    if ln == 18:
                        break
                chain -= 1
                if chain <= 0:
                    chain = 64
                    break
        if bl >= 3:
            ix = (0xFEE + bs) & 4095
            chunk += bytes((ix & 255, ((ix >> 4) & 0xF0) | (bl - 3)))
            take = bl
        else:
            flags |= 1 << nf
            chunk.append(data[pos])
            take = 1
        nf += 1
        if nf == 8:
            out.append(flags)
            out += chunk
            flags, nf, chunk = 0, 0, bytearray()
        for p in range(pos, pos + take):
            if p + 3 <= n:
                heads.setdefault(data[p:p + 3], []).append(p)
        pos += take
    if nf:
        out.append(flags)
        out += chunk
    return bytes(out)


def parse_optimal(t):
    """Shortest token list for the audio-processor image."""
    n, heads, best = len(t), defaultdict(list), []
    for o in range(n):
        b = (0, 0)
        key = t[o:o + 3]
        if len(key) == 3:
            for k in reversed(heads.get(key, ())):
                if k < o - 4078:
                    break
                ln, mx = 3, min(18, n - o, o - k)
                while ln < mx and t[k + ln] == t[o + ln]:
                    ln += 1
                if ln > b[0]:
                    b = (ln, k)
                if ln == 18:
                    break
        best.append(b)
        heads[key].append(o)
    cost, ch = [0] * (n + 1), [0] * n
    for i in range(n - 1, -1, -1):
        c, pick = cost[i + 1] + 9, 0
        for l in range(3, best[i][0] + 1):
            if cost[i + l] + 17 < c:
                c, pick = cost[i + l] + 17, l
        cost[i], ch[i] = c, pick
    toks, i = [], 0
    while i < n:
        if ch[i]:
            toks.append((ch[i], (0xFEE + best[i][1]) & 4095))
            i += ch[i]
        else:
            toks.append((1, t[i]))
            i += 1
    return toks


def pack_exact(t, size):
    """Packs the audio-processor image into exactly `size` bytes (the length may not change)."""
    toks = parse_optimal(t)
    n = len(toks)
    spare = size - sum(1 if l == 1 else 2 for l, _ in toks) - (n + 7) // 8
    if spare < 0:
        sys.exit("error: the audio-processor program does not fit")
    fit = next(((k, m) for m in range(4) for k in range(spare + 2)
                if k + 2 * m + (n + k + m + 7) // 8 - (n + 7) // 8 == spare), None)
    if fit is None:
        sys.exit("error: cannot reach the exact length")
    k, m = fit
    out, o, grp = bytearray(), 0, []

    def emit(tok):
        grp.append(tok)
        if len(grp) == 8:
            flush()

    def flush():
        if grp:
            out.append(sum(1 << j for j, x in enumerate(grp) if x[0] == 1))
            for l, v in grp:
                out.extend((v,) if l == 1 else (v & 255, ((v >> 4) & 0xF0) | (l - 3)))
            grp.clear()

    for l, v in toks:
        if l >= 6 and m > 0:
            emit((3, v))
            emit((l - 3, (v + 3) & 4095))
            m -= 1
        elif l >= 4 and k > 0 and m == 0:
            emit((l - 1, v))
            emit((1, t[o + l - 1]))
            k -= 1
        else:
            emit((l, v))
        o += l
    flush()
    if len(out) != size:
        sys.exit("error: wrong packed length")
    return bytes(out)


def replace_literals(s, changes):
    """Changes single bytes inside the packed stream; everything else stays exactly as Icom packed it."""
    want, out, pos, flags, done = dict(changes), bytearray(s), 0, 0, 0
    while done < DSP_LEN:
        flags >>= 1
        if not flags & 256:
            flags = s[pos] | 0xFF00
            pos += 1
        if flags & 1:
            if done in want:
                out[pos] = want.pop(done)
            pos += 1
            done += 1
        else:
            done += (s[pos + 1] & 15) + 3
            pos += 2
    if want:
        sys.exit("error: audio-processor part has an unexpected layout")
    return bytes(out)


def with_dsp(dat, changes, repack=True):
    f = lambda o: struct.unpack_from("<I", dat, o)[0]
    off = START + f(0x38) + 16 + f(0x44) + f(0x4C) + 16
    size = f(0x54)
    if f(0x58) != DSP_LEN or md5(dat[off:off + size]) != dat[off + size:off + size + 16]:
        sys.exit("error: audio-processor part not recognised")
    iv = ((dat[off] ^ 255) - 0x4B) & 255
    stream = decipher(dat[off:off + size], iv)
    img, used = unpack(stream, DSP_LEN)
    new = bytearray(img)
    for o, v in changes:
        new[o] = v
    s = pack_exact(bytes(new), used) + stream[used:] if repack else replace_literals(stream, changes)
    if unpack(s, DSP_LEN)[0] != new:
        sys.exit("error: self-check of the audio-processor part failed")
    c = encipher(s, iv)
    return dat[:off] + c + md5(c) + dat[off + size + 16:]


def with_main(dat, patch):
    stored = dat[START:START + STORED]
    if md5(stored) != dat[START + STORED:START + STORED + 16]:
        sys.exit("error: main part not recognised")
    iv = boot_iv(stored)
    plain = decipher(stored, iv)
    sl, il = struct.unpack_from("<II", plain, BOOT)
    img, _ = unpack(plain[BOOT + 8:BOOT + 8 + sl], il)
    if hashlib.sha256(img).hexdigest() != patch["image_sha256"]:
        sys.exit("error: main program is not E1.40")
    new = bytearray(img)
    for a, w in patch["words"]:
        struct.pack_into("<I", new, a - patch["base"], w)
    if patch["append_at"] != patch["base"] + len(img):
        sys.exit("error: patch does not match")
    new = bytes(new) + base64.b64decode(patch["append_b64"])
    s = pack_main(new)
    if unpack(s, len(new))[0] != new:
        sys.exit("error: self-check of the main part failed")
    body = plain[:BOOT] + struct.pack("<II", len(s), len(new)) + s
    if len(body) > SUB:
        sys.exit("error: main program does not fit")
    c = encipher(body + b"\xff" * (SUB - len(body)) + plain[SUB:], iv)
    return dat[:START] + c + md5(c) + dat[START + STORED + 16:]


def build(dat):
    """-> (STEP1, STEP2)"""
    if dat[0x23:0x24] != b"6":
        sys.exit("error: unexpected audio-processor version")
    load = lambda n: json.loads((ROOT / "firmware" / n).read_text())
    step1 = with_main(dat[:0x23] + b"7" + dat[0x24:], load("step1-patch.json"))      # temporary version 3.07
    step1 = with_dsp(step1, [(0x40002, 0x37), (0x4B430, 0x3A)], repack=False)
    step2 = with_dsp(with_main(dat, load("main-patch.json")), load("dsp-patch.json")["bytes"])
    return step1, step2


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("firmware", type=Path)
    ap.add_argument("--out", type=Path, default=ROOT / "out")
    a = ap.parse_args()
    if a.firmware.suffix.lower() == ".zip":
        with zipfile.ZipFile(a.firmware) as z:
            name = next((n for n in z.namelist() if n.split("/")[-1].upper() == "705E140.DAT"), None)
            if name is None:
                sys.exit("error: no 705E140.dat in this zip / w tym zipie nie ma 705E140.dat")
            dat = z.read(name)
    else:
        dat = a.firmware.read_bytes()
    if hashlib.sha256(dat).hexdigest() != STOCK_SHA256:
        sys.exit("error: this is not Icom's original 705E140.dat / to nie jest oryginalny plik 705E140.dat")
    print("Working, this takes a minute or two / Pracuje, to potrwa minute lub dwie...")
    step1, step2 = build(dat)
    if (hashlib.sha256(step1).hexdigest(), hashlib.sha256(step2).hexdigest()) != (STEP1_SHA256, STEP2_SHA256):
        sys.exit("error: result differs from the author's file, nothing written / wynik inny niz u autora, nic nie zapisano")
    a.out.mkdir(parents=True, exist_ok=True)
    for name, data in (("STEP1.dat", step1), ("STEP2.dat", step2)):
        (a.out / name).write_bytes(data)
        print(f"{a.out / name}  sha256 {hashlib.sha256(data).hexdigest()}")
    print("Now read INSTALL.md / Teraz przeczytaj INSTALL.md")


if __name__ == "__main__":
    main()
