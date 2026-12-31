# Third-party components and credits

| Part | Used in | Author | Licence |
|---|---|---|---|
| ft8_lib | `FT8.BIN` | Kārlis Goba | MIT |
| KISS FFT | `FT8.BIN`, `M17.BIN` | Mark Borgerding | BSD-3-Clause |
| DeepCW `model_narrow`, converted to 8 bit | `CWNET.BIN` | e04 | MIT |
| libm17 | `M17.BIN` | M17 Project | GPL-2.0-or-later (used under version 3) |
| Codec 2 | `M17.BIN` | David Rowe and contributors | LGPL-2.1 |
| dmr-vocoder (AMBE+2 compatible codec), decoder ported from mbelib | `DMR.BIN` | Junqiang Shi, VA3BPF / BG8AM; mbelib Author | BSD-style, **no commercial use**; mbelib ISC (`licenses/dmr-vocoder.txt`) |
| IC-705 update file format | `tools/make_firmware.py`, `patcher.js` | Dawid SQ6EMM | MIT |

Licence texts are in `licenses/`. The complete source of `M17.BIN` is in `src-m17/` at <https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA->.

## DMR voice codec and patents

`DMR.BIN` is a separate program and is not covered by the GPL. AMBE+2 is technology of Digital Voice Systems, Inc.
(DVSI). No patent rights are granted with this software. Patents may still be in force in some countries, in
particular in the United States. Checking whether you may use it where you live is your responsibility.
Not affiliated with or endorsed by DVSI.

Thanks to BI1BIF, SQ6EMM and VA3BPF / BG8AM (Open705), whose IC-705 work showed what is possible.

**No Icom firmware is included.** You need your own copy of the official `705E140` file from Icom.
Not affiliated with or endorsed by Icom. Icom and IC-705 are trademarks of Icom Inc.
