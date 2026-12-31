/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
#ifndef APP_STDIO_H
#define APP_STDIO_H
#define stderr ((void *)0)
int printf(const char *f, ...);
int fprintf(void *s, const char *f, ...);
#endif
