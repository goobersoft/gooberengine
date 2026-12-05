/* version - the engine's version is the day it was compiled, as YYYY-MM-DD.
 * The Makefile recompiles this file whenever any other object changes, so an
 * incremental build gets today's date too. */
#include "engine.h"
#include <stdio.h>
#include <string.h>

const char *ge_version(void) {
    static char v[16];
    if (!v[0]) {
        const char *d = __DATE__;       /* "Mmm dd yyyy", the day padded with a space */
        static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
        int m = 0;
        while (m < 11 && strncmp(months + m * 3, d, 3)) m++;
        snprintf(v, sizeof v, "%.4s-%02d-%c%c", d + 7, m + 1, d[4] == ' ' ? '0' : d[4], d[5]);
    }
    return v;
}
