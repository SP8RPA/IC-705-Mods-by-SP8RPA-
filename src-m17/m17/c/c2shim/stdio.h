/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
/* stdio.h dla Codec 2 w module radia: typ FILE i fwrite (atrapa w m17_c2glue.c; pliki tylko w trybach
 * diagnostycznych Codec 2, u nas nieuzywanych). */
#ifndef C2SHIM_STDIO_H
#define C2SHIM_STDIO_H
#include_next <stdio.h>
#include <stddef.h>
typedef void FILE;
size_t fwrite(const void *p, size_t s, size_t n, FILE *f);
size_t fread(void *p, size_t s, size_t n, FILE *f);
FILE *fopen(const char *name, const char *mode);
int fclose(FILE *f);
#endif
