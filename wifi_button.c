#include "wifi_button.h"
#ifdef WB_MOTION_LAB
#include "wifi_motion.h"
#endif

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* All amplitudes below are *differences*. The observation unit is one
 * integer dBm tick. There is no assumed access point power or distance. */
#define EDGE 0.4
#define TICK 1.0
enum { RAW = 5 * WB_HZ, HISTORY = 24 * WB_HZ, BINS = 10, STEPS = 256 };
enum phase { LEARNING, ARMED, PENDING, HELD };

struct wb_button {
    struct wb_info out;
    enum phase phase;
    uint16_t hz, n, used, count, head, dips, pos;
    uint8_t lifted, realigned, channel_drop, retuned_held;
    uint16_t recovery_samples;
    double time[RAW];
    /* Each pending level is a median of whole dBm readings in [-127,-1].
     * Store the drop from -64 in half ticks, so the exact range fits in
     * one signed byte. A new reference then shifts every depth at once. */
    int8_t dip[2 * WB_HZ + 3];
    int8_t value[2 * RAW];
    /* The window before the current one is its exact median n samples ago. */
    int8_t delay[WB_HZ*2/5];
    uint8_t slot;
    /* Half-tick medians can shift by quarter ticks after release.
     * Each fall is only ever used as a histogram index. Keep separate
     * arrays so alignment doesn't cost a byte per historical sample. */
    int16_t level4[HISTORY];
    uint8_t fall[HISTORY];
    double last, refresh, guard, start, last_press, rearmed, noise, last_short, short_depth, bias;
    double sensitivity, covered, weak, activity;
    struct wb_model model;
    struct wb_training *training;
    struct wb_review *review;
#ifdef WB_MOTION_LAB
    int simulate;
#endif
};

static double min2(double a, double b) { return a < b ? a : b; }
static double max2(double a, double b) { return a > b ? a : b; }
static int ai(const wb_button *b) { return b->model.examples || b->training; }

/* Keep timestamps in a ring. Mirror only the one-byte readings, so every
 * median window stays contiguous without sliding five seconds per read. */
static double stamp(const wb_button *b, unsigned i)
{
    unsigned k = b->pos + i;
    return b->time[k < RAW ? k : k-RAW];
}

/* Collect and score the same candidates at every AI setting. Changing
 * the dial moves the decision boundary without changing the inputs the
 * model learned from. Classic keeps its original amplitude/speed dial. */
static double gain(const wb_button *b) { return ai(b) ? 2 : b->sensitivity; }

/* Tiny windows. No heap allocations while sampling. */
static double quant(const double *x, unsigned n, double q)
{
    double a[2 * BINS];
    if (!n || n > sizeof a/sizeof a[0]) return NAN;
    for (unsigned i = 0; i < n; ++i) {
        unsigned j = i;
        while (j && a[j-1] > x[i]) { a[j] = a[j-1]; --j; }
        a[j] = x[i];
    }
    if (q == .5) return (a[(n-1)/2] + a[n/2]) * .5;
    return a[(unsigned)(q * (n-1) + .5)];
}

/* Raw RSSI arrives as signed whole dBm. Sort those bytes directly,
 * keeping fractional precision only for medians and derived values. */
static void order_raw(int8_t *a, const int8_t *x, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        unsigned j = i;
        while (j && a[j-1] > x[i]) { a[j] = a[j-1]; --j; }
        a[j] = x[i];
    }
}

static double raw_rank(const int8_t *a, unsigned n, double q)
{
    if (q == .5) return (a[(n-1)/2] + a[n/2]) * .5;
    return a[(unsigned)(q * (n-1) + .5)];
}

static double raw_quant(const int8_t *x, unsigned n, double q)
{
    int8_t a[RAW];
    if (!n || n > RAW) return NAN;
    order_raw(a,x,n);
    return raw_rank(a,n,q);
}

/* Read all three quantiles from a single sort of the two-second
 * approach. The previous window overlaps heavily at high sample rates. */
static double anchor_level(const int8_t *prev, unsigned length, double *spread)
{
    int8_t a[2 * WB_HZ];
    order_raw(a,prev,length);
    *spread = raw_rank(a,length,.75)-raw_rank(a,length,.25);
    return raw_rank(a,length,.5);
}

static unsigned bin(double x)
{
    return (unsigned)min2(STEPS-1, max2(0, 2*x + .5));
}

static unsigned rank_bin(const uint16_t *hist, unsigned kth)
{
    for (unsigned i = 0; i < STEPS; ++i) {
        if (kth < hist[i]) return i;
        kth -= hist[i];
    }
    return STEPS-1;
}

static unsigned past(const wb_button *b, unsigned i)
{
    return (b->head + HISTORY - 1 - i) % HISTORY;
}

/* Convert quarter-tick history to nearest half-tick bins using integers. */
static unsigned half_bin(int quarter)
{
    if (quarter <= 0) return 0;
    unsigned index = (unsigned)(quarter+1)/2;
    return index < STEPS ? index : STEPS-1;
}

/* Separate the slow room distribution from the immediate pre-edge level.
 * The last hold-length of readings stays out of these statistics, so a
 * hand cannot set its own threshold. Increasing signal followed by a
 * return to normal only counts for the part below the room level. */
