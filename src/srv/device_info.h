/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_DEVICE_INFO_H
#define COOLERDASH_DEVICE_INFO_H

#include <stddef.h>

struct Config;

/* Publish the daemon's current LCD data for the HTTP worker. */
void device_info_update(const struct Config *config);
void device_info_get_display(int *width, int *height, char *name, size_t name_size);
size_t device_info_write_json(char *body, size_t body_size, long brightness_timeout_ms);

#endif
