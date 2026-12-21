#ifndef WIFI_REVIEW_H
#define WIFI_REVIEW_H

#include "wifi_button.h"

/* Training and file access are separate from the portable sampler. */
struct wb_label {
    double x[3];
    int press;
};

int wb_review_fit(const struct wb_label *rows, size_t count, struct wb_review *out);
int wb_review_load(const char *path, struct wb_review *out);

#endif
