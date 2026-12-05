/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <curl/curl.h>
#include <stdio.h>
#include <string.h>

#include "hwreport_internal.h"

const char *report_json_string_or_null(const json_t *object, const char *key)
{
    const json_t *value = json_object_get(object, key);
    return json_is_string(value) ? json_string_value(value) : NULL;
}

void report_copy_string_field(json_t *destination, const char *destination_key,
                              const json_t *source, const char *source_key)
{
    const char *value = report_json_string_or_null(source, source_key);
    if (value)
        json_object_set_new(destination, destination_key, json_string(value));
}

void report_copy_integer_field(json_t *destination, const char *destination_key,
                               const json_t *source, const char *source_key)
{
    const json_t *value = json_object_get(source, source_key);
    if (json_is_integer(value))
        json_object_set_new(destination, destination_key,
                            json_integer(json_integer_value(value)));
}

static void copy_number_field(json_t *destination, const char *destination_key,
                              const json_t *source, const char *source_key)
{
    const json_t *value = json_object_get(source, source_key);
    if (json_is_number(value))
        json_object_set_new(destination, destination_key,
                            json_real(json_number_value(value)));
}

static void copy_boolean_field(json_t *destination, const char *destination_key,
                               const json_t *source, const char *source_key)
{
    const json_t *value = json_object_get(source, source_key);
    if (json_is_boolean(value))
        json_object_set_new(destination, destination_key,
                            json_boolean(json_is_true(value)));
}

static void copy_string_array_field(json_t *destination,
                                    const char *destination_key,
                                    const json_t *source,
                                    const char *source_key)
{
    const json_t *values = json_object_get(source, source_key);
    if (!json_is_array(values))
        return;

    json_t *clean = json_array();
    size_t index;
    json_t *value;
    json_array_foreach(values, index, value)
    {
        if (json_is_string(value))
            json_array_append_new(clean,
                                  json_string(json_string_value(value)));
    }
    json_object_set_new(destination, destination_key, clean);
}

json_t *report_sanitize_health(const json_t *health)
{
    json_t *clean = json_object();
    if (!clean)
        return NULL;

    report_copy_string_field(clean, "status", health, "status");
    report_copy_string_field(clean, "description", health, "description");

    const json_t *details = json_object_get(health, "details");
    if (json_is_object(details))
    {
        json_t *clean_details = json_object();
        report_copy_string_field(clean_details, "version", details, "version");
        report_copy_string_field(clean_details, "uptime", details, "uptime");
        report_copy_integer_field(clean_details, "warnings", details, "warnings");
        report_copy_integer_field(clean_details, "errors", details, "errors");
        copy_boolean_field(clean_details, "liquidctl_connected", details,
                           "liquidctl_connected");
        json_object_set_new(clean, "details", clean_details);
    }
    return clean;
}

static json_t *sanitize_lcd_info(const json_t *lcd_info)
{
    json_t *clean = json_object();
    report_copy_integer_field(clean, "screen_width", lcd_info, "screen_width");
    report_copy_integer_field(clean, "screen_height", lcd_info, "screen_height");
    report_copy_integer_field(clean, "max_image_size_bytes", lcd_info,
                       "max_image_size_bytes");
    return clean;
}

static json_t *sanitize_lcd_modes(const json_t *modes)
{
    json_t *clean_modes = json_array();
    if (!json_is_array(modes))
        return clean_modes;

    size_t index;
    json_t *mode;
    json_array_foreach(modes, index, mode)
    {
        if (!json_is_object(mode))
            continue;
        json_t *clean = json_object();
        report_copy_string_field(clean, "name", mode, "name");
        report_copy_string_field(clean, "frontend_name", mode, "frontend_name");
        report_copy_string_field(clean, "type", mode, "type_");
        copy_boolean_field(clean, "brightness", mode, "brightness");
        copy_boolean_field(clean, "orientation", mode, "orientation");
        copy_boolean_field(clean, "image", mode, "image");
        report_copy_integer_field(clean, "colors_min", mode, "colors_min");
        report_copy_integer_field(clean, "colors_max", mode, "colors_max");
        json_array_append_new(clean_modes, clean);
    }
    return clean_modes;
}

