/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_SHUTDOWN_H
#define COOLERDASH_SHUTDOWN_H

struct Config;

/* Register the shutdown image and, during configuration activation, the saved LCD preview. */
void register_lcd_images(const struct Config *config, int save_preview);

#endif
