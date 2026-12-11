/* SPDX-License-Identifier: MIT */

#include <string.h>

#include "../srv/cc_conf.h"
#include "../srv/cc_sensor.h"
#include "config_internal.h"

static const char *const legacy_sensor_ids[] = {"cpu", "gpu", "liquid"};

/** @brief Find or create SensorConfig entry by sensor_id. Returns NULL if full. */
static SensorConfig *ensure_sensor_config(Config *config, const char *sensor_id)
{
    for (int i = 0; i < config->sensor_config_count; i++)
    {
        if (strcmp(config->sensor_configs[i].sensor_id, sensor_id) == 0)
            return &config->sensor_configs[i];
    }
    if (config->sensor_config_count >= MAX_SENSOR_CONFIGS)
        return NULL;
    SensorConfig *sc = &config->sensor_configs[config->sensor_config_count++];
    memset(sc, 0, sizeof(SensorConfig));
    cc_safe_strcpy(sc->sensor_id, sizeof(sc->sensor_id), sensor_id);
    return sc;
}

/**
 * @brief Find sensor configuration by sensor ID (public).
 */
const SensorConfig *get_sensor_config(const Config *config,
                                      const char *sensor_id)
{
    if (!config || !sensor_id)
        return NULL;
    for (int i = 0; i < config->sensor_config_count; i++)
    {
        if (strcmp(config->sensor_configs[i].sensor_id, sensor_id) == 0)
            return &config->sensor_configs[i];
    }
    return NULL;
}

/**
 * @brief Set default sensor configurations.
 * @details Ensures cpu, gpu, liquid configs exist with proper threshold defaults.
 */
static void set_default_sensor_configs(Config *config)
{
    for (size_t i = 0; i < sizeof(legacy_sensor_ids) / sizeof(legacy_sensor_ids[0]); i++)
    {
        const char *id = legacy_sensor_ids[i];
        SensorConfig *sensor = ensure_sensor_config(config, id);
        if (!sensor)
            continue;

        const int liquid = strcmp(id, "liquid") == 0;
        if (sensor->threshold_1 == 0.0f)
            sensor->threshold_1 = liquid ? 30.0f : 55.0f;
        if (sensor->threshold_2 == 0.0f)
            sensor->threshold_2 = liquid ? 35.0f : 65.0f;
        if (sensor->threshold_3 == 0.0f)
            sensor->threshold_3 = liquid ? 40.0f : 75.0f;
        if (sensor->max_scale == 0.0f || (liquid && sensor->max_scale == 45.0f))
            sensor->max_scale = liquid ? 60.0f : 115.0f;
    }
}

/**
 * @brief Check if a sensor slot value is valid.
 * @details Accepts legacy ("cpu","gpu","liquid","none") and dynamic ("uid:name").
 */
static int is_valid_sensor_slot(const char *slot)
{
    if (!slot || slot[0] == '\0')
        return 0;

    if (is_legacy_sensor_slot(slot))
        return 1;

    /* Dynamic format: "uid:sensor_name" */
    const char *sep = strchr(slot, ':');
    if (sep && sep != slot && *(sep + 1) != '\0')
        return 1;

    return 0;
}

/**
 * @brief Check if a sensor slot is active (not "none").
 */
static int slot_is_active_str(const char *slot)
{
    if (!slot || slot[0] == '\0')
        return 0;
    return strcmp(slot, "none") != 0;
}

static const char *const slot_names[] = {
    "sensor_slot_1", "sensor_slot_2", "sensor_slot_3"};

/**
 * @brief Validate sensor slot configuration.
 * @details Checks for duplicates (excluding "none") and validates slot values.
 *          All slots may be disabled for a background-only display.
 */
