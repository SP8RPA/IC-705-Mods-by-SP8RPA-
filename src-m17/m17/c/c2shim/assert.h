/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
/* assert.h dla Codec 2 w module radia: asercje wylaczone (brak stdio/abort w module). */
#ifndef C2SHIM_ASSERT_H
#define C2SHIM_ASSERT_H
#define assert(x) ((void)0)
#endif
