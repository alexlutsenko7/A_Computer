/* q2fix.h -- forced into every Quake II file (-include): fread through the port's file layer, and the math */
/* functions in single precision (the CPU has a */
/* single-precision FPU; double precision would be software) */
#ifndef Q2FIX_H
#define Q2FIX_H
#include <math.h>
#include <stdio.h>
#define sqrt(x) sqrtf(x)
#define sin(x) sinf(x)
#define cos(x) cosf(x)
#define tan(x) tanf(x)
#define atan(x) atanf(x)
#define atan2(y, x) atan2f(y, x)
#define asin(x) asinf(x)
#define acos(x) acosf(x)
#define floor(x) floorf(x)
#define ceil(x) ceilf(x)
#define fabs(x) fabsf(x)
#define pow(x, y) powf(x, y)
/* fread of a file goes straight into the caller's memory, not 1 KB at a time (q2_files.c) */
#define fread lq_fread
size_t lq_fread(void *p_buf, size_t ui_size, size_t ui_count, FILE *ps_stream);
#endif
