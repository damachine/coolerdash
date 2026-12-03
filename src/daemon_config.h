/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_DAEMON_CONFIG_H
#define COOLERDASH_DAEMON_CONFIG_H

struct Config;

void daemon_config_apply_mode_override(struct Config *config, const char *mode);
int daemon_config_start(struct Config *config, const char *config_path, int pending_token);
void daemon_config_prepare_lcd(struct Config *config, int save_preview);
void daemon_config_reload(struct Config *config, const char *config_path,
                          const char *mode_override);

#endif
