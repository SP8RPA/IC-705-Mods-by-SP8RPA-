/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */

#ifndef C2SHIM_MATH_H
#define C2SHIM_MATH_H
#include_next <math.h>
float acosf(float x); float floorf(float x); float expf(float x); float powf(float x, float y);
float atan2f(float y, float x); float ceilf(float x); float roundf(float x); float log2f(float x);
float tanf(float x); float atanf(float x); float exp2f(float x);
double exp(double x); double log(double x); double pow(double x, double y); double atan2(double y, double x);
double log10(double x); double ceil(double x); double round(double x); double acos(double x);
#endif