static json_t *sanitize_channels(const json_t *channels,
                                 ReportDevice *report_device,
                                 int *has_lcd)
{
    json_t *clean_channels = json_array();
    if (!json_is_object(channels))
        return clean_channels;

    const char *channel_name;
    json_t *channel;
    json_object_foreach((json_t *)channels, channel_name, channel)
    {
        if (!json_is_object(channel))
            continue;

        const json_t *lcd_info = json_object_get(channel, "lcd_info");
        const json_t *lcd_modes = json_object_get(channel, "lcd_modes");
        const int channel_has_lcd =
            json_is_object(lcd_info) ||
            (json_is_array(lcd_modes) && json_array_size(lcd_modes) > 0);

        json_t *clean = json_object();
        json_object_set_new(clean, "name", json_string(channel_name));
        report_copy_string_field(clean, "label", channel, "label");

        const json_t *speed_options = json_object_get(channel, "speed_options");
        if (json_is_object(speed_options))
        {
            json_t *speed = json_object();
            copy_boolean_field(speed, "fixed_enabled", speed_options,
                               "fixed_enabled");
            report_copy_integer_field(speed, "min_duty", speed_options, "min_duty");
            report_copy_integer_field(speed, "max_duty", speed_options, "max_duty");
            json_object_set_new(clean, "speed_options", speed);
        }

        if (json_is_object(lcd_info))
        {
            json_object_set_new(clean, "lcd_info", sanitize_lcd_info(lcd_info));
            const json_t *width = json_object_get(lcd_info, "screen_width");
            const json_t *height = json_object_get(lcd_info, "screen_height");
            if (json_is_integer(width))
                report_device->width = (int)json_integer_value(width);
            if (json_is_integer(height))
                report_device->height = (int)json_integer_value(height);
        }
        if (json_is_array(lcd_modes))
            json_object_set_new(clean, "lcd_modes",
                                sanitize_lcd_modes(lcd_modes));

        if (channel_has_lcd && !*has_lcd)
        {
            snprintf(report_device->channel, sizeof(report_device->channel),
                     "%s", channel_name);
            *has_lcd = 1;
        }
        json_array_append_new(clean_channels, clean);
    }
    return clean_channels;
}

static json_t *sanitize_status(const json_t *status_root,
                               const char *wanted_uid)
{
    const json_t *device = status_root;
    const json_t *devices = json_object_get(status_root, "devices");
    if (json_is_array(devices))
    {
        device = NULL;
        size_t index;
        json_t *candidate;
        json_array_foreach(devices, index, candidate)
        {
            const char *uid = report_json_string_or_null(candidate, "uid");
            if (!wanted_uid || (uid && strcmp(uid, wanted_uid) == 0))
            {
                device = candidate;
                break;
            }
        }
    }
    if (!json_is_object(device))
        return json_object();

    const json_t *history = json_object_get(device, "status_history");
    if (!json_is_array(history) || json_array_size(history) == 0)
        return json_object();

    const json_t *latest = json_array_get(history, json_array_size(history) - 1);
    json_t *clean = json_object();
    json_t *temperatures = json_array();
    json_t *channels = json_array();

    const json_t *temps = json_object_get(latest, "temps");
    if (json_is_array(temps))
    {
        size_t index;
        json_t *temperature;
        json_array_foreach(temps, index, temperature)
        {
            json_t *entry = json_object();
            report_copy_string_field(entry, "name", temperature, "name");
            copy_number_field(entry, "temperature", temperature, "temp");
            json_array_append_new(temperatures, entry);
        }
    }

    const json_t *raw_channels = json_object_get(latest, "channels");
    if (json_is_array(raw_channels))
    {
        size_t index;
        json_t *channel;
        json_array_foreach(raw_channels, index, channel)
        {
            json_t *entry = json_object();
            report_copy_string_field(entry, "name", channel, "name");
            report_copy_integer_field(entry, "rpm", channel, "rpm");
            copy_number_field(entry, "duty", channel, "duty");
            copy_number_field(entry, "watts", channel, "watts");
            report_copy_integer_field(entry, "frequency", channel, "freq");
            json_array_append_new(channels, entry);
        }
    }

    json_object_set_new(clean, "temperatures", temperatures);
    json_object_set_new(clean, "channels", channels);
    return clean;
}

