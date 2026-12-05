/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_UPDATE_H
#define COOLERDASH_UPDATE_H

#include "../device/config.h"

#ifndef UPDATE_STATUS_PATH
#define UPDATE_STATUS_PATH \
    DEFAULT_COOLERDASH_PLUGIN_DIR "/update-status.json"
#endif

void reset_update_status(const char *installed);
/* Launch before initializing libcurl or starting threads in the caller. */
void refresh_update_status_async(const char *installed);
void reap_update_worker(void);
void stop_update_worker(void);

#endif
