/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/* CoolerControl LCD discovery and direct USB ownership checks. */

#define _POSIX_C_SOURCE 200112L

#include <ctype.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include "cc_device_internal.h"
#include "cc_main.h"

/** @brief Extract device type from JSON ("type" or fallback "d_type"). */
const char *extract_device_type_from_json(const json_t *dev)
{
    if (!dev)
        return NULL;

    /* Both DeviceDto (/devices) and DeviceStatusDto (/status) use the "d_type" field. */
    const json_t *type_val = json_object_get(dev, "d_type");
    if (!type_val || !json_is_string(type_val))
    {
        /* Legacy fallback for older CC versions that may have used "type" */
        type_val = json_object_get(dev, "type");
        if (!type_val || !json_is_string(type_val))
            return NULL;
    }

    return json_string_value(type_val);
}

/** @brief Returns 1 if a profile or legacy fallback identifies a circular LCD. */
int is_circular_display_device(const char *device_name, int screen_width,
                               int screen_height)
{
    if (!device_name)
        return 0;

    const DisplayProfile *profile = resolve_display_profile(
        0, 0, device_name, screen_width, screen_height);
    if (profile)
        return profile->shape == DISPLAY_SHAPE_CIRCULAR;

    /* Preserve compatibility for unknown devices until a profile is added. */
    return (screen_width > 240 || screen_height > 240) ? 1 : 0;
}

const json_t *cc_lcd_info(const json_t *device, const char **channel)
{
    const json_t *info = json_object_get(device, "info");
    const json_t *channels = json_object_get(info, "channels");
    const char *const names[] = {"lcd", "display", "screen"};
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
    {
        const json_t *lcd = json_object_get(json_object_get(channels, names[i]), "lcd_info");
        if (json_is_object(lcd))
        {
            if (channel)
                *channel = names[i];
            return lcd;
        }
    }
    if (channel)
        *channel = NULL;
    return NULL;
}

int cc_lcd_dimensions(const json_t *lcd, int *width, int *height)
{
    const json_int_t w = json_integer_value(json_object_get(lcd, "screen_width"));
    const json_int_t h = json_integer_value(json_object_get(lcd, "screen_height"));
    if (w < 1 || h < 1 || w > UINT16_MAX || h > UINT16_MAX)
        return 0;
    *width = (int)w;
    *height = (int)h;
    return 1;
}

/** @brief Extract the liquidctl firmware version from a device object. */
void cc_lcd_firmware(const json_t *dev, char *firmware,
                                 size_t firmware_size)
{
    if (!dev || !firmware || firmware_size == 0)
        return;

    const json_t *lc_info = json_object_get(dev, "lc_info");
    const json_t *version =
        lc_info ? json_object_get(lc_info, "firmware_version") : NULL;
    if (version && json_is_string(version))
        cc_safe_strcpy(firmware, firmware_size, json_string_value(version));
}

/**
 * @brief Convert ASCII character to lower-case without locale dependency.
 */
static char ascii_tolower(char ch)
{
    return (char)tolower((unsigned char)ch);
}

/**
 * @brief Check if a string contains a token case-insensitively.
 */
static int contains_token_ci(const char *haystack, const char *needle)
{
    if (!haystack || !needle || needle[0] == '\0')
        return 0;

    const size_t needle_len = strlen(needle);
    for (size_t i = 0; haystack[i] != '\0'; i++)
    {
        size_t j = 0;
        while (j < needle_len && haystack[i + j] != '\0' &&
               ascii_tolower(haystack[i + j]) == ascii_tolower(needle[j]))
        {
            j++;
        }
        if (j == needle_len)
            return 1;
    }

    return 0;
}

/**
 * @brief Match a pattern list against name, type, and UID.
 * @details Patterns are separated by commas, semicolons, or newlines.
 */
static int pattern_list_matches(const char *pattern_list, const char *device_name,
                                const char *type_str, const char *device_uid)
{
    if (!pattern_list || pattern_list[0] == '\0')
        return 0;

    char token[64];
    size_t token_len = 0;

    for (size_t i = 0;; i++)
    {
        const char ch = pattern_list[i];
        const int is_separator =
            (ch == '\0' || ch == '\n' || ch == '\r' || ch == ',' ||
             ch == ';');

        if (!is_separator)
        {
            if (!(token_len == 0 && isspace((unsigned char)ch)) &&
                token_len + 1 < sizeof(token))
            {
                token[token_len++] = ch;
            }
        }

        if (is_separator)
        {
            while (token_len > 0 &&
                   isspace((unsigned char)token[token_len - 1]))
            {
                token_len--;
            }

            token[token_len] = '\0';
            if (token_len > 0 &&
                (contains_token_ci(device_name, token) ||
                 contains_token_ci(type_str, token) ||
                 contains_token_ci(device_uid, token)))
            {
                return 1;
            }

            token_len = 0;

            if (ch == '\0')
                break;
        }
    }

    return 0;
}

