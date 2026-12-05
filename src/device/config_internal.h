/* SPDX-License-Identifier: MIT */

#ifndef COOLERDASH_CONFIG_INTERNAL_H
#define COOLERDASH_CONFIG_INTERNAL_H

#include <jansson.h>

#include "config.h"

#define DEFAULT_DAEMON_ADDRESS "http://localhost:11987"

void config_load_credentials(const char *config_path, Config *config);

void config_init_style(Config *config);
void config_read_style(json_t *root, Config *config);
void config_apply_style_defaults(Config *config);
int config_read_color(json_t *color_obj, Color *color);

void config_read_sensors(json_t *root, Config *config);
void config_apply_sensor_defaults(Config *config);

#endif