static void calibrate(wb_button *b)
{
    uint16_t levels[STEPS] = {0};
    unsigned lag = (unsigned)(WB_HOLD*b->hz);
    unsigned count = b->count - lag;
    /* Each bin holds at most 24 * 40 readings. Walk the ring directly
     * and avoid a division at each historical reading. */
    unsigned first = past(b,lag), k = first;
    for (unsigned i = 0; i < count; ++i) {
        ++levels[half_bin(-b->level4[k])];
        k = k ? k-1 : HISTORY-1;
    }
    double ref = -.25*(rank_bin(levels, (count-1)/2) + rank_bin(levels, count/2));
    int cap4 = (int)(4*ref) + 2;
    b->out.reference = ref;
    b->weak = -.5*rank_bin(levels, (unsigned)(.90*(count-1)+.5));
    /* Reuse the same 512-byte scratch histogram. Falls at or below
     * one tick cannot raise either threshold above its minimum. */
    uint16_t *falls = levels;
    memset(falls,0,sizeof levels);
    unsigned small = count;
    k = first;
    for (unsigned i = 0; i < count; ++i) {
        unsigned fall = b->fall[k];
        if (fall > 2) {
            unsigned cap = half_bin(cap4 - b->level4[k]);
            ++falls[fall < cap ? fall : cap];
            --small;
        }
        k = k ? k-1 : HISTORY-1;
    }
    falls[0] += small;
    b->noise = max2(TICK, rank_bin(falls, (unsigned)(.90*(count-1)+.5))*.5);
    double fast = rank_bin(falls, (unsigned)(.98*(count-1)+.5))*.5;
    /* Gain scales the relative amplitude and slope thresholds. Stay above
     * a single integer RSSI tick, since ordinary rounding often produces
     * a persistent one-tick step. It cannot reliably indicate a gesture. */
    b->out.margin = max2(TICK*1.25, (b->noise + TICK/2) / gain(b));
    b->out.min_speed = max2(TICK*1.25, (max2(b->noise+TICK/2,fast) + TICK/4) / gain(b)) / EDGE;
    b->refresh = b->last + EDGE/2 - .5/b->hz;
}

/* Residual energy of fitting y = intercept + slope*x to a time series.
 * A step has two flat regions. A fade is a line, possibly after a
 * steady approach. Only a falling signal can be a button press. */
static double residual(const double *y, int onset, int width)
{
    double sx=0, sy=0, xx=0, xy=0, yy=0;
    const int size = 2*BINS;
    for (int i = 0; i < size; ++i) {
        double x = max2(0, i - onset);
        if (width) x = min2(x, width);
        double v = y[i] - y[0];
        sx += x; sy += v; xx += x*x; xy += x*v; yy += v*v;
    }
    xx -= sx*sx/size;
    xy -= sx*sy/size;
    yy -= sy*sy/size;
    if (width && xy >= 0) return INFINITY;
    return max2(0, yy - xy*xy/xx);
}

/* A gradual approach can level out before the hold ends. Compare raw
 * ramps lasting 1.6 to 2.8 seconds with steps of at most one second.
 * Require a clear win unless the slow fit is within half the noise. */
static int smooth_fade(const double *y, double noise)
{
    double slow = INFINITY, quick = INFINITY;
    double energy = 2*BINS*noise*noise;
    for (int w = BINS-2; w <= BINS+4; w += 2)
        for (int i = BINS-w; i <= BINS; ++i)
            slow = min2(slow,residual(y,i,w));
    if (slow >= energy) return 0;
    for (int w = 1; w <= BINS/2; ++w)
        for (int i = BINS-w-1; i <= BINS; ++i)
            quick = min2(quick,residual(y,i,w));
    return slow < .5*quick || (slow < .9*quick && slow < .25*energy);
}

struct shape {
    double gap, novelty, settling, slip, approach, local, supported;
};