static void validate_sensor_slots(Config *config)
{
    if (!config)
        return;

    int reset_needed = 0;

    const int dual = strcmp(config->display_mode, "dual") == 0;
    if (dual)
        SAFE_STRCPY(config->sensor_slot_2, "none");
    char *slots[] = {config->sensor_slot_1, config->sensor_slot_2, config->sensor_slot_3};
    const char *defaults[] = {"cpu", dual ? "none" : "gpu", dual ? "gpu" : "none"};
    for (int i = 0; i < 3; i++)
    {
        if (is_valid_sensor_slot(slots[i]))
            continue;
        if (slots[i][0])
            log_message(LOG_WARNING, "Invalid %s value, using '%s'", slot_names[i], defaults[i]);
        cc_safe_strcpy(slots[i], CONFIG_MAX_SENSOR_SLOT_LEN, defaults[i]);
    }

    // Check for duplicates (only among active slots, "none" can appear multiple times)
    for (int i = 0; i < 3; i++)
    {
        if (!slot_is_active_str(slots[i]))
            continue;

        for (int j = i + 1; j < 3; j++)
        {
            if (!slot_is_active_str(slots[j]))
                continue;

            if (strcmp(slots[i], slots[j]) == 0)
            {
                log_message(LOG_WARNING, "Duplicate sensor in %s and %s: '%s'. Resetting to defaults.",
                            slot_names[i], slot_names[j], slots[i]);
                reset_needed = 1;
                break;
            }
        }
        if (reset_needed)
            break;
    }

    // Reset to defaults if validation failed
    if (reset_needed)
    {
        for (int i = 0; i < 3; i++)
            cc_safe_strcpy(slots[i], CONFIG_MAX_SENSOR_SLOT_LEN, defaults[i]);
        log_message(LOG_STATUS, "Sensor slots reset to defaults: 1=%s, 2=%s, 3=%s",
                    defaults[0], defaults[1], defaults[2]);
    }
}

/**
 * @brief Load a single sensor config entry from a JSON object.
 * @details Generic loader for thresholds, max_scale, colors, and offsets.
 */
static void load_sensor_config_from_json(json_t *obj, SensorConfig *sc)
{
    if (!obj || !json_is_object(obj) || !sc)
        return;

    json_t *val;

    val = json_object_get(obj, "threshold_1");
    if (val && json_is_number(val))
        sc->threshold_1 = (float)json_number_value(val);

    val = json_object_get(obj, "threshold_2");
    if (val && json_is_number(val))
        sc->threshold_2 = (float)json_number_value(val);

    val = json_object_get(obj, "threshold_3");
    if (val && json_is_number(val))
        sc->threshold_3 = (float)json_number_value(val);

    val = json_object_get(obj, "max_scale");
    if (val && json_is_number(val))
        sc->max_scale = (float)json_number_value(val);

    config_read_color(json_object_get(obj, "threshold_1_color"), &sc->threshold_1_bar);
    config_read_color(json_object_get(obj, "threshold_2_color"), &sc->threshold_2_bar);
    config_read_color(json_object_get(obj, "threshold_3_color"), &sc->threshold_3_bar);
    config_read_color(json_object_get(obj, "threshold_4_color"), &sc->threshold_4_bar);

    val = json_object_get(obj, "offset_x");
    if (val && json_is_integer(val))
        sc->offset_x = (int)json_integer_value(val);

    val = json_object_get(obj, "offset_y");
    if (val && json_is_integer(val))
        sc->offset_y = (int)json_integer_value(val);

    val = json_object_get(obj, "value_to_bar_gap");
    if (val && json_is_number(val))
    {
        double v = json_number_value(val);
        if (v >= 0.0 && v <= 100.0)
            sc->value_to_bar_gap = (float)v;
    }

    val = json_object_get(obj, "label_to_bar_gap");
    if (val && json_is_number(val))
    {
        double v = json_number_value(val);
        if (v >= 0.0 && v <= 100.0)
            sc->label_to_bar_gap = (float)v;
    }

    val = json_object_get(obj, "font_size_temp");
    if (val && json_is_number(val))
        sc->font_size_temp = (float)json_number_value(val);

    val = json_object_get(obj, "label");
    if (json_is_string(val))
    {
        const char *label = json_string_value(val);
        size_t length = json_string_length(val);
        if (length >= sizeof(sc->label))
        {
            length = sizeof(sc->label) - 1;
            /* Jansson validates UTF-8. Drop a partial character at the boundary. */
            while (length > 0 && ((unsigned char)label[length] & 0xc0) == 0x80)
                length--;
        }
        memcpy(sc->label, label, length);
        sc->label[length] = '\0';
    }
}

/**
 * @brief Load sensor configurations from JSON "sensors" map.
 * @details New format: "sensors": { "cpu": {...}, "gpu": {...}, "uid:name": {...} }
 * Also handles legacy format with top-level "cpu", "gpu", "liquid" objects.
 */
