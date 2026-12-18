#ifndef WIFI_MOTION_H
#define WIFI_MOTION_H

/* A small model of a hand moving over an antenna. It describes relative
 * signal loss, never an absolute trigger in dBm. It is an approximation,
 * not a propagation model of a particular board, case or hand. */
#include <math.h>
#include <stdint.h>
#ifdef WB_MOTION_LAB
#include "wifi_button.h"
int wb_start_motion_training(wb_button *button, struct wb_training *data);
#endif

struct wb_motion {
    double land, hold, lift, settle;
    double contact, resting, fraction;
};

/* A local sequence gives replay and resumed training reproducible draws.
 * Each window has its own seed, independent of which examples were kept. */
static inline double wb_draw(uint32_t *s)
{
    *s = *s * UINT32_C(1664525) + UINT32_C(1013904223);
    return (*s >> 8) * (1.0/16777216);
}

static inline struct wb_motion wb_hand(uint32_t index, double scale)
{
    uint32_t s = (index + 1) * UINT32_C(2654435761);
    /* Scramble neighboring training windows before the linear draws. */
    s ^= s >> 16;
    struct wb_motion m;
    m.land = .08 + .56*wb_draw(&s);
    m.hold = 2.1 + 1.1*wb_draw(&s);
    m.lift = .12 + .48*wb_draw(&s);
    m.settle = .2 + .6*wb_draw(&s);
    /* Favor light touches. Vary how firmly the hand first lands, then
     * let it settle. Store the fraction of received power obscured. */
    double u = wb_draw(&s);
    double depth = (2 + 5*u*u)*scale;
    double initial = depth*(.72 + .52*wb_draw(&s));
    m.contact = 1 - pow(10, -.1*initial);
    m.resting = 1 - pow(10, -.1*depth);
    m.fraction = wb_draw(&s);
    return m;
}

/* Cubic motion with zero velocity at each end. */
static inline double wb_ease(double u)
{
    return u <= 0 ? 0 : u >= 1 ? 1 : u*u*(3 - 2*u);
}

/* t is seconds since the hand started descending. Mix in power space
 * before rounding back to the driver's integer ticks. The unknown
 * fraction of a tick stays fixed for a gesture. A missing read stays
 * missing, and we never change the timing or invent a new background. */
static inline int wb_overlay(const struct wb_motion *m, double t, int dbm)
{
    if (!dbm || t <= 0 || t >= m->land + m->hold + m->lift) return dbm;
    double age = t - m->land;
    double blocked = m->contact + (m->resting-m->contact)*wb_ease(age/m->settle);
    blocked *= wb_ease(t/m->land) * wb_ease((m->hold+m->lift-age)/m->lift);
    double power = fmax(1e-12, 1-blocked);
    int reading = dbm - (int)(m->fraction - 10*log10(power));
    return reading < -127 ? -127 : reading;
}
#endif