/**
 * @brief Detect common motherboard/mainboard false positives.
 */
static int looks_like_mainboard_device(const char *device_name)
{
    static const char *tokens[] = {
        "mainboard", "motherboard", "chipset", "vrm",
        "z690", "z790", "b650", "b660",
        "x670", "x870", "x570", "b550"};

    if (!device_name)
        return 0;

    for (size_t i = 0; i < sizeof(tokens) / sizeof(tokens[0]); i++)
    {
        if (contains_token_ci(device_name, tokens[i]))
            return 1;
    }

    return 0;
}

/**
 * @brief Get effective LCD detection mode.
 */
static const char *get_detection_mode(const Config *config)
{
    if (!config || config->device_detection_mode[0] == '\0')
        return "strict";
    return config->device_detection_mode;
}

/**
 * @brief Score an LCD candidate based on type, name, and dimensions.
 */
static int64_t score_lcd_candidate(const Config *config, const char *device_uid,
                               const char *device_name, const char *type_str,
                               int screen_width, int screen_height)
{
    int score = 0;
    const char *mode = get_detection_mode(config);
    const int allowlisted = pattern_list_matches(
        config ? config->device_detection_allowlist : NULL, device_name,
        type_str, device_uid);
    const int blocklisted = pattern_list_matches(
        config ? config->device_detection_blocklist : NULL, device_name,
        type_str, device_uid);

    if (allowlisted)
        return 1000 + (int64_t)screen_width * screen_height;

    if (blocklisted)
        return -1000;

    if (type_str && strcmp(type_str, "Liquidctl") == 0)
        score += 30;
    else if (type_str &&
             (strcmp(type_str, "Hwmon") == 0 ||
              strcmp(type_str, "CustomSensors") == 0 ||
              strcmp(type_str, "CPU") == 0 || strcmp(type_str, "GPU") == 0 ||
              strcmp(type_str, "ServicePlugin") == 0)) /* CC v4.3.0: plugins are never LCD hw */
        score -= 40;
    else if (type_str && type_str[0] != '\0')
        score += 8;

    if (contains_token_ci(device_name, "kraken") ||
        contains_token_ci(device_name, "elite") ||
        contains_token_ci(device_name, "hydro") ||
        contains_token_ci(device_name, "capellix") ||
        contains_token_ci(device_name, "lcd") ||
        contains_token_ci(device_name, "display") ||
        contains_token_ci(device_name, "screen") ||
        contains_token_ci(device_name, "aio"))
    {
        score += 24;
    }

    if (looks_like_mainboard_device(device_name))
        score -= 80;

    if (screen_width == screen_height)
        score += 6;
    else
        score += 3;

    if (screen_width >= 240 && screen_height >= 240)
        score += 4;

    if (strcmp(mode, "relaxed") == 0)
        return (score < 0) ? 0 : score;

    if (strcmp(mode, "balanced") == 0)
        return (score >= 0) ? score : -1;

    if (looks_like_mainboard_device(device_name))
        return -1;

    return (score >= 20) ? score : -1;
}

/**
 * @brief Search for the best CoolerControl LCD device candidate.
 * @details Uses UID, LCD metadata, and configurable allow/block heuristics.
 */
