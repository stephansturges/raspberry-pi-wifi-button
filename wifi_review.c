#include "wifi_review.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>

/* Fit a monotone linear separator. Search the positive weight triangle
 * in 1/16 increments and maximize the distance between the closest
 * examples of each class. No epochs, random seed or solver dependency.
 * Refuse overlapping labels instead of silently choosing which to lose. */
int wb_review_fit(const struct wb_label *rows, size_t count, struct wb_review *out)
{
    size_t npos = 0;
    if (!rows || !out) return -1;
    for (size_t i = 0; i < count; ++i) {
        if (rows[i].press != 0 && rows[i].press != 1) return -1;
        npos += rows[i].press;
        for (int j = 0; j < 3; ++j)
            if (!isfinite(rows[i].x[j]) || rows[i].x[j] < 0 || rows[i].x[j] > 256)
                return -1;
    }
    if (npos < 2 || count-npos < 2) return -1;
    struct wb_review result = {0};
    double best = 0;
    for (int a = 0; a <= 16; ++a) {
        for (int b = 0; b <= 16-a; ++b) {
            int c = 16-a-b;
            double length = sqrt(a*a+b*b+c*c);
            struct wb_review r = {.weight = {a/length,b/length,c/length}};
            double high = -INFINITY, low = INFINITY;
            for (size_t i = 0; i < count; ++i) {
                double y = wb_review_margin(&r,rows[i].x);
                if (rows[i].press) low = fmin(low,y);
                else high = fmax(high,y);
                if (low-high <= best) break;
            }
            if (low-high > best) {
                best = low-high;
                /* If every recorded touch is very strong, stay within
                 * half a noise unit of the hardest background example. */
                r.cutoff = high + fmin(.5,best/2);
                result = r;
            }
        }
    }
    if (best < 1e-6) return -1;
    *out = result;
    return 0;
}

int wb_review_load(const char *path, struct wb_review *out)
{
    FILE *f = fopen(path,"r");
    if (!f) return -1;
    struct wb_review r = {0};
    char extra;
    int n = fscanf(f,"WBR1 %lf %lf %lf %lf %c",&r.weight[0],&r.weight[1],&r.weight[2],
                   &r.cutoff,&extra);
    int ok = n == 4 && !ferror(f);
    if (fclose(f)) return -1;
    double sum = 0;
    for (int i = 0; i < 3; ++i) {
        if (!(r.weight[i] >= 0 && r.weight[i] <= 1)) ok = 0;
        sum += r.weight[i]*r.weight[i];
    }
    if (!ok || fabs(sum-1) > 1e-6 || !(r.cutoff > 0 && r.cutoff <= 512)) {
        errno = EINVAL;
        return -1;
    }
    *out = r;
    return 0;
}
