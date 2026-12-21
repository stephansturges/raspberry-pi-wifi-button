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
    int dbm, channel, known;
    unsigned char checked, retuned, pending, held;
    unsigned until_check;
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

static int signal_dbm(wb_radio *r, int *changed)
{
    struct iwreq q = {0};
    struct iw_statistics stats = {0};
    static const unsigned char none[6] = {0};
    static const unsigned char broadcast[6] = {255,255,255,255,255,255};
    memcpy(q.ifr_name, r->name, IFNAMSIZ);
    if (ioctl(r->fd, SIOCGIWAP, &q) < 0) return 0;
    const char *ap = q.u.ap_addr.sa_data;
    if (!memcmp(ap, none, 6) || !memcmp(ap, broadcast, 6)) {
        errno = ENOLINK;
        return 0;
    }
    if (r->associated) *changed = memcmp(r->ap, ap, 6) != 0;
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

/* WEXT can return a channel number or a frequency in Hz, m * 10^e.
 * Normalize common 2.4 and 5 GHz channels to the same numbering.
 * Keep other frequencies in MHz so overlapping channel numbers in
 * different bands do not hide a change. Zero means unavailable. */
static int channel_id(wb_radio *r)
{
    struct iwreq q = {0};
    memcpy(q.ifr_name, r->name, IFNAMSIZ);
    if (ioctl(r->fd, SIOCGIWFREQ, &q) < 0) return 0;
    int m = q.u.freq.m, e = q.u.freq.e;
    if (m <= 0 || e < 0 || e > 9) return 0;
    if (!e && m <= 255) return m;
    while (e < 6) { m /= 10; ++e; }
    while (e > 6 && m < 10000) { m *= 10; --e; }
    if (e != 6 || m < 1000 || m >= 10000) return 0;
    if (m == 2484) return 14;
    if (m >= 2412 && m <= 2472 && (m-2407)%5 == 0) return (m-2407)/5;
    if (m >= 5160 && m <= 5895 && m%5 == 0) return (m-5000)/5;
    return m;
}

int wb_radio_read(wb_radio *r, int *changed)
{
    int roam = 0;
    int dbm = signal_dbm(r, &roam);
    if (changed) *changed = roam;
    r->retuned = r->checked = 0;
    if (roam) r->held = 0;
    if (!dbm || roam) {
        r->channel = r->known = r->pending = 0;
        r->until_check = 0;
    }
    if (!dbm) return 0;

    /* Poll our own link about once a second. Also check jumps larger
     * than one RSSI tick, and any rise or fall under a held hand.
     * Unsupported drivers keep working with signal strength alone. */
    if (!r->until_check || (r->channel && abs(dbm-r->dbm) > (r->held ? 0 : 1))) {
        r->checked = 1;
        r->channel = channel_id(r);
        r->until_check = WB_HZ;
        if (r->channel) {
            r->retuned = r->known && r->known != r->channel;
            r->known = r->channel;
        }
    }
    --r->until_check;
    r->dbm = dbm;
    return dbm;
}

int wb_radio_retuned(const wb_radio *r) { return r->retuned; }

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

static enum wb_event wait_for(wb_button *b, wb_radio *r, unsigned max_samples,
                              struct wb_sample *sample)
{
    while (max_samples--) {
        if (r->next.tv_sec || r->next.tv_nsec) {
            int rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &r->next, NULL);
            if (rc) { errno = rc; return WB_NONE; }
        }
        /* Recheck the channel on ticks close enough to confirm the
         * hold, even when the signal has stopped changing. */
        if (r->pending && r->known && wb_info(b)->duration >= WB_HOLD - 4./WB_HZ)
            r->until_check = 0;
        int changed;
        int dbm = wb_radio_read(r, &changed);
        int error = dbm ? 0 : errno;
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        advance(&r->next);
        if (r->next.tv_sec < now.tv_sec ||
            (r->next.tv_sec == now.tv_sec && r->next.tv_nsec <= now.tv_nsec)) {
            r->next = now;
            advance(&r->next);
        }
        double t = now.tv_sec + now.tv_nsec * 1e-9;
        if (sample)
            *sample = (struct wb_sample){t,dbm,changed,error,r->channel,r->checked,r->retuned};
        if (changed) {
            wb_reset(b);
            return WB_RESET;
        }
        enum wb_event e = r->retuned ? wb_retune(b,t,dbm) : wb_feed(b,t,dbm);
        if (e != WB_NONE) {
            r->pending = e == WB_BEGIN;
            if (e == WB_PRESS) r->held = 1;
            if (e == WB_REARMED || e == WB_RESET) r->held = 0;
            return e;
        }
    }
    return WB_NONE;
}

enum wb_event wb_wait(wb_button *b, wb_radio *r, unsigned max_samples)
{
    return wait_for(b,r,max_samples,NULL);
}

enum wb_event wb_wait_sample(wb_button *b, wb_radio *r, struct wb_sample *sample)
{
    if (sample) sample->at = 0;
    return wait_for(b,r,1,sample);
}
