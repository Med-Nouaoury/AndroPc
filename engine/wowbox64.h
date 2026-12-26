// Included before every file of wowbox64.dll. Box64 expects MinGW's headers and we have Wine's:
// Wine defines these functions inline through a C library that wowbox64 cannot use. Box64 brings its own.
#ifndef __ASSEMBLER__
#include <stdarg.h>
#include <sys/types.h>
typedef __PTRDIFF_TYPE__ ssize_t;
#define snprintf wine_snprintf
#define strtoll wine_strtoll
#define strtoull wine_strtoull
#define strcasecmp wine_strcasecmp
#define strdup wine_strdup
#define __isnan wine_isnan
#define __isnanf wine_isnanf
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef __isnan
#undef __isnanf
#undef snprintf
#undef strtoll
#undef strtoull
#undef strcasecmp
#undef strdup
int snprintf(char *restrict, size_t, const char *restrict, ...);
long long strtoll(const char *restrict, char **restrict, int);
unsigned long long strtoull(const char *restrict, char **restrict, int);
int strcasecmp(const char *, const char *);
char *strdup(const char *);
void sincos(double, double *, double *);
#undef copysign
#define copysign(x, y) __builtin_copysign(x, y)
#undef isnan
#define isnan(x) __builtin_isnan(x)
#undef isinf
#define isinf(x) __builtin_isinf(x)
#undef isfinite
#define isfinite(x) __builtin_isfinite(x)
#undef isnormal
#define isnormal(x) __builtin_isnormal(x)
#undef signbit
#define signbit(x) __builtin_signbit(x)
#undef isgreater
#define isgreater(x, y) __builtin_isgreater(x, y)
#undef isgreaterequal
#define isgreaterequal(x, y) __builtin_isgreaterequal(x, y)
#undef isless
#define isless(x, y) __builtin_isless(x, y)
#undef islessequal
#define islessequal(x, y) __builtin_islessequal(x, y)
#undef isunordered
#define isunordered(x, y) __builtin_isunordered(x, y)
#endif
