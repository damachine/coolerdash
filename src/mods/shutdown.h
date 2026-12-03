/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_SHUTDOWN_H
#define COOLERDASH_SHUTDOWN_H

struct Config;

/* Register the image CoolerControl displays when it stops and optionally save its preview. */
int register_shutdown_image(const struct Config *config, int save_preview);

#endif
