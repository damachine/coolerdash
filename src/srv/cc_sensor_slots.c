/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/* Match legacy slots and explicit sensor IDs to readings. */

#include <ctype.h>
#include <string.h>

#include "cc_sensor.h"

static int contains_ci(const char *haystack, const char *needle)
{
    if (!haystack || !needle || needle[0] == '\0')
        return 0;

    const size_t needle_len = strlen(needle);
    for (const char *p = haystack; *p; p++)
    {
        size_t i = 0;
        while (i < needle_len && p[i] &&
               tolower((unsigned char)p[i]) ==
                   tolower((unsigned char)needle[i]))
        {
            i++;
        }
        if (i == needle_len)
            return 1;
    }
    return 0;
}

static int is_cooling_duty_name(const char *name)
{
    return contains_ci(name, "fan") || contains_ci(name, "pump") ||
           contains_ci(name, "cooler") || contains_ci(name, "cooling");
}

static int is_load_duty_name(const char *name)
{
    return contains_ci(name, "load") || contains_ci(name, "usage") ||
           contains_ci(name, "util") || contains_ci(name, "activity") ||
           contains_ci(name, "process") || contains_ci(name, "processor") ||
           contains_ci(name, "gpu") || contains_ci(name, "cpu");
}

/**
 * @brief Check if a slot value is a legacy type.
 */
int is_legacy_sensor_slot(const char *slot_value)
{
    if (!slot_value)
        return 0;
    return (strcmp(slot_value, "cpu") == 0 ||
            strcmp(slot_value, "gpu") == 0 ||
            strcmp(slot_value, "liquid") == 0 ||
            strcmp(slot_value, "none") == 0);
}

/**
 * @brief Map legacy slot name to device type string.
 * @details Returns "CPU", "GPU", "Liquidctl" or NULL for unknown slots.
 */
static const char *get_legacy_slot_device_type(const char *slot_value)
{
    if (strcmp(slot_value, "cpu") == 0)
        return "CPU";
    if (strcmp(slot_value, "gpu") == 0)
        return "GPU";
    if (strcmp(slot_value, "liquid") == 0)
        return "Liquidctl";
    return NULL;
}

static const sensor_entry_t *find_preferred_legacy_duty_sensor(
    const monitor_sensor_data_t *data, const char *target_type,
    int allow_cooling_fallback)
{
    const sensor_entry_t *first_matching = NULL;
    const sensor_entry_t *first_non_cooling = NULL;

    for (int i = 0; i < data->sensor_count; i++)
    {
        const sensor_entry_t *sensor = &data->sensors[i];
        if (sensor->category != SENSOR_CATEGORY_DUTY ||
            strcmp(sensor->device_type, target_type) != 0)
            continue;

        if (!first_matching)
            first_matching = sensor;

        if (!is_cooling_duty_name(sensor->name))
        {
            if (!first_non_cooling)
                first_non_cooling = sensor;
            if (is_load_duty_name(sensor->name))
                return sensor;
        }
    }

    return first_non_cooling || !allow_cooling_fallback
               ? first_non_cooling : first_matching;
}

const sensor_entry_t *find_processor_load(const monitor_sensor_data_t *data,
                                          const char *slot_value)
{
    if (!data || !slot_value ||
        (strcmp(slot_value, "cpu") != 0 && strcmp(slot_value, "gpu") != 0))
        return NULL;
    return find_preferred_legacy_duty_sensor(data, get_legacy_slot_device_type(slot_value), 0);
}

const sensor_entry_t *find_liquid_pump_duty(const monitor_sensor_data_t *data)
{
    if (!data)
        return NULL;

    const sensor_entry_t *liquid = find_sensor_for_slot(data, "liquid");
    for (int i = 0; i < data->sensor_count; i++)
    {
        const sensor_entry_t *sensor = &data->sensors[i];
        if (sensor->category == SENSOR_CATEGORY_DUTY &&
            strcmp(sensor->device_type, "Liquidctl") == 0 &&
            (!liquid || strcmp(sensor->device_uid, liquid->device_uid) == 0) &&
            contains_ci(sensor->name, "pump"))
            return sensor;
    }

    return NULL;
}

