/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
#ifndef APP_STDLIB_H
#define APP_STDLIB_H
#include <stddef.h>
int atoi(const char *s);
void *malloc(size_t n);         /* zawsze 0: funkcje z karty dostaja pamiec od gospodarza */
void free(void *p);
void exit(int c);
int abs(int x);
#endif
