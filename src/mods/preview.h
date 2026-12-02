/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_PREVIEW_H
#define COOLERDASH_PREVIEW_H

struct Config;

/* Renders a validated request-local config. The caller frees the returned JSON. */
char *render_preview_json(struct Config *preview, int screen_width, int screen_height,
                          const char *device_name);

#endif
