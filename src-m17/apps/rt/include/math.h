/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
#ifndef APP_MATH_H
#define APP_MATH_H
#define M_PI 3.14159265358979323846
double sin(double x); double cos(double x); double sqrt(double x); double floor(double x); double fabs(double x);
float sinf(float x); float cosf(float x); float sqrtf(float x); float fabsf(float x);
float log10f(float x); float logf(float x); long lrintf(float x);
#endif