static double step_fit(const wb_button *b, double start, double cover, double *change, int *rebound,
                       int *settled, struct shape *s)
{
    /* Equal time bins prevent a burst of repeated driver readings from
     * dominating the fit. Use the same two seconds on each side. */
    double y[2*BINS];
    const int8_t *samples = b->value + b->pos;
#ifdef WB_MOTION_LAB
    /* Only the offline comparison binary can replace the two default
     * templates. Keep the original samples for the negative examples. */
    int8_t mixed[RAW];
    if (cover && b->simulate) {
        uint32_t i = (uint32_t)(b->training->samples/(4*b->hz));
        struct wb_motion hand = wb_hand(i,min2(2,b->noise));
        for (unsigned k = 0; k < b->used; ++k)
            mixed[k] = (int8_t)wb_overlay(&hand,stamp(b,k)-start+.5*hand.land,samples[k]);
        samples = mixed;
        cover = 0;
    }
#endif
    unsigned j = 0;
    for (int i = 0; i < 2*BINS; ++i) {
        double lo = start + (i-BINS)*(WB_HOLD/BINS) - .5/b->hz;
        while (j < b->used && stamp(b,j) < lo) ++j;
        unsigned first = j;
        while (j < b->used && stamp(b,j) < lo + WB_HOLD/BINS) ++j;
        if (j == first) return INFINITY;
        y[i] = raw_quant(samples + first, j-first, .5);
    }
    /* After a confirmed lift, a fast second touch may still have the
     * previous hand in its two-second lead-in. Only limit those older
     * bins if the last 0.8 s recovered and a new deep edge followed. */
    if (b->model.examples && start >= b->rearmed && start-b->rearmed < WB_HOLD &&
        b->out.depth >= 3*b->noise) {
        double base = quant(y+BINS-4,4,.25);
        double held = quant(y+BINS,BINS,.75);
        if (base >= b->out.reference-b->noise && base-held >= 3*b->noise &&
            quant(y,BINS/2,.5) <= held)
            for (int i = 0; i < BINS-4 && start+(i+1-BINS)*(WB_HOLD/BINS) <= b->rearmed; ++i)
                y[i] = max2(y[i],base);
    }
    if (cover > 0) {
        /* A light landing, or a firmer cover with a short central peak.
         * The latter is a coarse normalized envelope from calibration.
         * Only edit the local training bins, never the live readings. */
        for (int i = 0; i < BINS; ++i) {
            double scale = cover == 2 ? (i == 0 ? .5 : 1)
                                       : (i >= 3 && i < 6 ? 1 : .9);
            y[BINS+i] -= cover * b->noise * scale;
        }
    }
    if (ai(b)) {
        /* Estimate a walking trend strictly before the edge. Leave the
         * final 400 ms out so a hand landing cannot erase its own step.
         * Level just the lead-in, with a noise-scaled bound. Hold the
         * estimate fixed over the gesture instead of extrapolating it. */
        double left = quant(y,3,.5), mid = quant(y+3,2,.5), right = quant(y+5,3,.5);
        double slope = left > mid && mid > right ? min2(b->noise/12,(left-right)/5) : 0;
        for (int i = 0; i < BINS-2; ++i)
            y[i] -= slope * (BINS-2-i);
    }
    *change = quant(y,BINS,.5) - quant(y+BINS,BINS,.5);
    /* A tap can start with an overshoot. For a small gesture, the
     * second half still needs to stay outside the usual pre-touch band.
     * A rebound into that band is common when nothing touches the box. */
    double early = quant(y+BINS,BINS/2,.5);
    double late = quant(y+3*BINS/2,BINS/2,.5);
    double gap = quant(y,BINS,.25) - quant(y+3*BINS/2,BINS/2,.75);
    /* The middle 1.2 s excludes both the landing and a possible lift.
     * Compare it with the lower tail of this link's recent levels. */
    if (ai(b)) {
        double middle = quant(y+BINS+2,6,.5);
        s->gap = gap/b->noise;
        s->novelty = (b->weak-middle)/b->noise;
        s->local = s->novelty;
        if (quant(y,BINS,.75)-quant(y,BINS,.25) <= b->noise)
            s->local = (quant(y,BINS,.1)-middle)/b->noise;
        double start_level = quant(y+BINS,3,.5);
        s->settling = (start_level-quant(y+BINS+3,4,.5))/b->noise;
        /* A brief mid-hold trough can pull a four-bin median down even
         * when the signal returns to its earlier level. For the personal
         * filter require three of the four bins to support extra settling.
         * Leave the room model's original training features intact. */
        if (b->review)
            s->supported = (start_level-quant(y+BINS+3,4,.75))/b->noise;
        /* A fresh drop at the end of the hold is evidence of continuing
         * movement. A fall before onset can be the approach to the box. */
        s->slip = (middle-y[2*BINS-1])/b->noise;
        s->approach = (quant(y,5,.5)-quant(y+7,3,.5))/b->noise;
    }
    *rebound = late-early >= TICK && gap <= b->noise;
    /* A passing shadow can form a bowl. The signal keeps falling well
     * after the edge, then recovers into the ordinary band before the
     * hold ends. Use a sustained low (three bins), not a single outlier.
     * A hand already down in the opening 400 ms can still lift early. */
    if (ai(b)) {
        double landing = quant(y+BINS,2,.5);
        double end = quant(y+2*BINS-2,2,.5);
        double low = landing;
        for (int i = BINS+1; i <= 2*BINS-4; ++i)
            low = min2(low,quant(y+i,3,.5));
        if (min2(landing,end)-low >= 2*b->noise &&
            end >= b->weak-b->noise) *rebound = 1;
        if (min2(landing,end)-low >= 1.5*b->noise &&
            end >= landing-.5*b->noise && end >= b->weak && s->novelty <= 1) *rebound = 1;
        /* An isolated bright tick can make a continuing walk look like
         * a sharp edge. Compare the last bin with the local floor. */
        if (y[BINS-1] - quant(y+BINS-5,4,.5) >= b->noise &&
            gap <= 2*b->noise && *change <= 2*b->noise && s->novelty <= 1) *rebound = 1;
    }
    if (quant(y+BINS,BINS,.75) >= quant(y,BINS,.25)) return INFINITY;
    const double *tail = y + 3*BINS/2;
    double spread = quant(tail,BINS/2,.9)-quant(tail,BINS/2,.1);
    /* For a distinct deep cover the five tail bins can include one
     * stray tick at either end. Require a tight middle and a bounded
     * full range. Classic retains the original full-range check. */
    if (ai(b) && gap > 3*b->noise && spread <= 2*b->noise)
        spread = quant(tail,BINS/2,.75)-quant(tail,BINS/2,.25);
    int plateau = gap > b->noise && early >= late && spread <= b->noise;
    if (ai(b) && smooth_fade(y,b->noise)) return INFINITY;
    double lo = quant(y,2*BINS,.15), hi = quant(y,2*BINS,.85);
    for (int i = 0; i < 2*BINS; ++i) y[i] = min2(hi,max2(lo,y[i]));
    double drift = min2(residual(y,0,0),residual(y,BINS-2,0));
    if (drift < 1e-8) return INFINITY;
    double step = INFINITY;
    for (int i = BINS-2; i <= BINS+1; ++i)
        step = min2(step, residual(y,i,1));
    /* A hand takes time to settle on the lid. Compare a short ramp
     * ending in a steady second against a fade through the entire hold.
     * Slide its start back by up to the ramp length. When someone is
     * already approaching, the local threshold may be crossed near the
     * end of the ramp. The full hold still starts at the crossing.
     * Require a clear gap and a flat tail for this additional shape. */
    if (plateau) {
        /* Winsorize the pre-edge alone for this fit. A previous lift
         * at the start of the window can otherwise mimic a second fade. */
        double cap = quant(y,BINS,.10);
        for (int i = 0; i < BINS; ++i) y[i] = max2(y[i],cap);
        double ramp = INFINITY;
        for (int w = 2; w <= BINS/2; ++w)
            for (int j = BINS-w; j <= BINS; ++j)
                ramp = min2(ramp,residual(y,j,w));
        double fade = min2(residual(y,0,0),residual(y,BINS-2,0));
        if (ramp < fade/2) {
            *settled = 1;
            return min2(ramp/fade,step/drift);
        }
    }
    return step/drift;
}

