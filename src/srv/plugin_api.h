/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_PLUGIN_API_H
#define COOLERDASH_PLUGIN_API_H

#include "plugin_http.h"

struct Config;

void plugin_api_refresh_image_action_key(const char *config_path, struct Config *config);
void plugin_api_publish_config(const struct Config *config, int authorize_image_actions);
void plugin_api_handle_request(const PluginHttpConnection *connection);

#endif