static void collect_status_for_device(ReportContext *context,
                                      ReportDevice *device,
                                      json_t *clean_device)
{
    CURL *curl = curl_easy_init();
    if (!curl)
        return;
    char *escaped = curl_easy_escape(curl, device->uid, 0);
    if (!escaped)
    {
        curl_easy_cleanup(curl);
        return;
    }

    char path[512];
    int written = snprintf(path, sizeof(path), "/status/%s", escaped);
    curl_free(escaped);
    curl_easy_cleanup(curl);
    if (written < 0 || (size_t)written >= sizeof(path))
        return;

    json_t *status = report_get_json_endpoint(
        context, path, "Unable to collect status for one LCD device");
    if (!status)
        return;
    json_object_set_new(clean_device, "status",
                        sanitize_status(status, device->uid));
    json_decref(status);
}

static json_t *sanitize_device(ReportContext *context, const json_t *device,
                               ReportDevice *report_device, int *include)
{
    const char *uid = report_json_string_or_null(device, "uid");
    const char *name = report_json_string_or_null(device, "name");
    const char *type = report_json_string_or_null(device, "d_type");
    if (!type)
        type = report_json_string_or_null(device, "type");

    if (uid)
    {
        snprintf(report_device->uid, sizeof(report_device->uid), "%s", uid);
        report_add_secret(context, uid);
    }
    if (name)
        snprintf(report_device->name, sizeof(report_device->name), "%s", name);

    json_t *clean = json_object();
    json_object_set_new(clean, "id", json_string(report_device->report_id));
    if (name)
        json_object_set_new(clean, "name", json_string(name));
    if (type)
        json_object_set_new(clean, "type", json_string(type));

    const json_t *info = json_object_get(device, "info");
    int has_lcd = 0;
    if (json_is_object(info))
    {
        report_copy_string_field(clean, "model", info, "model");

        const json_t *driver = json_object_get(info, "driver_info");
        if (json_is_object(driver))
        {
            json_t *clean_driver = json_object();
            report_copy_string_field(clean_driver, "type", driver, "drv_type");
            report_copy_string_field(clean_driver, "name", driver, "name");
            report_copy_string_field(clean_driver, "version", driver, "version");
            copy_string_array_field(clean_driver, "locations", driver,
                                    "locations");
            json_object_set_new(clean, "driver", clean_driver);
        }

        const json_t *channels = json_object_get(info, "channels");
        json_object_set_new(clean, "channels",
                            sanitize_channels(channels, report_device, &has_lcd));
    }

    const json_t *liquidctl = json_object_get(device, "lc_info");
    if (json_is_object(liquidctl))
    {
        json_t *clean_liquidctl = json_object();
        report_copy_string_field(clean_liquidctl, "driver_type", liquidctl,
                          "driver_type");
        report_copy_string_field(clean_liquidctl, "firmware_version", liquidctl,
                          "firmware_version");
        copy_boolean_field(clean_liquidctl, "unknown_asetek", liquidctl,
                           "unknown_asetek");
        json_object_set_new(clean, "liquidctl", clean_liquidctl);
    }

    *include = has_lcd || (type && strcmp(type, "Liquidctl") == 0);
    return clean;
}

json_t *report_collect_devices(ReportContext *context, const json_t *root)
{
    json_t *clean_devices = json_array();
    const json_t *devices = json_object_get(root, "devices");
    if (!json_is_array(devices))
    {
        report_add_warning(context, "CoolerControl /devices response has no device list");
        return clean_devices;
    }

    size_t index;
    size_t detected_count = 0;
    json_t *device;
    json_array_foreach(devices, index, device)
    {
        if (!json_is_object(device) ||
            context->device_count >= REPORT_MAX_DEVICES)
            continue;

        ReportDevice candidate;
        memset(&candidate, 0, sizeof(candidate));
        snprintf(candidate.report_id, sizeof(candidate.report_id), "device-%zu",
                 detected_count + 1);

        int include = 0;
        json_t *clean = sanitize_device(context, device, &candidate, &include);
        if (!include)
        {
            json_decref(clean);
            continue;
        }
        detected_count++;

        const char *requested = context->options->device_uid;
        if (requested && requested[0] != '\0' &&
            strcmp(candidate.uid, requested) != 0 &&
            strcmp(candidate.report_id, requested) != 0)
        {
            json_decref(clean);
            continue;
        }

        context->devices[context->device_count] = candidate;
        collect_status_for_device(context,
                                  &context->devices[context->device_count],
                                  clean);
        context->device_count++;
        json_array_append_new(clean_devices, clean);
    }
    if (context->options->device_uid && context->device_count == 0)
        report_add_warning(context, "The selected device was not detected");
    return clean_devices;
}
