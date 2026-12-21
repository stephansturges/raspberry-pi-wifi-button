/* Optional Linux input for motion-check. Print only elapsed time and
 * the signal of the already-associated interface. No profile or actions. */
#define _POSIX_C_SOURCE 200809L
#include "wifi_linux.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(int argc, char **argv)
{
    char *end;
    errno = 0;
    long seconds = argc >= 2 ? strtol(argv[1],&end,10) : 0;
    if (argc < 2 || argc > 3 || errno || *end || seconds <= 0) {
        fputs("Usage: record-room SECONDS [interface]\n",stderr);
        return 1;
    }
    wb_radio *r = wb_radio_open(argc == 3 ? argv[2] : "wlan0");
    if (!r) { perror("Wi-Fi"); return 1; }
    struct timespec start, next, now;
    if (clock_gettime(CLOCK_MONOTONIC,&start)) { perror("clock"); return 1; }
    next = start;
    double last = 0;
    int rc = 1;
    for (;;) {
        int changed;
        int dbm = wb_radio_read(r,&changed);
        if (clock_gettime(CLOCK_MONOTONIC,&now)) { perror("clock"); break; }
        double t = (now.tv_sec-start.tv_sec)+(now.tv_nsec-start.tv_nsec)*1e-9;
        if (t >= seconds) { rc = fflush(stdout) == EOF; break; }
        if (!dbm || changed || wb_radio_retuned(r) || t-last >= 3./WB_HZ) {
            fputs("Link or sampling interrupted. Discard this clip and try again.\n",stderr);
            break;
        }
        if (printf("%.6f %d\n",t,dbm) < 0) break;
        last = t;
        do {
            next.tv_nsec += 1000000000L/WB_HZ;
            if (next.tv_nsec >= 1000000000L) {
                next.tv_nsec -= 1000000000L;
                ++next.tv_sec;
            }
        } while (next.tv_sec < now.tv_sec ||
                 (next.tv_sec == now.tv_sec && next.tv_nsec <= now.tv_nsec));
        int err = clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&next,NULL);
        if (err) { errno = err; perror("clock"); break; }
    }
    wb_radio_close(r);
    return rc;
}