/**
 * @brief Find pump RPM sensor for a Liquidctl device.
 * @details Searches for an RPM sensor whose name contains "pump"
 * (case-insensitive). Falls back to first RPM sensor if no pump found.
 * @param data Sensor data collection
 * @return Pointer to pump RPM sensor, or NULL if not found
 */
const sensor_entry_t *find_liquid_pump_rpm(
    const monitor_sensor_data_t *data)
{
    if (!data)
        return NULL;

    const sensor_entry_t *first_rpm = NULL;
    for (int i = 0; i < data->sensor_count; i++)
    {
        if (data->sensors[i].category != SENSOR_CATEGORY_RPM)
            continue;
        if (strcmp(data->sensors[i].device_type, "Liquidctl") != 0)
            continue;

        /* Prefer sensor with "pump" in the name. */
        if (contains_ci(data->sensors[i].name, "pump"))
            return &data->sensors[i];

        if (!first_rpm)
            first_rpm = &data->sensors[i];
    }

    return first_rpm;
}

/**
 * @brief Resolve a legacy slot value to matching sensor entry.
 * @details Maps "cpu"→first CPU sensor, "gpu"→first GPU sensor,
 * "liquid"→first Liquidctl sensor matching the given category.
 */
static const sensor_entry_t *resolve_legacy_slot(
    const monitor_sensor_data_t *data, const char *slot_value,
    sensor_category_t category)
{
    if (!data || !slot_value)
        return NULL;

    const char *target_type = get_legacy_slot_device_type(slot_value);
    if (!target_type)
        return NULL;

    if (category == SENSOR_CATEGORY_DUTY)
        return find_preferred_legacy_duty_sensor(data, target_type, strcmp(slot_value, "gpu") != 0);

    for (int i = 0; i < data->sensor_count; i++)
    {
        if (data->sensors[i].category == category &&
            strcmp(data->sensors[i].device_type, target_type) == 0)
        {
            return &data->sensors[i];
        }
    }

    return NULL;
}

/**
 * @brief Find sensor entry matching a slot value.
 * @details Handles both legacy ("cpu","gpu","liquid") and dynamic
 * ("uid:sensor_name") slot resolution. Always matches temperature sensors.
 */
const sensor_entry_t *find_sensor_for_slot(const monitor_sensor_data_t *data,
                                           const char *slot_value)
{
    if (!data || !slot_value || strcmp(slot_value, "none") == 0)
        return NULL;

    /* Legacy slot resolution */
    if (is_legacy_sensor_slot(slot_value))
        return resolve_legacy_slot(data, slot_value, SENSOR_CATEGORY_TEMP);

    /* Dynamic slot: "device_uid:sensor_name" */
    const char *separator = strchr(slot_value, ':');
    if (!separator || separator == slot_value)
        return NULL;

    size_t uid_len = (size_t)(separator - slot_value);
    const char *sensor_name = separator + 1;

    for (int i = 0; i < data->sensor_count; i++)
    {
        if (strlen(data->sensors[i].device_uid) == uid_len &&
            strncmp(data->sensors[i].device_uid, slot_value, uid_len) == 0 &&
            strcmp(data->sensors[i].name, sensor_name) == 0)
        {
            return &data->sensors[i];
        }
    }

    return NULL;
}

/**
 * @brief Find channel sensor matching a slot value and category.
 * @details Like find_sensor_for_slot() but matches a specific sensor category
 * instead of always matching temperature sensors.
 */
const sensor_entry_t *find_channel_sensor_for_slot(
    const monitor_sensor_data_t *data, const char *slot_value,
    sensor_category_t category)
{
    if (!data || !slot_value || strcmp(slot_value, "none") == 0)
        return NULL;

    /* Legacy slot resolution with custom category */
    if (is_legacy_sensor_slot(slot_value))
        return resolve_legacy_slot(data, slot_value, category);

    /* Dynamic slot: "device_uid:sensor_name" — match by uid + category */
    const char *separator = strchr(slot_value, ':');
    if (!separator || separator == slot_value)
        return NULL;

    size_t uid_len = (size_t)(separator - slot_value);

    for (int i = 0; i < data->sensor_count; i++)
    {
        if (data->sensors[i].category == category &&
            strlen(data->sensors[i].device_uid) == uid_len &&
            strncmp(data->sensors[i].device_uid, slot_value, uid_len) == 0)
        {
            return &data->sensors[i];
        }
    }

    return NULL;
}
