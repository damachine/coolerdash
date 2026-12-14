/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/* Device cache and display geometry. */

#define _POSIX_C_SOURCE 200112L

#include <stdio.h>
#include <string.h>
#include "cc_device_internal.h"

/** @brief Safe string copy with null-termination guarantee. */
int cc_safe_strcpy(char *restrict dest, size_t dest_size,
                   const char *restrict src)
{
    if (!dest || !src || dest_size == 0)
    {
        return 0;
    }

    for (size_t i = 0; i < dest_size - 1; i++)
    {
        dest[i] = src[i];
        if (src[i] == '\0')
        {
            return 1;
        }
    }
    dest[dest_size - 1] = '\0';
    return src[dest_size - 1] == '\0';
}

/** @brief Selected LCD device cache (owned by the daemon). */
static struct
{
    int initialized;
    char device_uid[128];
    char device_name[CC_NAME_SIZE];
    char lcd_channel[CC_CHANNEL_SIZE];
    char firmware_version[CC_FIRMWARE_SIZE];
    int screen_width;
    int screen_height;
    int gif_unsupported;
} device_cache = {0};

/** @brief Name cache for all devices (populated from /devices). */
static struct
{
    char uid[128];
    char name[CC_NAME_SIZE];
} device_name_cache[MAX_DEVICE_NAME_CACHE];
static int device_name_cache_count = 0;

/** @brief Look up device display name by UID. */
const char *get_device_name_by_uid(const char *device_uid)
{
    if (!device_uid)
        return "";
    for (int i = 0; i < device_name_cache_count; i++)
    {
        if (strcmp(device_name_cache[i].uid, device_uid) == 0)
            return device_name_cache[i].name;
    }
    return "";
}

/**
 * @brief Populate device name cache from parsed JSON devices array.
 * @details Caches UID and name for all devices (not just Liquidctl).
 */
static void populate_device_name_cache(const json_t *devices)
{
    device_name_cache_count = 0;
    const size_t count = json_array_size(devices);
    for (size_t i = 0; i < count && device_name_cache_count < MAX_DEVICE_NAME_CACHE; i++)
    {
        const json_t *dev = json_array_get(devices, i);
        if (!dev)
            continue;

        const json_t *uid_val = json_object_get(dev, "uid");
        const json_t *name_val = json_object_get(dev, "name");

        if (!uid_val || !json_is_string(uid_val))
            continue;

        int idx = device_name_cache_count;
        cc_safe_strcpy(device_name_cache[idx].uid,
                       sizeof(device_name_cache[idx].uid),
                       json_string_value(uid_val));

        if (name_val && json_is_string(name_val))
            cc_safe_strcpy(device_name_cache[idx].name,
                           sizeof(device_name_cache[idx].name),
                           json_string_value(name_val));
        else
            device_name_cache[idx].name[0] = '\0';

        device_name_cache_count++;
    }

    log_message(LOG_INFO, "Device name cache: %d devices cached",
                device_name_cache_count);
}

/** @brief Publish device data after the sensor worker has stopped. */
void cc_set_device_cache(const json_t *devices, const json_t *lcd)
{
    populate_device_name_cache(devices);
    memset(&device_cache, 0, sizeof(device_cache));
    if (!lcd)
        return;

    cc_safe_strcpy(device_cache.device_uid, sizeof(device_cache.device_uid),
                   json_string_value(json_object_get(lcd, "uid")));
    cc_safe_strcpy(device_cache.device_name, sizeof(device_cache.device_name),
                   json_string_value(json_object_get(lcd, "name")));
    const char *channel;
    const json_t *lcd_info = cc_lcd_info(lcd, &channel);
    cc_safe_strcpy(device_cache.lcd_channel, sizeof(device_cache.lcd_channel), channel);
    cc_lcd_dimensions(lcd_info, &device_cache.screen_width, &device_cache.screen_height);
    cc_lcd_firmware(lcd, device_cache.firmware_version, sizeof(device_cache.firmware_version));
    device_cache.gif_unsupported = json_is_false(json_object_get(lcd_info, "gif_supported"));
    device_cache.initialized = 1;

    const DisplayProfile *profile = resolve_display_profile(
        0, 0, device_cache.device_name, device_cache.screen_width, device_cache.screen_height);
    const int is_circular = profile ? profile->shape == DISPLAY_SHAPE_CIRCULAR :
        is_circular_display_device(device_cache.device_name, device_cache.screen_width,
                                   device_cache.screen_height);
    log_message(LOG_STATUS, "Device cache initialized: %s (%dx%d pixel, %s)",
                device_cache.device_name, device_cache.screen_width, device_cache.screen_height,
                is_circular ? "scaled (circular)" : "unscaled (rectangular)");
    if (profile)
        log_message(LOG_INFO, "Display profile: %s [%04x:%04x, %s, preferred=%s]",
                    profile->name, profile->vendor_id, profile->product_id,
                    display_shape_name(profile->shape),
                    display_transport_name(profile->preferred_transport));
    else
        log_message(LOG_INFO, "Display profile: unknown device, using legacy size fallback");
}