/* A hands-off session observes the same four-second shapes as inference.
 * Keep only the cross-products needed by ridge regression. At runtime a
 * dot product can veto a candidate but cannot bypass a single hold gate. */
static double score_shape(wb_button *b, const struct shape *s, double fit, double weight)
{
    const double x[WB_TERMS] = {
        1, max2(-1,min2(2,s->gap)), max2(-1,min2(3,s->novelty)),
        -min2(2,b->activity), 1-min2(2,fit),
        max2(-1,min2(1,s->settling)), -max2(0,min2(2,s->slip)),
        max2(-1,min2(1,s->approach))
    };
    if (b->training && weight == 0) {
        for (unsigned i = 0; i < WB_TERMS; ++i) b->training->mixed[i] += x[i];
        return 0;
    }
    if (b->training) {
        unsigned k = 0;
        for (unsigned i = 0; i < WB_TERMS; ++i)
            for (unsigned j = 0; j <= i; ++j)
                b->training->gram[k++] += weight*x[i]*x[j];
        return 0;
    }
    double score = 0;
    for (unsigned i = 0; i < WB_TERMS; ++i) score += b->model.weight[i]*x[i];
    return score;
}

/* One hypothetical hand on each nonoverlapping four-second background.
 * Use the same feature path as real presses, including detrending. */
static void mix_cover(wb_button *b)
{
    struct shape s = {0};
    double change, depth = (b->training->samples/(4*b->hz))%2 ? 2 : 3;
    int rebound = 0, settled = 0;
    double fit = step_fit(b,b->last-WB_HOLD+1./b->hz,depth,
                          &change,&rebound,&settled,&s);
    if (!rebound && fit < 1 && s.gap > 0) score_shape(b,&s,fit,0);
}

static int accepts(wb_button *b, const struct shape *s)
{
    if (!b->training)
        return score_shape(b,s,b->out.fit,0) >= .20 - .25*(b->sensitivity-1);

    /* A second view one sample earlier jitters the bin boundaries without
     * inventing readings. Only augment hard negatives. Split their weight
     * 3:1 in favour of real timing. Each dip still counts exactly once. */
    if (b->out.fit < 1) {
        double weight = 1;
        if (b->hz >= 10) {
            struct shape shifted = {0};
            double change;
            int rebound = 0, settled = 0;
            double fit = step_fit(b,b->start-1./b->hz,0,&change,&rebound,&settled,&shifted);
            if (fit < 1) {
                weight = .75;
                score_shape(b,&shifted,fit,1-weight);
            }
        }
        score_shape(b,s,b->out.fit,weight);
    }
    return 0;
}

void wb_reset(wb_button *b)
{
    unsigned hz = b->hz;
    double guard = b->guard, factor = b->sensitivity;
    struct wb_model model = b->model;
    struct wb_training *training = b->training;
    struct wb_review *review = b->review;
#ifdef WB_MOTION_LAB
    int simulate = b->simulate;
#endif
    memset(b,0,sizeof *b);
#ifdef WB_MOTION_LAB
    b->simulate = simulate;
#endif
    b->sensitivity = factor;
    b->model = model;
    b->training = training;
    b->review = review;
    b->hz = hz;
    b->n = hz*2/5;
    b->last = b->last_short = b->last_press = b->rearmed = -INFINITY;
    b->guard = guard;
    b->out.fit = NAN;
}

