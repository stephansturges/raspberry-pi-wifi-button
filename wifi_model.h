#ifndef WIFI_MODEL_H
#define WIFI_MODEL_H

#include "wifi_button.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Fit in memory. A partial session can be saved and extended before it
 * has enough examples to enable AI. Set sensitivity before wb_set_model. */
int wb_fit(const struct wb_training *data, struct wb_model *model);

/* Local versioned profile. Load and save return 0 on success or -1 with
 * errno set. Missing files give ENOENT. Check model.hz against the reader.
 * Writes use a private temporary file and atomic rename on POSIX. */
int wb_profile_load(const char *path, struct wb_training *data, struct wb_model *model);
int wb_profile_save(const char *path, const struct wb_training *data);

#ifdef __cplusplus
}
#endif
#endif
