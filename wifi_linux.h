#ifndef WIFI_LINUX_H
#define WIFI_LINUX_H

#include "wifi_button.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One Linux client link per sampler. No association changes, scans or
 * packet capture. The access point identifier stays inside this object. */
typedef struct wb_radio wb_radio;

wb_radio *wb_radio_open(const char *interface_name);
void wb_radio_close(wb_radio *radio);

/* Returns the current dBm or 0 when unavailable. If changed is non-NULL,
 * sets it to one on a different associated access point, zero otherwise.
 * On error errno distinguishes a missing link from unsupported hardware. */
int wb_radio_read(wb_radio *radio, int *changed);

/* True only on a reported channel switch on the same AP in the latest
 * read. If available, call wb_retune instead of wb_feed for that read.
 * wb_wait handles this automatically. */
int wb_radio_retuned(const wb_radio *radio);

/* Use with a WB_HZ button. Return on an event, signal interruption or
 * after max_samples ticks. Do not mix with manual reads on the same link. */
enum wb_event wb_wait(wb_button *button, wb_radio *radio, unsigned max_samples);

/* Calibration tools can observe the exact sample consumed by the detector.
 * The timestamp is monotonic, or zero when interrupted before a reading.
 * The link identifier remains private to wb_radio. */
struct wb_sample {
    double at;
    int dbm, changed, error, channel, checked, retuned;
};
enum wb_event wb_wait_sample(wb_button *button, wb_radio *radio, struct wb_sample *sample);

#ifdef __cplusplus
}
#endif
#endif