int cc_refresh_device_cache(const Config *config)
{
    json_t *devices = cc_fetch_devices(config, 0);
    if (!devices)
        return 0;
    const json_t *lcd = cc_find_lcd_device(config, devices);
    const int found = lcd != NULL;
    if (found || !device_cache.initialized)
        cc_set_device_cache(devices, lcd);
    json_decref(devices);
    return found;
}

int cc_cached_lcd_is_present(const Config *config)
{
    json_t *devices = cc_fetch_devices(config, 0);
    int found = 0;
    size_t index;
    json_t *device;
    json_array_foreach(devices, index, device)
    {
        const char *uid = json_string_value(json_object_get(device, "uid"));
        if (uid && strcmp(uid, device_cache.device_uid) == 0)
        {
            const char *channel;
            found = cc_lcd_info(device, &channel) && channel &&
                    strcmp(channel, device_cache.lcd_channel) == 0;
            break;
        }
    }
    json_decref(devices);
    return found;
}

static int initialize_device_cache(const Config *config)
{
    return device_cache.initialized || cc_refresh_device_cache(config);
}

/**
 * @brief Get cached LCD device information.
 */
int get_cached_lcd_device_data(const Config *config, char *device_uid,
                               size_t uid_size, char *device_name,
                               size_t name_size, int *screen_width,
                               int *screen_height)
{
    if (!initialize_device_cache(config))
    {
        return 0;
    }

    if (device_uid && uid_size > 0)
    {
        cc_safe_strcpy(device_uid, uid_size, device_cache.device_uid);
    }
    if (device_name && name_size > 0)
    {
        cc_safe_strcpy(device_name, name_size, device_cache.device_name);
    }
    if (screen_width)
        *screen_width = device_cache.screen_width;
    if (screen_height)
        *screen_height = device_cache.screen_height;

    return 1;
}

/** @brief Return the cached firmware version for the selected LCD device. */
const char *get_cached_lcd_firmware_version(const Config *config)
{
    if (!initialize_device_cache(config))
        return "";
    return device_cache.firmware_version;
}

/** @brief Return the cached channel used by the selected LCD device. */
const char *get_cached_lcd_channel(const Config *config)
{
    if (!initialize_device_cache(config) || device_cache.lcd_channel[0] == '\0')
        return NULL;
    return device_cache.lcd_channel;
}

int lcd_allows_native_gif(const Config *config)
{
    return initialize_device_cache(config) && !device_cache.gif_unsupported;
}

/**
 * @brief Validate device cache dimensions.
 */
static int validate_device_dimensions(void)
{
    if (device_cache.screen_width <= 0 || device_cache.screen_height <= 0)
    {
        log_message(
            LOG_WARNING,
            "Device has invalid screen dimensions (%dx%d), using config values",
            device_cache.screen_width, device_cache.screen_height);
        return 0;
    }
    return 1;
}

/**
 * @brief Update config display dimension if not set.
 */
static int update_dimension(uint16_t *config_dim, int device_dim,
                            const char *dim_name)
{
    const uint16_t original_value = *config_dim;

    if (device_dim <= 0)
    {
        log_message(LOG_WARNING,
                    "Display %s from device is invalid: %d, keeping config value %u",
                    dim_name, device_dim, original_value);
        return 0;
    }

    if (*config_dim == 0)
    {
        *config_dim = (uint16_t)device_dim;
        log_message(LOG_INFO,
                    "Display %s set from device: %d (config.json not set)",
                    dim_name, *config_dim);
        return 1;
    }

    if (original_value != (uint16_t)device_dim)
    {
        *config_dim = (uint16_t)device_dim;
        log_message(LOG_INFO,
                    "Display %s updated from device: %d (config.json had %u)",
                    dim_name, *config_dim, original_value);
        return 1;
    }
    else
    {
        log_message(LOG_INFO, "Display %s: %d (device and default match)", dim_name,
                    *config_dim);
    }
    return 0;
}

/**
 * @brief Update config with device screen dimensions.
 */
int update_config_from_device(Config *config)
{
    if (!config)
    {
        log_message(LOG_ERROR, "Invalid config pointer for device update");
        return 0;
    }

    if (!device_cache.initialized)
    {
        log_message(
            LOG_WARNING,
            "Device cache not initialized, using config values as fallback");
        return 0;
    }

    if (!validate_device_dimensions())
        return 0;

    int updated = 0;
    updated |= update_dimension(&config->display_width, device_cache.screen_width,
                                "width");
    updated |= update_dimension(&config->display_height,
                                device_cache.screen_height, "height");

    return updated;
}
