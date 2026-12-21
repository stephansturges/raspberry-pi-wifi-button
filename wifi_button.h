#ifndef WIFI_BUTTON_H
#define WIFI_BUTTON_H

/* Plain C11. One instance per link. Timestamps are monotonic seconds. */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compile the sampler and filter together. The standard build stays
 * at 20 Hz. A 40 Hz build also accepts the lower rates for replay. */
#ifndef WB_HZ
#define WB_HZ 20
#endif
#if WB_HZ != 20 && WB_HZ != 40
#error "WB_HZ must be 20 or 40"
#endif
#define WB_HOLD 2.0
#define WB_GUARD 5.0

typedef struct wb_button wb_button;
enum wb_event {
    WB_NONE, WB_READY, WB_BEGIN, WB_SHORT, WB_FADE, WB_SHALLOW,
    WB_PRESS, WB_REARMED, WB_RESET, WB_RETUNED, WB_FILTERED
};

struct wb_info {
    double level, reference, margin, speed, min_speed, peak_speed;
    double fit, depth, duration;
};

/* Allocate once. Accepts 5, 10, 20 and the compiled WB_HZ. */
wb_button *wb_create(unsigned hz);
void wb_destroy(wb_button *button);
size_t wb_bytes(void);

/* 1.0 is the default. Set before the first sample. Returns 0 on success,
 * -1 for an invalid value (outside 0.5 to 4.0), insufficient room
 * examples or an active button. Above 2.0 is experimental.
 * The chosen sensitivity survives a link reset. */
int wb_set_sensitivity(wb_button *button, double factor);

/* A new button uses Classic. Before feeding it, optionally select AI by
 * copying in a fitted model, OR teach it from a hands-off session. The
 * training accumulator belongs to the caller. Zero it once, then keep
 * it alive until the training button is destroyed. No training press
 * can fire. See wifi_model.h to fit, save or resume on the Pi. */
#define WB_TERMS 8
struct wb_model {
    uint64_t hz, examples;
    double weight[WB_TERMS];
};
struct wb_training {
    uint64_t hz, samples;
    /* Lower triangle of the feature cross-products. gram[0] counts dips. */
    double gram[WB_TERMS * (WB_TERMS+1) / 2];
    /* Count and feature sums of covers mixed into real room windows.
     * Synthetic positives never count toward the minimum real dips. */
    double mixed[WB_TERMS];
};
unsigned wb_required(double sensitivity);
int wb_set_model(wb_button *button, const struct wb_model *model);
int wb_start_training(wb_button *button, struct wb_training *data);

/* Optional veto after the AI and all the ordinary gesture checks pass.
 * The caller owns this storage for the lifetime of the button. Zero
 * weights collect features without suppressing a press. The last three
 * values describe the most recent WB_PRESS or WB_FILTERED decision. */
struct wb_review {
    double weight[3], cutoff;
    double last[3];
};
int wb_set_review(wb_button *button, struct wb_review *review);
static inline double wb_review_margin(const struct wb_review *r, const double x[3])
{
    return r->weight[0]*x[0] + r->weight[1]*x[1] + r->weight[2]*x[2] - r->cutoff;
}

/* Supply an integer RSSI reading in dBm, or 0 on loss of association.
 * The only event that should operate an appliance is WB_PRESS.
 * WB_BEGIN can be used to snapshot the appliance before confirming a press.
 * Call wb_reset when the associated access point changes. */
enum wb_event wb_feed(wb_button *button, double now, int dbm);
/* Instead of wb_feed for the first reading on a different channel of
 * the same access point. Drop a pending gesture, keep the calibration
 * and any confirmed hold. A sampling gap still takes priority. */
enum wb_event wb_retune(wb_button *button, double now, int dbm);
void wb_reset(wb_button *button);
const struct wb_info *wb_info(const wb_button *button);

/* For a slow action, call wb_busy at PRESS and wb_finished on completion.
 * Without those calls the guard starts immediately at PRESS. A release
 * is required in either case. */
void wb_busy(wb_button *button);
void wb_finished(wb_button *button, double now);

#ifdef __cplusplus
}
#endif
#endif