wb_button *wb_create(unsigned hz)
{
    if (hz != 5 && hz != 10 && hz != 20 && hz != WB_HZ) return NULL;
    wb_button *b = calloc(1,sizeof *b);
    if (b) { b->hz = hz; b->sensitivity = 1; wb_reset(b); }
    return b;
}

unsigned wb_required(double factor)
{
    if (!isfinite(factor) || factor < .5 || factor > 4) return 0;
    /* Above 1x, require four real room dips per half step. */
    return factor <= 1 ? 2 : 4 * (unsigned)ceil(2 * (factor - 1));
}

int wb_set_sensitivity(wb_button *b, double factor)
{
    if (!b || b->used || b->phase != LEARNING ||
        !wb_required(factor) ||
        (b->model.examples && b->model.examples < wb_required(factor))) return -1;
    b->sensitivity = factor;
    return 0;
}

int wb_set_model(wb_button *b, const struct wb_model *m)
{
    if (!b || !m || b->phase != LEARNING || b->used || b->training ||
        b->hz != m->hz || m->examples < wb_required(b->sensitivity)) return -1;
    for (unsigned i = 0; i < WB_TERMS; ++i)
        if (!isfinite(m->weight[i]) || fabs(m->weight[i]) > 32) return -1;
    b->model = *m;
    return 0;
}

int wb_set_review(wb_button *b, struct wb_review *r)
{
    if (!b || !b->model.examples || b->used || b->phase != LEARNING) return -1;
    if (r) {
        double sum = 0;
        for (int i = 0; i < 3; ++i) {
            if (!isfinite(r->weight[i]) || r->weight[i] < 0 || r->weight[i] > 1) return -1;
            sum += r->weight[i];
        }
        if (!isfinite(r->cutoff) || r->cutoff < 0 || r->cutoff > 512 ||
            (!sum && r->cutoff)) return -1;
    }
    b->review = r;
    return 0;
}

int wb_start_training(wb_button *b, struct wb_training *data)
{
    if (!b || !data || b->phase != LEARNING || b->used || ai(b) ||
        (data->hz && b->hz != data->hz)) return -1;
    data->hz = b->hz;
    b->training = data;
    return 0;
}

#ifdef WB_MOTION_LAB
int wb_start_motion_training(wb_button *b, struct wb_training *data)
{
    if (wb_start_training(b,data)) return -1;
    b->simulate = 1;
    return 0;
}
#endif

void wb_destroy(wb_button *b) { free(b); }
size_t wb_bytes(void) { return sizeof(wb_button); }
const struct wb_info *wb_info(const wb_button *b) { return &b->out; }
void wb_busy(wb_button *b) { b->guard = INFINITY; }
void wb_finished(wb_button *b, double now) { b->guard = now + WB_GUARD; }

/* Translate the stored levels without changing the speed distribution.
 * This is only needed on a release or a reported channel switch. */
static void shift_history(wb_button *b, double shift)
{
    if (!shift) return;
    for (unsigned i = 0; i < b->count; ++i) {
        unsigned k = past(b,i);
        b->level4[k] = (int16_t)max2(INT16_MIN,min2(-4,b->level4[k] + 4*shift));
    }
}

static enum wb_event release(wb_button *b, double prior)
{
    struct wb_info *o = &b->out;
    unsigned m = 2*b->n;
    const int8_t *recent = b->value + b->pos + b->used - m;
    if (o->speed >= o->min_speed) {
        b->lifted = 0;
        return WB_NONE;
    }
    /* Require a sustained lift relative to the covered level. If ambient
     * power moved, a fresh upward step can also release a held button.
     * Never release it just because the guard expired. */
    /* The hand can keep descending after the chime. Remember the lowest
     * sustained covered level so a slower lift still supplies positive
     * evidence even when the signal settles below the old baseline. */
    b->covered = min2(b->covered, raw_quant(recent,m,.75));
    double depth = o->reference - b->covered;
    double gain = max2(min2(b->noise,depth), depth/2 - TICK/2);
    double low = raw_quant(recent,m,.25);
    /* A lift often happens while the player is still buffering. Remember
     * it even if the room settles at a different level before guard expiry.
     * Still require a fresh edge AFTER the guard for the next press. */
    double recovered = min2(low,min2(prior,o->level));
    if (b->last < b->guard) {
        if (b->lifted && o->reference - o->level >= max2(b->noise + TICK/2,o->depth/2))
            b->lifted = 0;
        if (recovered >= o->reference && b->used >= 2*m &&
            raw_quant(recent-m,m,.25) >= o->reference) b->lifted = 1;
        return WB_NONE;
    }
    if (recovered < b->covered + gain) {
        if (b->used < 2*m || stamp(b,b->used-2*m) < b->guard) return WB_NONE;
        if (low - raw_quant(recent-m,m,.75) < max2(gain,o->margin) &&
            (!b->lifted || raw_quant(recent-m,2*m,.9)-raw_quant(recent-m,2*m,.1) > b->noise)) return WB_NONE;
    }
    uint16_t levels[STEPS] = {0};
    for (unsigned i = 0; i < b->count; ++i)
        ++levels[half_bin(-b->level4[past(b,i)])];
    double old = -.25*(rank_bin(levels,(b->count-1)/2) + rank_bin(levels,b->count/2));
    double level = raw_quant(recent,m,.5);
    /* If the channel changed under a hand, the first offset included
     * the hand itself. Refine it now that a lift has been observed. */
    double shift = b->retuned_held ? level - o->reference : min2(0,level + b->noise - old);
    b->retuned_held = 0;
    shift_history(b,shift);
    o->reference = old + shift;
    b->phase = ARMED;
    b->rearmed = b->last;
    return WB_REARMED;
}