const json_t *cc_find_lcd_device(const Config *config, const json_t *devices)
{
    const json_t *best_dev = NULL;
    int64_t best_score = -1001;
    int candidate_count = 0;

    const size_t device_count = json_array_size(devices);
    for (size_t i = 0; i < device_count; i++)
    {
        const json_t *dev = json_array_get(devices, i);
        if (!dev)
            continue;

        const char *type_str = extract_device_type_from_json(dev);
        const json_t *name_val = json_object_get(dev, "name");
        const char *name = name_val ? json_string_value(name_val) : "unknown";
        const char *uid = json_string_value(json_object_get(dev, "uid"));
        char uid_value[CC_UID_SIZE];
        int width = 0;
        int height = 0;

        if (!uid || !*uid)
        {
            log_message(LOG_INFO,
                        "Skipping CoolerControl device without usable UID: %s [%s]",
                        name ? name : "unknown",
                        type_str ? type_str : "unknown type");
            continue;
        }

        if (!cc_lcd_dimensions(cc_lcd_info(dev, NULL), &width, &height))
        {
            log_message(LOG_INFO,
                        "Skipping CoolerControl device without LCD info: %s [%s]",
                        name ? name : "unknown",
                        type_str ? type_str : "unknown type");
            continue;
        }

        cc_safe_strcpy(uid_value, sizeof(uid_value), uid);

        int64_t score = score_lcd_candidate(config, uid_value, name, type_str, width,
                                        height);
        if (score < 0)
        {
            log_message(LOG_INFO,
                        "Skipping filtered LCD candidate: %s [%s] (%dx%d)",
                        name ? name : "unknown",
                        type_str ? type_str : "unknown type", width, height);
            continue;
        }

        candidate_count++;
        if (score > best_score)
        {
            best_score = score;
            best_dev = dev;
        }

        log_message(LOG_INFO,
                    "LCD candidate score=%" PRId64 ": %s [%s] (%dx%d, uid=%s)", score,
                    name ? name : "unknown",
                    type_str ? type_str : "unknown type", width, height,
                    uid_value[0] != '\0' ? uid_value : "n/a");
    }

    if (candidate_count == 0)
    {
        log_message(LOG_WARNING,
                    "No suitable LCD device candidates found after filtering");
    }

    return best_dev;
}

/* The USB transport verifies the local VID:PID. Only the local CoolerControl
 * daemon can confirm that this LCD is released. */
/* devices must come from a fetch that verified the loopback peer. */
const DisplayProfile *cc_released_lcd_profile(const Config *config,
                                             const json_t *devices,
                                             char released_uid[CC_UID_SIZE])
{
    const json_t *device;
    size_t index;
    char uid[CC_UID_SIZE] = {0};
    const DisplayProfile *match = NULL;
    json_array_foreach(devices, index, device)
    {
        const char *name = json_string_value(json_object_get(device, "name"));
        const char *type = extract_device_type_from_json(device);
        const DisplayProfile *profile = identify_display_profile(name);
        if (!profile || !profile->stream_fps ||
            !type || strcmp(type, "Liquidctl") != 0)
            continue;

        const char *id = json_string_value(json_object_get(device, "uid"));
        /* A released LCD has no channel dimensions in CoolerControl. */
        if (score_lcd_candidate(config, id, name, type,
                                profile->native_width, profile->native_height) < 0)
        {
            log_message(LOG_INFO, "Skipping filtered USB LCD candidate: %s", name);
            continue;
        }

        const json_t *info = json_object_get(device, "info");
        const json_t *channels = json_object_get(info, "channels");
        if (match || !json_is_object(channels) || !id || strlen(id) != 64 ||
            strspn(id, "0123456789abcdefABCDEF") != 64)
        {
            match = NULL;
            break;
        }
        if (json_object_get(channels, "lcd") ||
            json_object_get(channels, "display") ||
            json_object_get(channels, "screen"))
        {
            log_message(LOG_WARNING, "GIF with sensors: %s LCD channel is enabled in CoolerControl",
                        profile->name);
            break;
        }
        if (profile->stream_firmware_major)
        {
            char firmware[CC_FIRMWARE_SIZE] = {0};
            cc_lcd_firmware(device, firmware, sizeof(firmware));
            const size_t major_digits = strspn(firmware, "0123456789");
            if (major_digits == 0 || firmware[major_digits] != '.' ||
                strtoul(firmware, NULL, 10) != profile->stream_firmware_major ||
                !isdigit((unsigned char)firmware[major_digits + 1]))
            {
                log_message(LOG_WARNING, "GIF with sensors: %s requires confirmed firmware %u.x",
                            profile->name, profile->stream_firmware_major);
                break;
            }
        }
        cc_safe_strcpy(uid, sizeof(uid), id);
        match = profile;
    }
    if (!match)
        return NULL;

    json_t *settings = cc_fetch_device_settings(config, uid, 1);
    int released = json_is_array(settings);
    json_array_foreach(settings, index, device)
    {
        json_t *lcd = json_object_get(device, "lcd");
        if (!json_is_object(device))
        {
            released = 0;
            break;
        }
        if (lcd && !json_is_null(lcd))
        {
            log_message(LOG_WARNING, "GIF with sensors: %s has a saved LCD setting in CoolerControl",
                        match->name);
            released = 0;
            break;
        }
    }
    json_decref(settings);
    if (released)
        cc_safe_strcpy(released_uid, CC_UID_SIZE, uid);
    return released ? match : NULL;
}
