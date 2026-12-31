/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
/* stdlib.h dla Codec 2 w module radia: pamiec przekierowana do sterty gospodarza (m17_c2glue.c).
 * Ten katalog jest na sciezce -I tylko przy budowie M17.BIN; pliki modulu nie wolaja malloc. */
#ifndef C2SHIM_STDLIB_H
#define C2SHIM_STDLIB_H
#include_next <stdlib.h>
void *c2_malloc(size_t n); void *c2_calloc(size_t n, size_t m); void c2_free(void *p);
#define malloc c2_malloc
#define calloc c2_calloc
#define free   c2_free
#endif