static int8_t dip_level(double level)
{
    return (int8_t)(-2*(level + 64));
}

static double depth_at(const wb_button *b, unsigned i)
{
    return b->out.reference + 64 + .5*b->dip[i];
}

static double depth_quant(const wb_button *b, unsigned i, unsigned n, double q)
{
    return b->out.reference + 64 + .5*raw_quant(b->dip+i,n,q);
}

/* At higher sensitivity an approach can itself start the timer. If
 * the first test fails, allow one later edge its own full hold. Look
 * for acceleration over the preceding 800 ms in the buffered levels.
 * This is the same candidate, so the player keeps its original snapshot. */
static int second_edge(wb_button *b)
{
    struct wb_info *o = &b->out;
    unsigned n = b->n, pick = 0;
    if (b->realigned || depth_at(b,0) > 2*b->noise) return 0;
    double best = 0;
    for (unsigned j = 3*n; j < b->dips; ++j) {
        double base = depth_at(b,j-n);
        double drop = depth_at(b,j) - base;
        double excess = drop - .5*max2(0,base-depth_at(b,j-3*n));
        if (drop >= o->min_speed*EDGE && excess >= b->noise && excess > best &&
            base >= b->noise && depth_at(b,b->dips-1)-base >= o->margin) {
            pick = j;
            best = excess;
        }
    }
    if (!pick) return 0;
    double base = depth_at(b,pick-n), ref = o->reference - base;
    unsigned first = b->used - b->dips + pick - n + 1;
    while (first < b->used && ref - b->value[b->pos+first] < o->margin) ++first;
    if (first == b->used) return 0;

    b->start = stamp(b,first);
    o->reference = ref;
    o->peak_speed = depth_at(b,pick)/EDGE;
    b->dips -= pick;
    memmove(b->dip,b->dip+pick,b->dips);
    b->realigned = 1;
    b->bias = 0;
    o->duration = b->last - b->start;
    o->fit = NAN;
    return 1;
}

