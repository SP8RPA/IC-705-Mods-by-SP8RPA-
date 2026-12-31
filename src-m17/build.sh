#!/bin/sh
# IC-705 Mods -- Modified firmware by SP8RPA
# Copyright (C) 2026 SP8RPA
# SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md)
# Builds M17.BIN.  Needs clang, lld, llvm (tested with 18), python3.   usage: src-m17/build.sh [output file]
set -e
O=$(realpath -m "${1:-out/M17.BIN}"); mkdir -p "$(dirname "$O")"; cd "$(dirname "$0")"
L=m17/third_party/libm17; C2=m17/third_party/codec2
S="apps/m17_app/m17_app.c m17/c/m17tx.c m17/c/m17_c2glue.c"
for f in codec2 quantise lpc lsp sine nlp interp phase postfilter codec2_fft kiss_fft kiss_fftr pack newamp1 mbest; do S="$S $C2/src/$f.c"; done
S="$S $(ls $C2/codebook_gen/*.c) m17/c/m17rx.c $L/m17.c $(ls $L/*/*.c | grep -v payload/lsf.c)"
D=""; for d in S2MIC HYB MICPATCH DSPMUTE MPTHUNK NOGPS S2FIR DGSW MICQAUX S2GMAX=64 S2RINGC S2ATT S2HPLOW S2TGT=6000 FRDUMP PEQ=220 NOCAP EOT=1 ROW SIMPLE FS; do D="$D -D M17APP_$d"; done
python3 -I apps/build_app.py "$O" $S -I apps -I $L -I m17/c -I m17/c/armshim -I m17/c/c2shim -I $C2/inc -I $C2/src \
  -D CODEC2_MODE_EN_DEFAULT=0 -D CODEC2_MODE_3200_EN=1 $D \
  --fast kiss_fft.c --fast kiss_fftr.c --fast sine.c --fast quantise.c --fast codec2.c --fast phase.c --thumb m17_app.c
