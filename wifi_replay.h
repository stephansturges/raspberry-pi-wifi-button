#ifndef WIFI_REPLAY_H
#define WIFI_REPLAY_H

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One reading, EOF or bad input. Never accept a truncated line as a
 * second observation. Zero denotes a gap in the associated link. */
static inline int wb_read_sample(FILE *input, double *time, int *signal)
{
    char line[128], *sep, *end;
    if (!fgets(line,sizeof line,input)) return ferror(input) ? -1 : 0;
    if (!strchr(line,'\n') && !feof(input)) return -1;
    double t = strtod(line,&sep);
    if (sep == line || !isfinite(t) || !isspace((unsigned char)*sep)) return -1;
    long dbm = strtol(sep,&end,10);
    if (sep == end || dbm < -127 || dbm > 0) return -1;
    while (isspace((unsigned char)*end)) ++end;
    if (*end) return -1;
    *time = t;
    *signal = (int)dbm;
    return 1;
}
#endif