static enum wb_event pending(wb_button *b)
{
    struct wb_info *o = &b->out;
    double d = o->reference - o->level;
    double floor = b->noise / gain(b);
    unsigned n = b->n;
    o->duration = b->last - b->start;
    if (b->dips >= sizeof b->dip/sizeof b->dip[0] ||
        (d <= floor && (d <= (1-gain(b))*TICK || b->dips < n ||
                        depth_quant(b,b->dips-n,n,.5) < floor))) {
        b->phase = ARMED;
        if (o->duration >= 2*EDGE) {
            b->last_short = b->start;
            b->short_depth = depth_quant(b,0,b->dips,.5);
        }
        if (ai(b)) b->activity += min2(1,o->duration/WB_HOLD);
        return WB_SHORT;
    }
    b->dip[b->dips++] = dip_level(o->level);
    if (o->duration <= 2*EDGE) o->peak_speed = max2(o->peak_speed,o->speed);
    if (o->duration < WB_HOLD - .5/b->hz) return WB_NONE;
    if (b->dips < 2*n) { b->phase = ARMED; return WB_SHORT; }
    /* A decisive edge may recover up to one tick lost to quantisation of
     * the local reference. Do this only after the hold has survived. */
    if (b->bias > 0 && (o->peak_speed - o->min_speed)*EDGE > b->noise) {
        o->reference += b->bias;
        d += b->bias;
    }
    o->depth = depth_quant(b,0,b->dips,.5);
    double first = depth_quant(b,0,n,.5), last = depth_quant(b,b->dips-n,n,.5);
    int shallow = d < floor || max2(d,last) < o->margin || o->depth < o->margin ||
                  depth_quant(b,0,b->dips,.25) < floor;
    if (b->start-b->last_short < 2*WB_HOLD &&
        o->depth <= min2(b->short_depth,(b->noise+TICK)/gain(b))) shallow = 1;
    double delta = 0;
    int rebound = 0, settled = 0;
    struct shape shape = {0};
    o->fit = step_fit(b, b->start, 0, &delta, &rebound, &settled, &shape);
    /* A first press and its lift can depress the historical low for
     * one history window. Only for a repeat after release, let a clean
     * landing use the two-second local low as a second reference. */
    if (b->model.examples && settled && b->last - b->last_press < 24 &&
        shape.gap >= 2 && o->fit < 1./3.)
        shape.novelty = max2(shape.novelty, shape.local);
    if (ai(b) && !accepts(b,&shape)) shallow = 1;
    /* The smallest apparent steps are often the link returning to a
     * level it already occupied. Only accept these if they leave the
     * recent 90% band or are cleaner than ordinary room fluctuations. */
    if (rebound || (!settled && o->depth <= b->noise + TICK && o->fit > .25 &&
                    o->reference-o->depth >= b->weak)) shallow = 1;
    /* Compare a small change with the 800 ms preceding the local
     * reference. Reject the end of a bright excursion back to the same
     * band and transient spikes with little support in the hold. */
    unsigned old = 0;
    while (old < b->used && stamp(b,old) < b->start-WB_HOLD-.5/b->hz) ++old;
    if (old >= 2*n && delta <= 3*b->noise) {
        double base = raw_quant(b->value+b->pos+old-2*n, 2*n, .5);
        double after = o->reference - o->depth;
        if (after >= base - b->noise && after + delta >= base + b->noise + TICK/2)
            shallow = 1;
        if (o->peak_speed*EDGE > delta + b->noise && o->fit > .5) shallow = 1;
    }
    /* A flat plateau with agreement between the short and long windows
     * needs less of a speed advantage, but must still beat a fade. */
    int flat = o->depth > o->margin && fabs(last-first) <= b->noise &&
               (delta > o->margin || o->peak_speed*EDGE > o->margin+TICK);
    double drift_speed = max2((b->noise + .75*TICK)/EDGE, o->min_speed);
    double limit = .8 * min2(1, o->peak_speed / (flat ? 1.5*o->min_speed : 2*drift_speed));
    if (flat && fabs(first - last) <= TICK/2 && delta >= 2*b->noise)
        limit = max2(limit, 2./3.);
    /* A clearly separated repeat after release can settle more slowly.
     * Still require the step to beat a gradual fade, plus the AI veto. */
    if (b->model.examples && b->last - b->last_press < 24 &&
        shape.gap >= 2 && shape.novelty >= 2 && o->depth >= 3*b->noise)
        limit = max2(limit,.9);
    if (!settled && delta <= b->noise + TICK && last-first >= b->noise) shallow = 1;
    if (shallow || o->peak_speed*EDGE < o->depth/(settled ? 3.5 : 2) || o->fit > limit) {
        if (b->model.examples && second_edge(b)) return WB_NONE;
        b->phase = ARMED;
        /* A fresh edge can immediately follow a rejected approach.
         * This never shortens the guard following an actual press. */
        b->guard = b->last + (shallow || !ai(b) ? 2*EDGE : 0);
        if (ai(b)) b->activity += 1;
        return shallow ? WB_SHALLOW : WB_FADE;
    }
    if (b->review) {
        /* Remove timing jitter from the difference between two
         * half-tick medians. All three inputs use local noise units. */
        double *x = b->review->last;
        x[0] = .5*round(2*o->peak_speed*EDGE)/b->noise;
        x[1] = max2(0,shape.gap);
        x[2] = max2(0,shape.supported);
        /* Count rejected movement in hold equivalents. Leave room for
         * one approach. During repeated fades, reduce the evidence by
         * up to half. Confirmed covers add nothing to this history.
         * Save these same inputs for the next local fit. */
        double activity = max2(1,min2(2,b->activity));
        if (activity > 1)
            for (int i = 0; i < 3; ++i) x[i] /= activity;
        if (wb_review_margin(b->review,x) < 0) {
            b->phase = ARMED;
            b->guard = b->last + 2*EDGE;
            b->activity += 1;
            return WB_FILTERED;
        }
    }
    /* Drop the approach from the room estimate too. Keep enough history
     * to accept the next press when the guard ends. */
    unsigned trim = (unsigned)(WB_HOLD*b->hz);
    if (b->count > 2*trim) {
        b->count -= trim;
        b->head = (b->head + HISTORY - trim) % HISTORY;
    }
    b->last_press = b->last;
    b->phase = HELD;
    b->covered = o->reference - o->depth;
    b->lifted = 0;
    wb_finished(b,b->last);
    return WB_PRESS;
}

static int interrupted(const wb_button *b, double now, int dbm)
{
    return !isfinite(now) || dbm >= 0 || dbm < -127 ||
           (b->used && (now <= b->last || now - b->last >= 3.0/b->hz));
}

enum wb_event wb_retune(wb_button *b, double now, int dbm)
{
    if (interrupted(b,now,dbm)) return wb_feed(b,now,dbm);
    /* A step across channels is ambiguous. Start a fresh pre-gesture
     * window, keeping the room statistics, release latch and guard.
     * The delay ring fills before the first speed can be computed. */
    if (b->phase == PENDING) b->phase = ARMED;
    b->recovery_samples = 0;
    if (b->used && b->count) {
        int step = dbm - b->value[b->pos+b->used-1];
        if (b->phase == HELD) {
            /* The retune alone cannot be evidence of a lift. */
            b->retuned_held = 1;
            b->covered += step;
            b->out.reference += step;
        } else if (fabs((double)step) <= b->noise) {
            step = 0;
        } else if (step < 0) {
            b->channel_drop = (uint8_t)-step;
            b->recovery_samples = 24*b->hz;
        }
        shift_history(b,step);
    }
    b->used = b->pos = b->slot = 0;
    b->last_short = b->refresh = -INFINITY;
    wb_feed(b,now,dbm);
    return WB_RETUNED;
}

