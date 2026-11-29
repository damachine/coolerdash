/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/**
 * @brief Split mode rendering (two bar-free sensor columns).
 * @details Renders the first two active slots from left to right, separated by
 * a centered vertical line. Temperature text uses the configured sensor
 * threshold color; labels and secondary values use the configured label color.
 */

// cppcheck-suppress-begin missingIncludeSystem
#include <cairo/cairo.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
// cppcheck-suppress-end missingIncludeSystem

#include "../device/config.h"
#include "../srv/cc_sensor.h"
#include "display.h"
#include "split.h"
#include "ring.h"
#include "text.h"
#include "render.h"

enum
{
    SPLIT_COLUMN_COUNT = 2,
    SPLIT_VALUE_COUNT = SENSOR_CATEGORY_WATTS + 1,
    SPLIT_WIDGETS_PER_COLUMN = SPLIT_VALUE_COUNT + 1
};

typedef struct
{
    const CustomElement *label;
    const CustomElement *values[SPLIT_VALUE_COUNT];
    const CustomElement *widgets[SPLIT_WIDGETS_PER_COLUMN];
    int count;
} SplitColumn;

static SplitColumn split_columns[SPLIT_COLUMN_COUNT];
static const char *split_cpu_rpm_source;
static int split_has_divider;
static int split_preset_loaded;
static pthread_once_t split_preset_once = PTHREAD_ONCE_INIT;

static void load_split_preset(void)
{
    static CustomLayout preset;
    if (!load_layout_preset("split", &preset))
        return;

    const CustomScreen *screen = &preset.screens[0];
    if (preset.screen_count != 1 || screen->arrangement != CUSTOM_COLUMNS)
    {
        log_message(LOG_ERROR, "Split layout preset requires one screen with columns");
        return;
    }

    for (int i = 0; i < screen->count; i++)
    {
        const CustomElement *widget = &screen->elements[i];
        if (widget->column < 0)
        {
            if (split_has_divider)
                goto invalid_widget;
            split_has_divider = 1;
            continue;
        }

        SplitColumn *column = &split_columns[widget->column];
        const CustomElement **role;
        if (widget->type == CUSTOM_TEXT)
            role = &column->label;
        else if (widget->type == CUSTOM_VALUE && (unsigned)widget->channel < SPLIT_VALUE_COUNT)
            role = &column->values[widget->channel];
        else
            goto invalid_widget;
        if (*role)
            goto invalid_widget;
        *role = widget;
        column->widgets[column->count++] = widget;
    }

    for (int i = 0; i < SPLIT_COLUMN_COUNT; i++)
    {
        const SplitColumn *column = &split_columns[i];
        const CustomElement *temperature = column->values[SENSOR_CATEGORY_TEMP];
        if (!temperature || !temperature->source[0])
        {
            log_message(LOG_ERROR, "Each Split column requires a temperature widget with a source");
            return;
        }
        const CustomElement *rpm = column->values[SENSOR_CATEGORY_RPM];
        if (!split_cpu_rpm_source && rpm && strcmp(temperature->source, "cpu") == 0)
            split_cpu_rpm_source = rpm->source;
    }
    split_preset_loaded = 1;
    return;

invalid_widget:
    log_message(LOG_ERROR, "Unsupported or duplicate widget in the Split layout preset");
}

static void format_channel_value(char *buffer, size_t buffer_size,
                                 const sensor_entry_t *entry,
                                 const char *fallback_unit)
{
    if (!buffer || buffer_size == 0)
        return;

    if (!entry)
    {
        snprintf(buffer, buffer_size, "\xE2\x80\x94");
        return;
    }

    const char *unit = entry->unit[0] ? entry->unit : fallback_unit;
    snprintf(buffer, buffer_size, "%.0f%s%s", entry->value,
             strcmp(unit, "%") == 0 ? "" : " ", unit);
}

