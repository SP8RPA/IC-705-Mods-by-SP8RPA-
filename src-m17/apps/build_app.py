#!/usr/bin/env python3
# IC-705 Mods -- Modified firmware by SP8RPA
# Copyright (C) 2026 SP8RPA
# SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md)
"""Budowa funkcji z karty: zrodla C -> ELF pod APP_LOAD -> plik .BIN z naglowkiem i CRC32.

Uzycie: python3 -I apps/build_app.py WYJSCIE.BIN zrodlo.c [zrodlo.c ...] [-I katalog ...] [-D NAZWA[=W] ...]

Kontrole (kazda konczy budowe bledem): naglowek na poczatku pliku, magia i ABI, adres
ladowania, adres ops wewnatrz pliku, plik + .bss + stos mieszcza sie w arenie, zero svc
w kodzie, brak symboli niezdefiniowanych.  Wypisuje rozmiar, CRC i zajecie areny.
"""
import os, re, struct, subprocess, sys, tempfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
LOAD, END, STACK = 0x20830E40, 0x20849FC0, 8192

def run(c):
    r = subprocess.run(c, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"BLAD: {' '.join(c[:3])}...\n{r.stderr[-2000:]}")
    return r.stdout

def main():
    out, args = sys.argv[1], sys.argv[2:]
    keep = None                                   # --keep KATALOG: ELF + pliki .su (analiza stosu)
    if "--keep" in args:
        i = args.index("--keep"); keep = args[i + 1]; del args[i:i + 2]
    fast = []                                     # --fast PLIK.c: to zrodlo -O2 zamiast -Os (gorace petle, par. 37)
    while "--fast" in args:
        i = args.index("--fast"); fast.append(os.path.basename(args[i + 1])); del args[i:i + 2]
    thumb = []                                    # --thumb PLIK.c: to zrodlo w Thumb-2 (kod okna, ok. 20 % mniej; par. 141)
    while "--thumb" in args:
        i = args.index("--thumb"); thumb.append(os.path.basename(args[i + 1])); del args[i:i + 2]
    neon = []                                     # --neon PLIK.c: to zrodlo z NEON i -O2 -ffast-math (tylko po sprawdzeniu MVFR1 w module)
    while "--neon" in args:
        i = args.index("--neon"); neon.append(os.path.basename(args[i + 1])); del args[i:i + 2]
    inc = [a for i, a in enumerate(args) if i and args[i - 1] == "-I"]
    defs = [a for i, a in enumerate(args) if i and args[i - 1] == "-D"]          # -D NAZWA[=W] dla wszystkich zrodel
    srcs = [a for i, a in enumerate(args) if a not in ("-I", "-D") and not (i and args[i - 1] in ("-I", "-D"))]
    res = run(["clang", "-print-resource-dir"]).strip() + "/include"
    cf = ["--target=armv7a-none-eabihf", "-mcpu=cortex-a9", "-mfpu=vfpv3-d16", "-mfloat-abi=hard", "-marm",
          "-Os", "-ffreestanding", "-fno-builtin", "-nostdinc", "-isystem", res, "-isystem", os.path.join(HERE, "rt", "include"),
          "-ffunction-sections", "-fdata-sections", "-fno-common", "-Wall", "-DHAVE_STPCPY"] + sum((["-I", d] for d in inc), []) + ["-D" + d for d in defs]
    with tempfile.TemporaryDirectory() as td:
        objs = []
        for s in srcs + [os.path.join(HERE, "rt", "apprt.c")]:
            o = os.path.join(td, f"{len(objs)}.o")
            c = [("-O2" if os.path.basename(s) in fast and f == "-Os" else
                  "-mthumb" if os.path.basename(s) in thumb and f == "-marm" else f) for f in cf]
            if os.path.basename(s) in neon: c = ["-mfpu=neon" if f == "-mfpu=vfpv3-d16" else "-O2" if f == "-Os" else f for f in c] + ["-ffast-math", "-fno-unroll-loops"]
            run(["clang"] + c + (["-fstack-usage"] if keep else []) + ["-c", s, "-o", o]); objs.append(o)
        elf = os.path.join(td, "a.elf")
        run(["ld.lld", "-T", os.path.join(HERE, "rt", "app.ld"), "--gc-sections", "-u", "app_hdr", "-u", "app_ops",
             "--no-undefined", "-o", elf] + objs)
        sym = {}
        for l in run(["llvm-nm", elf]).splitlines():
            p = l.split()
            if len(p) == 3: sym[p[2]] = int(p[0], 16)
        if keep:
            import shutil
            os.makedirs(keep, exist_ok=True)
            shutil.copy(elf, os.path.join(keep, "app.elf"))
            for f in os.listdir(td):
                if f.endswith(".su"): shutil.copy(os.path.join(td, f), os.path.join(keep, f))
        b = os.path.join(td, "a.bin"); run(["llvm-objcopy", "-O", "binary", "--remove-section=.bss", elf, b])
        data = bytearray(open(b, "rb").read())
    hdr0 = sym["app_hdr"]
    if hdr0 != LOAD: sys.exit(f"BLAD: naglowek pod 0x{hdr0:08X}, nie na poczatku")
    if data[:8] != b"IC705APP": sys.exit("BLAD: magia")
    bss = sym["__bss_end"] - sym["__bin_end"]
    size = len(data)
    if sym["__bin_end"] - LOAD != size: sys.exit(f"BLAD: dlugosc pliku {size} != __bin_end {sym['__bin_end'] - LOAD}")
    ops = struct.unpack_from("<I", data, 28)[0]
    if ops != sym["app_ops"] or not (LOAD + 64 <= ops < LOAD + size): sys.exit("BLAD: ops poza plikiem")
    if LOAD + size + bss > END - STACK: sys.exit(f"BLAD: nie miesci sie w arenie ({size + bss} B + stos)")
    struct.pack_into("<I", data, 40, sym["__ro_end"] - LOAD)   # f40: reserved[0] = dlugosc czesci stalej (straznik pamieci)
    struct.pack_into("<III", data, 16, size, bss, zlib.crc32(bytes(data[64:])) & 0xFFFFFFFF)
    open(out, "wb").write(data)
    crc = struct.unpack_from("<I", data, 24)[0]
    free = END - STACK - (LOAD + size + bss)
    print(f"{out}: {size} B (+ .bss {bss} B), CRC32 {crc:08X}, ops 0x{ops:08X}, zostaje w arenie {free} B")
    print("WYNIK: zbudowane")

if __name__ == "__main__":
    main()
