/* SPDX-License-Identifier: MIT */

#include "daemon_config.h"

#include <jansson.h>
#include <stdio.h>
#include <string.h>

#include "daemon_process.h"
#include "device/config.h"
#include "mods/display.h"
#include "mods/shutdown.h"
#include "mods/stream.h"
#include "srv/cc_conf.h"
#include "srv/cc_main.h"
#include "srv/cc_sensor.h"
#include "srv/device_info.h"
#include "srv/plugin_api.h"

void daemon_config_apply_mode_override(Config *config, const char *mode)
{
    if (!mode[0])
        return;

    if (strcmp(config->sensor_slot_1, "cpu") == 0)
    {
        if ((strcmp(mode, "split") == 0 || strcmp(mode, "circle") == 0) &&
            strcmp(config->display_mode, "dual") == 0 &&
            strcmp(config->sensor_slot_2, "none") == 0 && strcmp(config->sensor_slot_3, "gpu") == 0)
        {
            cc_safe_strcpy(config->sensor_slot_2, sizeof(config->sensor_slot_2), "gpu");
            cc_safe_strcpy(config->sensor_slot_3, sizeof(config->sensor_slot_3), "none");
        }
        else if (strcmp(mode, "dual") == 0 && strcmp(config->display_mode, "split") == 0 &&
                 strcmp(config->sensor_slot_2, "gpu") == 0 && strcmp(config->sensor_slot_3, "none") == 0)
        {
            cc_safe_strcpy(config->sensor_slot_2, sizeof(config->sensor_slot_2), "none");
            cc_safe_strcpy(config->sensor_slot_3, sizeof(config->sensor_slot_3), "gpu");
        }
    }
    cc_safe_strcpy(config->display_mode, sizeof(config->display_mode), mode);
    log_message(LOG_INFO, "Display mode overridden by CLI: %s", config->display_mode);
}

typedef struct
{
    json_t *devices;
    const json_t *lcd;
    StreamSource stream;
} PreparedDisplay;

static int prepare_display(const Config *config, PreparedDisplay *display)
{
    if (!daemon_running() || !config->access_token[0])
        return 0;

    display->devices = cc_fetch_devices(config);
    if (!display->devices || !daemon_running())
        return 0;

    display->lcd = cc_find_lcd_device(config, display->devices);
    if (!display->lcd)
    {
        log_message(LOG_WARNING, "No LCD available through CoolerControl. Enable a supported LCD channel in CoolerControl.");
        return 0;
    }

    display->stream = stream_prepare(config, display->lcd);
    return daemon_running();
}

static void cleanup_prepared_display(PreparedDisplay *display)
{
    stream_source_cleanup(&display->stream);
    json_decref(display->devices);
    *display = (PreparedDisplay){0};
}

static int prepare_activation(const Config *config, const char *config_path,
                              PreparedDisplay *display, int pending_token)
{
    if (pending_token < 0 || !prepare_display(config, display))
        return 0;
    return !pending_token ||
           (cc_verify_lcd_write_access(config, display->lcd) &&
            daemon_running() && commit_plugin_token(config, config_path));
}

static void activate_display(Config *config, PreparedDisplay *display)
{
    cc_set_device_cache(display->devices, display->lcd);
    cc_clear_cache_refresh();
    update_config_from_device(config);
    stream_start(config, &display->stream);
}

/** @brief Validate a reload before replacing live settings or credentials. */
void daemon_config_reload(Config *config, const char *config_path,
                          const char *mode_override)
{
    log_message(LOG_STATUS, "SIGHUP received — reloading configuration...");

    Config next;
    int pending_token;
    if (load_plugin_config(&next, config_path, &pending_token) != 1 ||
        next.invalid_custom_layout || pending_token < 0)
    {
        log_message(LOG_WARNING, "Config reload: could not load usable settings; keeping the running configuration");
        return;
    }
    daemon_config_apply_mode_override(&next, mode_override);

    PreparedDisplay display = {0};
    if (!prepare_activation(&next, config_path, &display, pending_token) || !daemon_running())
    {
        if (daemon_running())
            log_message(LOG_WARNING, "Config reload: could not verify or save the new settings; keeping the running configuration");
        cleanup_prepared_display(&display);
        return;
    }

    plugin_api_publish_config(config, 0);
    stream_stop();
    cleanup_sensor_curl_handle();
    if (!init_coolercontrol_session(&next))
    {
        plugin_api_publish_config(config, 1);
        cleanup_prepared_display(&display);
        return;
    }

    reset_display_state();
    *config = next;
    activate_display(config, &display);
    cleanup_prepared_display(&display);
    register_lcd_images(config, !stream_selected());
    device_info_update(config);
    plugin_api_refresh_image_action_key(config_path);
    plugin_api_publish_config(config, 1);

    log_message(LOG_STATUS, "Configuration reloaded successfully");
}

/** @brief Verify the selected credential before activating it. */
int daemon_config_start(Config *config, const char *config_path, int pending_token)
{
    PreparedDisplay display = {0};
    int ready = prepare_activation(config, config_path, &display, pending_token);
    if (!ready && pending_token && daemon_running())
    {
        log_message(LOG_WARNING, "Startup: pending token could not be activated; trying saved credentials");
        cleanup_prepared_display(&display);
        load_saved_plugin_token(config, config_path);
        ready = prepare_display(config, &display);
    }

    int success = ready && daemon_running() && init_coolercontrol_session(config);
    if (success)
        activate_display(config, &display);
    cleanup_prepared_display(&display);
    if (!success && daemon_running())
    {
        log_message(LOG_ERROR, "CoolerControl session or LCD initialization failed");
        fprintf(stderr,
                "Check the CoolerControl connection to %s, the access token and LCD availability.\n",
                config->daemon_address);
    }
    return success;
}
