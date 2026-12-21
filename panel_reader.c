/* Optional calibration feed. Reports readings and events without running actions.
 * Open just the current interface. Never send a network identifier. */
#define _POSIX_C_SOURCE 200809L
#include "wifi_linux.h"
#include "wifi_model.h"
#include "wifi_review.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 5) {
        fputs("Use calibrate.py to start the local calibration feed.\n",stderr);
        return EXIT_FAILURE;
    }
    char *end;
    double gain = strtod(argv[2],&end);
    struct wb_model model = {0};
    struct wb_training data;
    struct wb_review review = {0};
    wb_button *b = wb_create(WB_HZ);
    if (!b || *end || wb_set_sensitivity(b,gain) ||
        (*argv[3] && (wb_profile_load(argv[3],&data,&model) || wb_set_model(b,&model) ||
        (*argv[4] && wb_review_load(argv[4],&review)) || wb_set_review(b,&review)))) {
        fputs("Check the saved sensitivity and local models.\n",stderr);
        wb_destroy(b);
        return EXIT_FAILURE;
    }
    wb_radio *r = wb_radio_open(argv[1]);
    if (!r) {
        perror("Wi-Fi");
        wb_destroy(b);
        return EXIT_FAILURE;
    }
    double last = 0;
    setvbuf(stdout,NULL,_IOLBF,0);
    for (;;) {
        struct wb_sample s;
        enum wb_event e = wb_wait_sample(b,r,&s);
        if (!s.at) continue;
        int flags = (s.changed ? 1 : 0) | (s.retuned ? 2 : 0) |
                    (last && s.at-last>=3./WB_HZ ? 4 : 0);
        last = s.at;
        if (printf("%.6f %d %d %d",s.at,s.dbm,flags,e)<0) break;
        if (model.examples && (e==WB_PRESS || e==WB_FILTERED)) {
            const struct wb_info *o = wb_info(b);
            const double *x = review.last;
            if (printf(" %.3f %.3f %.17g %.17g %.17g",o->duration,o->depth,x[0],x[1],x[2])<0)
                break;
        }
        if (putchar('\n')==EOF) break;
    }
    wb_radio_close(r);
    wb_destroy(b);
    return EXIT_FAILURE;
}
