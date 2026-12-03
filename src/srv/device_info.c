/* SPDX-License-Identifier: MIT */

#include "device_info.h"

#include <jansson.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "../device/profile.h"
#include "../mods/stream.h"
#include "cc_conf.h"

typedef struct
{
    char device_uid[128];
    char device_name[CONFIG_MAX_STRING_LEN];
    char firmware_version[CC_FIRMWARE_SIZE];
    char lcd_channel[CONFIG_MAX_STRING_LEN];
    char display_shape[32];
    char display_profile[CONFIG_MAX_STRING_LEN];
    char daemon_address[CONFIG_MAX_STRING_LEN];
    char access_token[CONFIG_MAX_TOKEN_LEN];
    char lcd_update_id[CONFIG_LCD_UPDATE_ID_SIZE];
    int lcd_update_status;
    int brightness;
    int screen_width;
    int screen_height;
} DeviceInfoSnapshot;

static pthread_mutex_t s_device_info_mutex = PTHREAD_MUTEX_INITIALIZER;
static DeviceInfoSnapshot s_device_info = {0};

void device_info_update(const Config *config)
{
    DeviceInfoSnapshot next = {0};
    SAFE_STRCPY(next.lcd_update_id, config->lcd_update_id);
    next.lcd_update_status = config->lcd_update_status;
    next.brightness = config->lcd_brightness;
    const DisplayProfile *stream_profile = stream_active_profile();
    if (stream_profile)
    {
        next.screen_width = stream_profile->native_width;
        next.screen_height = stream_profile->native_height;
        cc_safe_strcpy(next.device_name, sizeof(next.device_name),
                       stream_profile->name);
        cc_safe_strcpy(next.display_profile, sizeof(next.display_profile),
                       stream_profile->name);
        cc_safe_strcpy(next.display_shape, sizeof(next.display_shape),
                       display_shape_name(stream_profile->shape));
    }
    else if (!stream_selected() &&
             get_cached_lcd_device_data(config, next.device_uid,
                                   sizeof(next.device_uid), next.device_name,
                                   sizeof(next.device_name),
                                   &next.screen_width, &next.screen_height))
    {
        cc_safe_strcpy(next.firmware_version, sizeof(next.firmware_version),
                       get_cached_lcd_firmware_version(config));
        const char *channel = get_cached_lcd_channel(config);
        cc_safe_strcpy(next.lcd_channel, sizeof(next.lcd_channel),
                       channel ? channel : "lcd");
        SAFE_STRCPY(next.daemon_address, config->daemon_address);
        SAFE_STRCPY(next.access_token, config->access_token);
        const DisplayProfile *profile = resolve_display_profile(
            0, 0, next.device_name, next.screen_width, next.screen_height);
        cc_safe_strcpy(next.display_profile, sizeof(next.display_profile),
                       profile ? profile->name : "legacy fallback");
        cc_safe_strcpy(next.display_shape, sizeof(next.display_shape),
                       profile ? display_shape_name(profile->shape)
                               : is_circular_display_device(
                                     next.device_name, next.screen_width,
                                     next.screen_height)
                                     ? "circular"
                                     : "rectangular");
    }

    (void)pthread_mutex_lock(&s_device_info_mutex);
    s_device_info = next;
    (void)pthread_mutex_unlock(&s_device_info_mutex);
}

void device_info_get_display(int *width, int *height, char *name, size_t name_size)
{
    (void)pthread_mutex_lock(&s_device_info_mutex);
    *width = s_device_info.screen_width;
    *height = s_device_info.screen_height;
    cc_safe_strcpy(name, name_size, s_device_info.device_name);
    (void)pthread_mutex_unlock(&s_device_info_mutex);
}

size_t device_info_write_json(char *body, size_t body_size, long brightness_timeout_ms)
{
    DeviceInfoSnapshot snapshot;
    (void)pthread_mutex_lock(&s_device_info_mutex);
    snapshot = s_device_info;
    (void)pthread_mutex_unlock(&s_device_info_mutex);

    int brightness = -1;
    if (brightness_timeout_ms > 0 && snapshot.device_uid[0] &&
        cc_read_lcd_brightness(snapshot.daemon_address, snapshot.access_token,
                              snapshot.device_uid, snapshot.lcd_channel, &brightness,
                              brightness_timeout_ms) && brightness >= 0)
        snapshot.brightness = brightness;

    json_t *root = json_pack(
        "{s:s,s:s,s:s,s:s,s:s,s:s,s:s,s:i,s:i,s:i,s:i}",
        "device_uid", snapshot.device_uid,
        "device_name", snapshot.device_name,
        "firmware_version", snapshot.firmware_version,
        "lcd_channel", snapshot.lcd_channel,
        "display_shape", snapshot.display_shape,
        "display_profile", snapshot.display_profile,
        "lcd_update_id", snapshot.lcd_update_id,
        "lcd_update_status", snapshot.lcd_update_status,
        "brightness", snapshot.brightness,
        "screen_width", snapshot.screen_width,
        "screen_height", snapshot.screen_height);
    if (!root)
        return 0;

    char *payload = json_dumps(root, JSON_COMPACT);
    json_decref(root);
    if (!payload)
        return 0;

    int length = snprintf(body, body_size, "%s\n", payload);
    free(payload);
    if (length < 0 || (size_t)length >= body_size)
        return 0;
    return (size_t)length;
}
