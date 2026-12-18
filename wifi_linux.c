#define _POSIX_C_SOURCE 200809L
#include "wifi_linux.h"

#include <errno.h>
#include <linux/wireless.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

struct wb_radio {
    int fd;
    char name[IFNAMSIZ];
    unsigned char ap[6];
    int associated;
    struct timespec next;
};

wb_radio *wb_radio_open(const char *name)
{
    if (!name || !*name || strlen(name) >= IFNAMSIZ) {
        errno = EINVAL;
        return NULL;
    }
    wb_radio *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (r->fd < 0) {
        int error = errno;
        free(r);
        errno = error;
        return NULL;
    }
    strcpy(r->name, name);
    return r;
}

void wb_radio_close(wb_radio *r)
{
    if (!r) return;
    close(r->fd);
    free(r);
}

int wb_radio_read(wb_radio *r, int *changed)
{
    struct iwreq q = {0};
    struct iw_statistics stats = {0};
    static const unsigned char none[6] = {0};
    static const unsigned char broadcast[6] = {255,255,255,255,255,255};
    if (changed) *changed = 0;
    memcpy(q.ifr_name, r->name, IFNAMSIZ);
    if (ioctl(r->fd, SIOCGIWAP, &q) < 0) return 0;
    const char *ap = q.u.ap_addr.sa_data;
    if (!memcmp(ap, none, 6) || !memcmp(ap, broadcast, 6)) {
        errno = ENOLINK;
        return 0;
    }
    if (changed && r->associated) *changed = memcmp(r->ap, ap, 6) != 0;
    memcpy(r->ap, ap, 6);
    r->associated = 1;

    memset(&q.u, 0, sizeof q.u);
    q.u.data.pointer = &stats;
    q.u.data.length = sizeof stats;
    if (ioctl(r->fd, SIOCGIWSTATS, &q) < 0) return 0;
    unsigned flags = stats.qual.updated;
    if (!(flags & IW_QUAL_DBM) || (flags & IW_QUAL_LEVEL_INVALID) ||
        stats.qual.level <= 128) {
        errno = ENODATA;
        return 0;
    }
    return (int)stats.qual.level - 256;
}

/* Absolute timer, no drift from ioctl time. After a delayed read or a
 * slow consumer, skip missed ticks instead of filling the gap with copies. */
static void advance(struct timespec *t)
{
    t->tv_nsec += 1000000000L / WB_HZ;
    if (t->tv_nsec >= 1000000000L) {
        t->tv_nsec -= 1000000000L;
        ++t->tv_sec;
    }
}

enum wb_event wb_wait(wb_button *b, wb_radio *r, unsigned max_samples)
{
    while (max_samples--) {
        if (r->next.tv_sec || r->next.tv_nsec) {
            int rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &r->next, NULL);
            if (rc) { errno = rc; return WB_NONE; }
        }
        int changed;
        int dbm = wb_radio_read(r, &changed);
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        advance(&r->next);
        if (r->next.tv_sec < now.tv_sec ||
            (r->next.tv_sec == now.tv_sec && r->next.tv_nsec <= now.tv_nsec)) {
            r->next = now;
            advance(&r->next);
        }
        if (changed) {
            wb_reset(b);
            return WB_RESET;
        }
        enum wb_event e = wb_feed(b, now.tv_sec + now.tv_nsec * 1e-9, dbm);
        if (e != WB_NONE) return e;
    }
    return WB_NONE;
}
