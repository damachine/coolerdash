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
    config_set_builtin_elements(config);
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

    display->devices = cc_fetch_devices(config, 0);
    if (!display->devices || !daemon_running())
        return 0;

    display->stream = stream_prepare(config);
    if (!daemon_running())
        return 0;
    display->lcd = cc_find_lcd_device(config, display->devices);

    return display->stream.profile || display->lcd;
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
    /* Direct USB output only reads from CoolerControl. */
    return !pending_token ||
           ((display->stream.profile || cc_verify_lcd_write_access(config, display->lcd)) &&
            daemon_running() && commit_plugin_token(config, config_path));
}

static int activate_display(Config *config, PreparedDisplay *display)
{
    cc_set_device_cache(display->devices, display->lcd);
    cc_clear_cache_refresh();
    stream_start(config, &display->stream);
    if (!stream_selected())
    {
        if (!display->lcd)
            return 0;
        update_config_from_device(config);
    }
    return 1;
}

void daemon_config_prepare_lcd(Config *config, int save_preview)
{
    if (!daemon_running())
        return;

    const int pending = config->lcd_update_id[0] && config->lcd_update_status == 0;
    if (stream_selected())
    {
        if (pending)
            config->lcd_update_status = 2;
        return;
    }

    char uid[CC_UID_SIZE] = {0};
    int brightness = -1;
    const char *channel = get_cached_lcd_channel(config);
    const int readable = channel &&
        get_cached_lcd_device_data(config, uid, sizeof(uid), NULL, 0, NULL, NULL) && uid[0] &&
        cc_read_lcd_brightness(config->daemon_address, config->access_token, uid,
                              channel, &brightness, 0);
    if (brightness >= 0)
        config->lcd_brightness = (uint8_t)brightness;

    const uint8_t previous = config->lcd_brightness;
    if (readable && pending && config->lcd_update_brightness >= 0)
        config->lcd_brightness = (uint8_t)config->lcd_update_brightness;

    int saved = register_shutdown_image(config, readable && save_preview);
    if (pending)
    {
        int confirmed = -1;
        if (readable)
            cc_read_lcd_brightness(config->daemon_address, config->access_token, uid,
                                  channel, &confirmed, 0);
        config->lcd_update_status = readable && saved && confirmed == config->lcd_brightness ? 1 : -1;
        config->lcd_brightness = confirmed >= 0 ? (uint8_t)confirmed : previous;
    }
    if (save_preview && (!readable || !saved || config->lcd_update_status < 0) && daemon_running())
        log_message(LOG_WARNING, "Could not confirm the saved LCD settings in CoolerControl");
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
    int success = activate_display(config, &display);
    cleanup_prepared_display(&display);
    if (success)
        daemon_config_prepare_lcd(config, 1);
    plugin_api_refresh_image_action_key(config_path, config);
    device_info_update(config);
    plugin_api_publish_config(config, 1);

    if (success)
        log_message(LOG_STATUS, "Configuration reloaded successfully");
    else
        log_message(LOG_ERROR, "Config reload: released LCD could not be opened");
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

    int success = ready && daemon_running() && init_coolercontrol_session(config) &&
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
