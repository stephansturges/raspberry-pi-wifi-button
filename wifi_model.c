#define _POSIX_C_SOURCE 200809L
#include "wifi_model.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* No labelled hand recordings needed. These are idealized shapes in the
 * normalized feature space, not measurements from a particular network.
 * Columns: bias, separation, novelty, -activity, step fit, settling,
 * -late fall, approach. See accepts() in wifi_button.c.
 *
 * The five positive anchors include a small cover after an approach, a
 * hand still settling, and three stronger holds. Four background anchors
 * represent a one-tick dip, return to a familiar level, rebound and fade.
 * They contribute six background examples in total to stabilize short
 * sessions. As observations accumulate the room dominates that class. */
static const double hand[][WB_TERMS] = {
    {1, 2, .5, -.25, .6, -.25, 0, 1},
    {1, 1,  2,   -1, .5,    1, 0, 0},
    {1, 2,  2, -.25,.75,   .5, 0, 0},
    {1, 2,  3,-1.25, .7,    0,-.5,-1},
    {1, 2,  3, -.25, .9,    1, 0, 1}
};
static const double room[][WB_TERMS] = {
    {1,  1,  1,   0, .7,   0, 0, 0},
    {1,  2,  0, -.5, .7,   0, 0, 0},
    {1,  2,  1,  -1, .6, -.5, 0,-1},
    {1,1.5,1.5,  -1, .4,   0,-1, 0}
};
#define COUNT(x) (sizeof(x) / sizeof((x)[0]))

static int valid(const struct wb_training *d)
{
    if (!d || !(d->hz == 5 || d->hz == 10 || d->hz == 20 || d->hz == 40))
        return 0;
    double n = d->gram[0];
    if (n < 0 || n > d->samples || floor(n) != n) return 0;
    for (unsigned i = 0; i < COUNT(d->gram); ++i)
        if (!isfinite(d->gram[i]) || fabs(d->gram[i]) > 9*n) return 0;
    double count = d->mixed[0];
    if (count < 0 || count > d->samples || floor(count) != count) return 0;
    for (unsigned i = 0; i < WB_TERMS; ++i)
        if (!isfinite(d->mixed[i]) || fabs(d->mixed[i]) > 3*count) return 0;
    return 1;
}

int wb_fit(const struct wb_training *d, struct wb_model *m)
{
    if (!m || !valid(d) || d->gram[0] < wb_required(1)) return -1;
    double a[WB_TERMS][WB_TERMS], target[WB_TERMS];
    *m = (struct wb_model){.hz = d->hz, .examples = (uint64_t)d->gram[0]};
    /* Class-balanced least squares, labels +1 for covers and -1 for
     * background. x[0] is always 1, so column zero also gives the means. */
    unsigned k = 0;
    for (unsigned i = 0; i < WB_TERMS; ++i) {
        for (unsigned j = 0; j <= i; ++j) {
            double pos = 0, neg = d->gram[k++];
            for (unsigned r = 0; r < COUNT(hand); ++r)
                pos += hand[r][i]*hand[r][j];
            for (unsigned r = 0; r < COUNT(room); ++r)
                neg += (6.0/COUNT(room))*room[r][i]*room[r][j];
            /* Give the local mean a quarter of one cover anchor's weight. This
             * keeps long sessions from drowning out the built-in shapes. */
            if (d->mixed[0] > 0) {
                pos += .25*(d->mixed[i]/d->mixed[0])*(d->mixed[j]/d->mixed[0]);
                pos /= COUNT(hand)+.25;
            } else pos /= COUNT(hand);
            neg /= d->gram[0] + 6;
            a[i][j] = a[j][i] = .5*(pos+neg);
            if (!j) target[i] = .5*(pos-neg);
        }
    }

    /* Center to leave the intercept unpenalized. Solve the seven small
     * nonnegative ridge equations by coordinate descent. For instance,
     * busier surroundings can never increase the score by themselves. */
    for (unsigned i = 1; i < WB_TERMS; ++i) {
        for (unsigned j = 1; j < WB_TERMS; ++j)
            a[i][j] -= a[i][0]*a[j][0];
        a[i][i] += .25;
        if (a[i][i] <= 0) return -1;
    }
    double *w = m->weight;
    for (int pass = 0; pass < 120; ++pass) {
        double largest = 0;
        for (unsigned i = 1; i < WB_TERMS; ++i) {
            double residual = target[i];
            for (unsigned j = 1; j < WB_TERMS; ++j)
                if (i != j) residual -= a[i][j]*w[j];
            double next = fmax(0, residual/a[i][i]);
            if (!isfinite(next) || next > 32) return -1;
            largest = fmax(largest, fabs(next-w[i]));
            w[i] = next;
        }
        if (largest < 1e-12) break;
    }
    for (unsigned i = 1; i < WB_TERMS; ++i) w[0] -= a[i][0]*w[i];
    return 0;
}

#ifndef __wasm__
/* Small, same-machine format. No RSSI values, wall times, network IDs
 * or trace files. The checksum detects accidental damage, not tampering. */
struct profile {
    unsigned char magic[8];
    struct wb_training data;
};
static const unsigned char magic[8] = {'W','F','B','R',2,0,0,0};

static uint32_t checksum(const struct profile *p)
{
    const unsigned char *bytes = (const unsigned char *)p;
    uint32_t hash = UINT32_C(2166136261);
    for (size_t i = 0; i < sizeof *p; ++i)
        hash = (hash ^ bytes[i])*UINT32_C(16777619);
    return hash;
}

int wb_profile_load(const char *path, struct wb_training *d, struct wb_model *m)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    struct profile p;
    uint32_t sum;
    int ok = fread(&p, sizeof p, 1, f) == 1 && fread(&sum, sizeof sum, 1, f) == 1
        && fgetc(f) == EOF && !ferror(f);
    if (fclose(f)) return -1;
    /* Version one stored the fitted weights in the last eight doubles.
     * Keep its real observations. Version two stores mixed sums there
     * instead and reconstructs the weights once on load. */
    if (!ok || sum != checksum(&p)) { errno = EINVAL; return -1; }
    if (p.magic[4] == 1) {
        p.magic[4] = magic[4];
        memset(p.data.mixed, 0, sizeof p.data.mixed);
    }
    if (memcmp(p.magic, magic, sizeof magic) || !valid(&p.data)) {
        errno = EINVAL;
        return -1;
    }
    *d = p.data;
    *m = (struct wb_model){.hz=d->hz, .examples=(uint64_t)d->gram[0]};
    if (m->examples >= wb_required(1) && wb_fit(d,m)) { errno = EINVAL; return -1; }
    return 0;
}

int wb_profile_save(const char *path, const struct wb_training *d)
{
    if (!valid(d)) { errno = EINVAL; return -1; }
    struct profile p = {.data = *d};
    memcpy(p.magic, magic, sizeof magic);
    uint32_t sum = checksum(&p);
    char *tmp = malloc(strlen(path) + sizeof ".XXXXXX");
    if (!tmp) return -1;
    strcpy(tmp, path);
    strcat(tmp, ".XXXXXX");
    int fd = mkstemp(tmp);
    if (fd < 0) { free(tmp); return -1; }
    int ok = write(fd, &p, sizeof p) == (ssize_t)sizeof p &&
             write(fd, &sum, sizeof sum) == (ssize_t)sizeof sum && !fsync(fd);
    if (close(fd)) ok = 0;
    if (ok) ok = !rename(tmp, path);
    int err = errno;
    if (!ok) unlink(tmp);
    free(tmp);
    errno = err;
    return ok ? 0 : -1;
}
#endif