static const char *get_split_label(const struct Config *config,
                                   const monitor_sensor_data_t *data,
                                   const char *slot_value,
                                   char short_name[static SENSOR_DEVICE_NAME_LEN])
{
    const SensorConfig *sensor_config = get_sensor_config(config, slot_value);
    if (sensor_config && sensor_config->label[0] != '\0')
        return sensor_config->label;
    for (int i = 0; i < SPLIT_COLUMN_COUNT; i++)
    {
        const SplitColumn *column = &split_columns[i];
        if (column->label && strcmp(slot_value, column->values[SENSOR_CATEGORY_TEMP]->source) == 0)
            return column->label->text;
    }
    return get_slot_label(config, data, slot_value, short_name);
}

static void draw_split_pane(cairo_t *cr, const struct Config *config,
                            const monitor_sensor_data_t *data,
                            const ScalingParams *params,
                            const LayoutBox *pane, const SplitColumn *column,
                            const char *slot_value)
{
    if (!slot_is_active(slot_value))
        return;

    const CustomElement *temperature_widget = column->values[SENSOR_CATEGORY_TEMP];
    log_layout_box(cr, config, "column", pane->x, pane->y, pane->width, pane->height);
    const double text_width = pane->width * 0.96;
    const double min_dimension = fmin((double)config->display_width,
                                      (double)config->display_height);
    const double configured_temp_size = get_slot_font_size(config, slot_value);
    const double temp_size = configured_temp_size > 0.0f
                                 ? scale_value_avg(params, configured_temp_size)
                                 : min_dimension * 4.0;
    const float temperature = get_slot_temperature(data, slot_value);
    char temperature_text[16] = {0};
    format_slot_value_text(temperature_text, sizeof(temperature_text), data,
                           slot_value, temperature);
    const int visible[SPLIT_VALUE_COUNT] = {
        [SENSOR_CATEGORY_TEMP] = 1,
        [SENSOR_CATEGORY_DUTY] = config->split_show_load,
        [SENSOR_CATEGORY_WATTS] = config->split_show_watts,
        [SENSOR_CATEGORY_RPM] = config->split_show_rpm,
    };
    static const char *const units[SPLIT_VALUE_COUNT] = {
        [SENSOR_CATEGORY_DUTY] = "%",
        [SENSOR_CATEGORY_WATTS] = "W",
        [SENSOR_CATEGORY_RPM] = "RPM",
    };
    const CustomElement *visible_widgets[SPLIT_WIDGETS_PER_COLUMN];
    int count = 0, temperature_index = 0;
    for (int i = 0; i < column->count; i++)
    {
        const CustomElement *widget = column->widgets[i];
        if (widget->type == CUSTOM_VALUE && !visible[widget->channel])
            continue;
        if (widget == temperature_widget)
            temperature_index = count;
        visible_widgets[count++] = widget;
    }

    LayoutBox boxes[SPLIT_WIDGETS_PER_COLUMN];
    layout_stack(pane, visible_widgets, count, boxes);
    const Color temperature_color = config->split_ring_by_sensor
                                        ? (Color){255, 255, 255, 1}
                                        : get_slot_bar_color(config, slot_value,
                                                             temperature);
    const double offset_x = scale_value_x(
        params, (double)get_slot_offset_x(config, slot_value));
    const double offset_y = scale_value_y(
        params, (double)get_slot_offset_y(config, slot_value));
    const double center_x = pane->x + pane->width / 2.0 + offset_x;
    const LayoutBox *temp = &boxes[temperature_index];
    const char *face = config->font_face[0] ? config->font_face : temperature_widget->font_face;
    cairo_select_font_face(cr, face, CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    const double rendered_temp_size = render_centered_temperature(
        cr, temperature_text, center_x,
        temp->y + temp->height * 0.5 + offset_y,
        temp_size, pane->width * 0.99, temp->height,
        &temperature_color, params);
    const CustomElement *secondary = column->values[SENSOR_CATEGORY_WATTS];
    if (!secondary)
        secondary = column->values[SENSOR_CATEGORY_RPM];
    if (!secondary)
        secondary = column->values[SENSOR_CATEGORY_DUTY];
    const double secondary_ratio = secondary ? (double)secondary->font_size / temperature_widget->font_size : 1.0;
    const double secondary_size = config->font_size_watts > 0.0f
                                      ? scale_value_avg(params,
                                                        config->font_size_watts)
                                      : rendered_temp_size * secondary_ratio;
    for (int i = 0; i < count; i++)
    {
        if (i == temperature_index)
            continue;
        const CustomElement *widget = visible_widgets[i];
        const LayoutBox *row = &boxes[i];
        const double center_y = row->y + row->height * 0.5 + offset_y;
        if (widget->type == CUSTOM_TEXT)
        {
            char short_name[SENSOR_DEVICE_NAME_LEN];
            const char *label = get_split_label(config, data, slot_value, short_name);
            const double label_ratio = (double)widget->font_size / temperature_widget->font_size;
            render_centered_text(cr, label ? label : "???", center_x, center_y,
                                 fmax(1.0, rendered_temp_size * label_ratio), text_width,
                                 row->height, &config->font_color_label);
            continue;
        }

        const sensor_category_t channel = widget->channel;
        const char *channel_slot = channel == SENSOR_CATEGORY_RPM && split_cpu_rpm_source &&
                                   strcmp(slot_value, "cpu") == 0 ? split_cpu_rpm_source : slot_value;
        const sensor_entry_t *entry = find_channel_sensor_for_slot(data, channel_slot, channel);
        char text[24];
        format_channel_value(text, sizeof(text), entry, units[channel]);
        const double row_size = channel == SENSOR_CATEGORY_DUTY
                                    ? secondary_size * secondary_ratio : secondary_size;
        render_centered_value_with_small_unit(cr, text, center_x, center_y,
                                              fmax(1.0, row_size), text_width, row->height,
                                              &config->font_color_label, params);
    }
}

static void get_split_slots(const struct Config *config, const char *slots[2])
{
    if (!config)
        return;

    const char *configured_slots[] = {
        config->sensor_slot_1,
        config->sensor_slot_2,
        config->sensor_slot_3,
    };
    int active_count = 0;
    for (size_t i = 0; i < sizeof(configured_slots) / sizeof(configured_slots[0]) &&
                       active_count < 2;
         i++)
    {
        if (slot_is_active(configured_slots[i]))
            slots[active_count++] = configured_slots[i];
    }
}

static int paint_split(cairo_t *cr, const Config *config,
                       const monitor_sensor_data_t *data,
                       const ScalingParams *params, const char *const slots[2])
{
    pthread_once(&split_preset_once, load_split_preset);
    if (!split_preset_loaded)
        return 0;

    const unsigned occupied = (slots[0] ? 1U : 0U) | (slots[1] ? 2U : 0U);
    LayoutBox columns[2], divider;
    if (!layout_columns(config, params, occupied, columns, &divider))
    {
        log_message(LOG_ERROR, "Split mode: display is too small for two columns");
        return 0;
    }

    if (config->display_rotation == 0 || params->is_circular)
    {
        if (config->split_ring_by_sensor)
            draw_split_sensor_ring(cr, config, data, params,
                                   slots[0], slots[1]);
        else
            draw_sensor_ring(cr, config, data, params);
    }

    for (int i = 0; i < SPLIT_COLUMN_COUNT; i++)
        draw_split_pane(cr, config, data, params, &columns[i], &split_columns[i], slots[i]);
    if (split_has_divider)
        render_divider(cr, config, &divider, &config->font_color_label);
    return cairo_status(cr) == CAIRO_STATUS_SUCCESS;
}

int paint_split_overlay(cairo_t *cr, const Config *config,
                        const monitor_sensor_data_t *data,
                        const ScalingParams *params)
{
    const char *slots[2] = {NULL, NULL};
    get_split_slots(config, slots);
    return paint_split(cr, config, data, params, slots);
}

int render_split_preview(const struct Config *config,
                         const monitor_sensor_data_t *data,
                         const char *device_name)
{
    ScalingParams params = {0};
    calculate_scaling_params(config, &params, device_name);

    const char *slots[2] = {NULL, NULL};
    get_split_slots(config, slots);
    const FrameRing ring = {
        .first_slot = config->split_ring_by_sensor ? slots[0] : config->sensor_ring_sensor,
        .second_slot = slots[1],
        .split = config->split_ring_by_sensor,
    };
    return render_frame(config, data, &params, paint_split_overlay, &ring);
}
