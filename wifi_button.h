#ifndef WIFI_BUTTON_H
#define WIFI_BUTTON_H

/* Plain C11. One instance per link. Timestamps are monotonic seconds. */
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WB_HZ 20
#define WB_HOLD 2.0
#define WB_GUARD 5.0

typedef struct wb_button wb_button;
enum wb_event {
    WB_NONE, WB_READY, WB_BEGIN, WB_SHORT, WB_FADE, WB_SHALLOW,
    WB_PRESS, WB_REARMED, WB_RESET
};

struct wb_info {
    double level, reference, margin, speed, min_speed, peak_speed;
    double fit, depth, duration;
};

/* Allocate once. Supported sample rates are 5, 10 and 20 Hz. */
wb_button *wb_create(unsigned hz);
void wb_destroy(wb_button *button);
size_t wb_bytes(void);

/* 1.0 is the default. Set before the first sample. Returns 0 on success,
 * -1 for an invalid value (outside 0.5 to 2.0) or an active button.
 * The chosen sensitivity survives a link reset. */
int wb_set_sensitivity(wb_button *button, double factor);

/* Supply an integer RSSI reading in dBm, or 0 on loss of association.
 * The only event that should operate an appliance is WB_PRESS.
 * WB_BEGIN can be used to snapshot the appliance before confirming a press.
 * Call wb_reset when the associated access point changes. */
enum wb_event wb_feed(wb_button *button, double now, int dbm);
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
