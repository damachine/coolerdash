/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/**
 * @brief Device cache and display detection.
 * @details Caches device UID, detects LCD type (circular vs rectangular).
 */

#ifndef CC_CONF_H
#define CC_CONF_H

// Include necessary headers
// cppcheck-suppress-begin missingIncludeSystem
#include <stddef.h>
#include <jansson.h>
// cppcheck-suppress-end missingIncludeSystem

// Include project headers
#include "../device/config.h"
#include "../device/profile.h"

// Basic constants
#define CC_NAME_SIZE 128
#define CC_CHANNEL_SIZE 32
#define CC_FIRMWARE_SIZE 64
#define MAX_DEVICE_NAME_CACHE 32

// Forward declarations
struct Config;

/**
 * @brief Secure string copy with bounds checking.
 * @details Performs safe string copying with buffer overflow protection and
 * null termination guarantee.
 */
int cc_safe_strcpy(char *restrict dest, size_t dest_size,
                   const char *restrict src);

/**
 * @brief Get cached LCD device information (UID, name, screen dimensions).
 * @details Reads the selected CoolerControl LCD device information from cache
 * without performing an additional API call.
 */
int get_cached_lcd_device_data(const struct Config *config, char *device_uid,
                               size_t uid_size, char *device_name,
                               size_t name_size, int *screen_width,
                               int *screen_height);

/** @brief Return the cached firmware version for the selected LCD device. */
const char *get_cached_lcd_firmware_version(const struct Config *config);

/** @brief Return the cached channel name used by the selected LCD device. */
const char *get_cached_lcd_channel(const struct Config *config);

/** @brief Read the saved LCD setting for the given channel. The caller owns the result. */
json_t *cc_fetch_lcd_setting(const struct Config *config, const char *uid, const char *channel);

/** Older CoolerControl versions omit gif_supported. Let the upload decide. */
int lcd_allows_native_gif(const struct Config *config);

/** @brief Fetch a device list using the candidate config and optionally require a loopback peer. */
json_t *cc_fetch_devices(const struct Config *config, int local_only);

/** @brief Select an LCD from a fetched list without changing the live cache. */
const json_t *cc_find_lcd_device(const struct Config *config, const json_t *devices);

void cc_set_device_cache(const json_t *devices, const json_t *lcd);

/** @brief Check whether a device from a verified loopback list is released. */
const DisplayProfile *cc_released_lcd_profile(const struct Config *config,
                                             const json_t *devices);

/**
 * @brief Initialize device information cache.
 * @details Fetches and caches device information once at startup for better
 * performance.
 */
int init_device_cache(const struct Config *config);
int cc_refresh_device_cache(const struct Config *config);
int cc_verify_lcd_write_access(const struct Config *config, const json_t *lcd);

/**
 * @brief Update config with device screen dimensions (only if not set in
 * config.json).
 * @details Reads screen dimensions from device cache and updates config ONLY if
 * config.json values are not set (= 0).
 */
int update_config_from_device(struct Config *config);

/**
 * @brief Check if a device has a circular display.
 * @details Known hardware uses device profiles. Unknown devices retain the
 * legacy resolution fallback for backwards compatibility.
 */
int is_circular_display_device(const char *device_name, int screen_width,
                               int screen_height);

/**
 * @brief Get device display name by UID.
 * @details Retrieves the cached device name for a given UID.
 * Cache is populated during init_device_cache().
 * @param device_uid Device UID to look up
 * @return Device name string, or empty string if not found
 */
const char *get_device_name_by_uid(const char *device_uid);

/**
 * @brief Get device type string by UID.
 * @param device_uid Device UID to look up
 * @return Device type string ("CPU","GPU","Liquidctl","Hwmon","CustomSensors"),
 *         or NULL if not found
 */
const char *get_device_type_by_uid(const char *device_uid);

/**
 * @brief Extract device type from JSON device object.
 * @details Checks "type" field first, falls back to "d_type" (used in /status).
 * @param dev JSON device object
 * @return Device type string, or NULL if not found
 */
const char *extract_device_type_from_json(const json_t *dev);

#endif // CC_CONF_H