enum wb_event wb_feed(wb_button *b, double now, int dbm)
{
    if (interrupted(b,now,dbm)) {
        if (b->phase == HELD) { b->used = 0; return WB_NONE; }
        int active = b->phase != LEARNING;
        wb_reset(b);
        return active ? WB_RESET : WB_NONE;
    }
    unsigned n = b->n;
    struct wb_info *o = &b->out;
    if (b->recovery_samples) --b->recovery_samples;
    /* Activity is the duration of rejected dips in units of one hold.
     * Decay over half the history window. A successful press adds nothing. */
    if (b->training) ++b->training->samples;
    if (ai(b) && b->used) b->activity *= 1 - (now-b->last)/12.;
    b->last = now;
    if (b->used == 5*b->hz) {
        --b->used;
        if (++b->pos == RAW) b->pos = 0;
    }
    unsigned k = b->pos + b->used++;
    if (k >= RAW) k -= RAW;
    b->time[k] = now;
    b->value[k] = b->value[k+RAW] = (int8_t)dbm;
    if (b->used < n) return WB_NONE;
    const int8_t *end = b->value + b->pos + b->used;
    double level = raw_quant(end-n,n,.5);
    double before = -64 - .5*b->delay[b->slot];
    b->delay[b->slot] = dip_level(level);
    if (++b->slot == n) b->slot = 0;
    if (b->used < 2*n) return WB_NONE;
    o->level = level;
    double dt = ((now-stamp(b,b->used-n-1)) +
                 (stamp(b,b->used-n)-stamp(b,b->used-2*n)))*.5;
    o->speed = (before-o->level)/dt;
    if (b->training && b->phase != LEARNING && b->used >= 4*b->hz &&
        b->training->samples % (4*b->hz) == 0) mix_cover(b);
    if (b->phase == HELD) return release(b,before);
    if (b->phase == PENDING) return pending(b);
    enum wb_event event = WB_NONE;
    if (b->phase == LEARNING && b->count >= 10*b->hz) {
        b->phase = ARMED;
        event = WB_READY;
    }
    if (b->phase == ARMED && now >= b->refresh) calibrate(b);
    if (b->phase == ARMED && event == WB_NONE && now >= b->guard &&
        o->speed >= o->min_speed && b->used >= n + 2*b->hz) {
        /* Approaching the receiver can lower the whole signal. Require
         * more speed during the approach, then trust a new steady level
         * as soon as the preceding two one-second windows agree. */
        double local = raw_quant(end-4*n,3*n,.5);
        const int8_t *prev = end-n-2*b->hz;
        unsigned length = 2*b->hz;
        double spread, anchor = anchor_level(prev,length,&spread);
        int stable = spread <= b->noise &&
                     fabs(raw_quant(prev,b->hz,.5)-raw_quant(prev+b->hz,b->hz,.5)) <= b->noise;
        /* A retune dip may be temporary. Allow a return to the old
         * level only after a stable lead-in plus a corroborating second.
         * Never recover more than the observed drop. */
        double reference = o->reference;
        if (b->recovery_samples && stable && b->used >= n+3*b->hz &&
            anchor >= reference+b->channel_drop-b->noise &&
            raw_quant(prev-b->hz,b->hz,.25) >= anchor-b->noise)
            reference = min2(anchor,reference+b->channel_drop);
        double ref = min2(reference+TICK/2,max2(local,before));
        double extra = max2(0,reference-local-b->noise)/(EDGE*gain(b));
        if (stable && fabs(anchor-reference) > 2*b->noise/gain(b)) extra = 0;
        if (extra > 0) {
            unsigned len = b->used-n;
            if (raw_quant(b->value+b->pos,len,.9)-raw_quant(b->value+b->pos,len,.1) <= b->noise) extra = 0;
        }
        if (o->speed >= o->min_speed+extra && ref-o->level >= o->margin) {
            unsigned i = b->used-n;
            while (i < b->used && ref-b->value[b->pos+i] < o->margin) ++i;
            if (i < b->used && stamp(b,i) >= b->guard) {
                o->min_speed += extra;
                b->weak += reference - o->reference;
                o->reference = max2(ref,min2(reference+b->noise,min2(local,before)));
                b->bias = stable ? max2(0,min2(TICK,anchor-o->reference)) : 0;
                o->fit = NAN;
                o->peak_speed = o->speed;
                b->start = stamp(b,i);
                b->dip[0] = dip_level(o->level);
                b->dips = 1;
                b->realigned = 0;
                b->phase = PENDING;
                b->refresh = 0;
                return WB_BEGIN;
            }
        }
    }
    b->level4[b->head] = (int16_t)(4*o->level);
    b->fall[b->head] = (uint8_t)bin((float)(o->speed*EDGE));
    b->head = (b->head+1)%HISTORY;
    if (b->count < 24*b->hz) ++b->count;
    return event;
}
