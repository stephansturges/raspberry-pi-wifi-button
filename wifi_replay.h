#ifndef WIFI_REPLAY_H
#define WIFI_REPLAY_H

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WB_REPLAY_SAMPLE = 1, WB_REPLAY_RETUNE = 2 };

/* A reading, EOF (0) or bad input (-1). Never accept a truncated line
 * as a second observation. A zero dBm field denotes a gap. */
static inline int wb_read_sample(FILE *input, double *time, int *signal)
{
    char line[128], *sep, *end;
    if (!fgets(line,sizeof line,input)) return ferror(input) ? -1 : 0;
    if (!strchr(line,'\n') && !feof(input)) return -1;
    double t = strtod(line,&sep);
    if (sep == line || !isfinite(t) || !isspace((unsigned char)*sep)) return -1;
    long dbm = strtol(sep,&end,10);
    if (sep == end || dbm < -127 || dbm > 0) return -1;
    int kind = WB_REPLAY_SAMPLE;
    if (isspace((unsigned char)*end)) {
        while (isspace((unsigned char)*end)) ++end;
        if (dbm && !strncmp(end,"retune",6)) {
            end += 6;
            while (isspace((unsigned char)*end)) ++end;
            kind = WB_REPLAY_RETUNE;
        }
    }
    if (*end) return -1;
    *time = t;
    *signal = (int)dbm;
    return kind;
}
#endif