static void load_sensors_from_json(json_t *root, Config *config)
{
    /* New format: "sensors" map */
    json_t *sensors = json_object_get(root, "sensors");
    if (sensors && json_is_object(sensors))
    {
        /* A large saved map can contain dozens of discovered sensors.
         * Reserve space for the entries the built-in layouts can use. */
        const size_t legacy_count = sizeof(legacy_sensor_ids) / sizeof(*legacy_sensor_ids);
        if (json_object_size(sensors) > MAX_SENSOR_CONFIGS - legacy_count)
        {
            for (size_t i = 0; i < legacy_count; i++)
                ensure_sensor_config(config, legacy_sensor_ids[i]);

            const char *slots[] = {config->sensor_slot_1, config->sensor_slot_2, config->sensor_slot_3};
            for (size_t i = 0; i < sizeof(slots) / sizeof(*slots); i++)
                if (json_is_object(json_object_get(sensors, slots[i])))
                    ensure_sensor_config(config, slots[i]);
            if (strcmp(config->display_mode, "terminal") == 0)
                for (int i = 0; i < config->widget_tuning_count; i++)
                {
                    const char *source = config->widget_tuning[i].source;
                    if (*source && json_is_object(json_object_get(sensors, source)))
                        ensure_sensor_config(config, source);
                }
        }

        int skipped = 0;
        const char *key;
        json_t *value;
        json_object_foreach(sensors, key, value)
        {
            if (!json_is_object(value))
                continue;
            SensorConfig *sc = ensure_sensor_config(config, key);
            if (sc)
                load_sensor_config_from_json(value, sc);
            else
                skipped++;
        }
        if (skipped)
            log_message(LOG_WARNING, "Skipped %d sensor settings after reaching the %d-entry limit",
                        skipped, MAX_SENSOR_CONFIGS);
        return; /* New format takes priority */
    }

    /* Legacy backward compatibility: top-level "cpu", "gpu", "liquid" */
    for (size_t i = 0; i < sizeof(legacy_sensor_ids) / sizeof(legacy_sensor_ids[0]); i++)
    {
        const char *id = legacy_sensor_ids[i];
        json_t *sensor = json_object_get(root, id);
        if (!json_is_object(sensor))
            continue;
        SensorConfig *sc = ensure_sensor_config(config, id);
        if (sc)
            load_sensor_config_from_json(sensor, sc);
    }

    /* Legacy positioning offsets → migrate to SensorConfig */
    json_t *positioning = json_object_get(root, "positioning");
    if (positioning && json_is_object(positioning))
    {
        const char *offset_keys[][3] = {
            {"temp_offset_x_cpu", "temp_offset_y_cpu", "cpu"},
            {"temp_offset_x_gpu", "temp_offset_y_gpu", "gpu"},
            {"temp_offset_x_liquid", "temp_offset_y_liquid", "liquid"}};

        for (int i = 0; i < 3; i++)
        {
            SensorConfig *sc = ensure_sensor_config(config, offset_keys[i][2]);
            if (!sc)
                continue;

            json_t *ox = json_object_get(positioning, offset_keys[i][0]);
            if (ox && json_is_integer(ox))
                sc->offset_x = (int)json_integer_value(ox);

            json_t *oy = json_object_get(positioning, offset_keys[i][1]);
            if (oy && json_is_integer(oy))
                sc->offset_y = (int)json_integer_value(oy);
        }
    }
}

void config_read_sensors(json_t *root, Config *config)
{
    json_t *display = json_object_get(root, "display");
    char *slots[] = {config->sensor_slot_1, config->sensor_slot_2, config->sensor_slot_3};
    for (size_t i = 0; i < sizeof(slots) / sizeof(slots[0]); i++)
    {
        json_t *slot = json_object_get(display, slot_names[i]);
        if (json_is_string(slot))
            cc_safe_strcpy(slots[i], CONFIG_MAX_SENSOR_SLOT_LEN, json_string_value(slot));
        else if (slot)
            log_message(LOG_WARNING, "%s has non-string type, using default '%s'",
                        slot_names[i], slots[i]);
    }
    load_sensors_from_json(root, config);
}

void config_apply_sensor_defaults(Config *config)
{
    set_default_sensor_configs(config);
    /* Per-sensor color defaults (apply to all sensor configs) */
    for (int i = 0; i < config->sensor_config_count; i++)
    {
        SensorConfig *sc = &config->sensor_configs[i];
        if (!sc->threshold_1_bar.is_set)
            sc->threshold_1_bar = (Color){0, 255, 0, 1};
        if (!sc->threshold_2_bar.is_set)
            sc->threshold_2_bar = (Color){255, 140, 0, 1};
        if (!sc->threshold_3_bar.is_set)
            sc->threshold_3_bar = (Color){255, 70, 0, 1};
        if (!sc->threshold_4_bar.is_set)
            sc->threshold_4_bar = (Color){255, 0, 0, 1};
    }
    validate_sensor_slots(config);
}
