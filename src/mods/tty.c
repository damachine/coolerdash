/* SPDX-License-Identifier: MIT */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "tty.h"
#include "bar.h"
#include "readings.h"
#include "render.h"
#include "text.h"

static const double label_scale = 0.68;
static const double fraction_scale = 0.62;
static const double unit_scale = 0.64;

typedef struct
{
    const CustomElement *label, *value, *bar;
} TerminalWidgets;

static pthread_once_t tty_preset_once = PTHREAD_ONCE_INIT;
static const CustomElement *tty_tile, *tty_prompt, *tty_heading;
static TerminalWidgets tty_widgets[CUSTOM_LAYOUT_MAX_ELEMENTS / 2];
static int tty_row_count;

static void load_terminal_preset(void)
{
    static CustomLayout preset;
    if (!load_layout_preset("terminal", &preset))
        return;
    const CustomScreen *screen = &preset.screens[0];
    const int prompt_index = screen->count > 0 && screen->elements[0].type == CUSTOM_FRAME;
    if (preset.screen_count != 1 || screen->count < prompt_index + 4 ||
        screen->elements[prompt_index].type != CUSTOM_TEXT ||
        screen->elements[prompt_index + 1].type != CUSTOM_TEXT)
    {
        log_message(LOG_ERROR, "Invalid header in the TTY layout preset");
        return;
    }

    int count = 0;
    for (int i = prompt_index + 2; i < screen->count;)
    {
        const CustomElement *label = &screen->elements[i++];
        if (i == screen->count || label->type != CUSTOM_TEXT ||
            screen->elements[i].type != CUSTOM_VALUE)
        {
            log_message(LOG_ERROR, "Invalid row in the TTY layout preset");
            return;
        }
        const CustomElement *value = &screen->elements[i++];
        const CustomElement *bar = NULL;
        if (i < screen->count && screen->elements[i].type == CUSTOM_BAR)
            bar = &screen->elements[i++];
        tty_widgets[count++] = (TerminalWidgets){label, value, bar};
    }
    tty_tile = prompt_index ? &screen->elements[0] : NULL;
    tty_prompt = &screen->elements[prompt_index];
    tty_heading = &screen->elements[prompt_index + 1];
    tty_row_count = count;
}

typedef struct
{
    const TerminalWidgets *widgets;
    const char *value_source;
    const char *bar_source;
    double left;
    double value_right;
    double bar_left;
    double bar_width;
    double baseline;
    double font_size;
    double scale;
    int fit_text_together;
} TerminalRow;

static int ordered_terminal_widgets(const Config *config, const TerminalWidgets *ordered[])
{
    int used[CUSTOM_LAYOUT_MAX_ELEMENTS / 2] = {0};
    int count = 0;
    for (size_t i = 0; i < TTY_SLOT_COUNT; i++)
    {
        const char *source = config->tty_slots[i];
        if (strcmp(source, "none") == 0)
            continue;
        int row = 0;
        while (row < tty_row_count && strcmp(source, tty_widgets[row].value->source) != 0)
            row++;
        if (row == tty_row_count || used[row])
            return -1;
        used[row] = 1;
        ordered[count++] = &tty_widgets[row];
    }
    return count;
}

static int terminal_rows(const Config *config, TerminalRow rows[])
{
    pthread_once(&tty_preset_once, load_terminal_preset);
    const TerminalWidgets *ordered[TTY_SLOT_COUNT];
    const int selected = ordered_terminal_widgets(config, ordered);
    const int row_count = selected < 0 ? tty_row_count : selected;
    int count = 0;
    for (int i = 0; i < row_count; i++)
    {
        const TerminalWidgets *widgets = selected < 0 ? &tty_widgets[i] : ordered[i];
        const WidgetTuning *value_style = get_widget_tuning(config, widgets->value);
        const char *value = value_style->source[0] ? value_style->source : widgets->value->source;
        const char *bar = NULL;
        if (widgets->bar)
        {
            const WidgetTuning *bar_style = get_widget_tuning(config, widgets->bar);
            bar = bar_style->source[0] ? bar_style->source :
                  slot_is_active(value) ? widgets->bar->source : NULL;
        }
        if (slot_is_active(value) || slot_is_active(bar))
            rows[count++] = (TerminalRow){.widgets = widgets,
                .value_source = slot_is_active(value) ? value : NULL,
                .bar_source = slot_is_active(bar) ? bar : NULL};
    }
    return count;
}

int terminal_needs_sensor_data(const Config *config)
{
    TerminalRow rows[CUSTOM_LAYOUT_MAX_ELEMENTS / 2];
    const int count = terminal_rows(config, rows);
    for (int i = 0; i < count; i++)
    {
        const char *const sources[] = {rows[i].value_source, rows[i].bar_source};
        for (size_t j = 0; j < sizeof(sources) / sizeof(*sources); j++)
        {
            const char *source = sources[j];
            if (source && get_custom_source(source) != CUSTOM_SOURCE_RAM_USED &&
                get_custom_source(source) != CUSTOM_SOURCE_RAM_LOAD)
                return 1;
        }
    }
    return 0;
}

typedef struct
{
    cairo_text_extents_t label;
    cairo_text_extents_t value;
    cairo_text_extents_t fraction;
    cairo_text_extents_t unit;
    double value_width;
    double unit_width;
} TerminalText;

static void draw_centered(cairo_t *cr, double x, double baseline, const char *text)
{
    cairo_text_extents_t ink;
    cairo_text_extents(cr, text, &ink);
    cairo_move_to(cr, x - ink.x_bearing - ink.width / 2, baseline);
    cairo_show_text(cr, text);
}

static double measure_row_text(cairo_t *cr, TerminalText *text, double size, double unit_size,
                               const char *value, const char *fraction, const char *unit)
{
    cairo_set_font_size(cr, size);
    cairo_text_extents(cr, value, &text->value);
    text->value_width = text->value.width;
    if (*fraction)
    {
        cairo_set_font_size(cr, size * fraction_scale);
        cairo_text_extents(cr, fraction, &text->fraction);
        text->value_width += text->fraction.width + size * 0.03;
    }
    cairo_set_font_size(cr, unit_size);
    cairo_text_extents(cr, unit, &text->unit);
    text->unit_width = *unit ? text->unit.width + size * 0.12 : 0;
    return text->label.width + text->value_width + text->unit_width + size * 0.34;
}

static void draw_terminal_border(cairo_t *cr, const Config *config, const WidgetTuning *tuning,
                                 const LayoutBox *box, double scale)
{
    if (tuning->border <= 0)
        return;
    const double line = fmin(tuning->border * scale, fmin(box->width, box->height) / 2);
    set_cairo_color(cr, &config->layout_bar_color_border);
    cairo_set_line_width(cr, line);
    cairo_rectangle(cr, box->x + line / 2, box->y + line / 2, box->width - line, box->height - line);
    cairo_stroke(cr);
}

static void select_terminal_font(cairo_t *cr, const Config *config,
                                 const WidgetTuning *tuning, cairo_font_weight_t weight)
{
    const char *face = tuning->font_face[0] ? tuning->font_face : config->tty_font_face;
    cairo_select_font_face(cr, face, CAIRO_FONT_SLANT_NORMAL, weight);
}

static void draw_row(cairo_t *cr, const Config *config, const TerminalRow *row,
                     const char *label, const char *value, const char *fraction, const char *unit)
{
    TerminalText text;
    const TerminalWidgets *widgets = row->widgets;
    const double scale = row->scale;
    const WidgetTuning *label_style = get_widget_tuning(config, widgets->label);
    const WidgetTuning *value_style = get_widget_tuning(config, widgets->value);
    const int custom_face = label_style->font_face[0] || value_style->font_face[0];
    const int temperature = strcmp(unit, "°") == 0;
    double label_size = label_style->font_size ? label_style->font_size * scale : row->font_size * label_scale;
    double font_size = value_style->font_size ? value_style->font_size * scale : row->font_size;
    double unit_size = font_size * unit_scale * (temperature ? 1.75 : 1);
    const double available = row->value_right - row->left;
    if (label_style->font_face[0])
        select_terminal_font(cr, config, label_style, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, label_size);
    cairo_text_extents(cr, label, &text.label);
    if (strcmp(row->value_source, widgets->value->source) != 0 && text.label.width > available * 0.48)
    {
        label_size *= available * 0.48 / text.label.width;
        cairo_set_font_size(cr, label_size);
        cairo_text_extents(cr, label, &text.label);
    }
    if (custom_face)
        select_terminal_font(cr, config, value_style, CAIRO_FONT_WEIGHT_NORMAL);
    const double span = measure_row_text(cr, &text, font_size, unit_size, value, fraction, unit);
    if (span > available)
    {
        if (row->fit_text_together && !label_style->font_size && !value_style->font_size)
        {
            const double factor = available / span;
            label_size *= factor;
            font_size *= factor;
            unit_size *= factor;
            if (custom_face)
                select_terminal_font(cr, config, label_style, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, label_size);
            cairo_text_extents(cr, label, &text.label);
            if (custom_face)
                select_terminal_font(cr, config, value_style, CAIRO_FONT_WEIGHT_NORMAL);
        }
        else
        {
            const double fixed_width = text.label.width + (temperature ? text.unit.width : 0);
            font_size = fmax(1, floor(font_size * (available - fixed_width) / (span - fixed_width)));
            if (!temperature)
                unit_size = font_size * unit_scale;
        }
        measure_row_text(cr, &text, font_size, unit_size, value, fraction, unit);
    }

    double value_top = row->baseline + text.value.y_bearing;
    if (!*unit)
    {
        cairo_text_extents_t digit;
        cairo_set_font_size(cr, font_size);
        cairo_text_extents(cr, "0", &digit);
        value_top = row->baseline + digit.y_bearing;
    }
    set_cairo_color(cr, &config->font_color_label);
    if (custom_face)
        select_terminal_font(cr, config, label_style, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, label_size);
    render_text_line(cr, label, &text.label, row->left + label_style->x * scale,
                     value_top - text.label.y_bearing + label_style->y * scale,
                     text.label.width, CUSTOM_TEXT_ALIGN_LEFT);

    set_cairo_color(cr, &config->font_color_temp);
    const double right = row->value_right + value_style->x * scale;
    const double baseline = row->baseline + value_style->y * scale;
    const double value_end = right - text.unit_width;
    if (custom_face)
        select_terminal_font(cr, config, value_style, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, font_size);
    render_text_line(cr, value, &text.value, value_end - text.value_width,
                     baseline, text.value.width, CUSTOM_TEXT_ALIGN_LEFT);
    if (*fraction)
    {
        cairo_set_font_size(cr, font_size * fraction_scale);
        render_text_line(cr, fraction, &text.fraction, value_end - text.fraction.width,
                         baseline, text.fraction.width, CUSTOM_TEXT_ALIGN_LEFT);
    }
    if (*unit)
    {
        const double unit_baseline = temperature ? value_top - text.unit.y_bearing + value_style->y * scale : baseline;
        cairo_set_font_size(cr, unit_size);
        render_text_line(cr, unit, &text.unit, right - text.unit.width,
                         unit_baseline, text.unit.width, CUSTOM_TEXT_ALIGN_LEFT);
    }
    if (value_style->font_face[0])
        cairo_select_font_face(cr, config->tty_font_face, CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
}

static void draw_terminal_bar(cairo_t *cr, const Config *config, const monitor_sensor_data_t *data,
                              const TerminalRow *row, WidgetReadings *readings)
{
    const CustomElement *bar = row->widgets->bar;
    const char *source = row->bar_source;
    const double scale = row->scale;
    const sensor_entry_t *sensor = get_source_reading(config, data, source, bar->channel, readings);
    double progress = 0;
    if (sensor)
    {
        progress = widget_progress(bar, sensor->value);
        if (get_custom_source(source) == CUSTOM_SOURCE_RAM_USED)
            progress = readings->memory_load;
        else if (strcmp(source, bar->source) != 0 && strcmp(sensor->unit, "%") != 0)
            progress = sensor->value / get_slot_max_scale(config, source);
    }
    const WidgetTuning *style = get_widget_tuning(config, bar);
    const double width = style->width ? style->width * scale : row->bar_width;
    const double default_height = fmin(row->font_size * 0.35, row->bar_width / 3.0);
    const double height = style->height ? style->height * scale : default_height;
    const LayoutBox box = {row->bar_left + style->x * scale,
                           row->baseline - default_height * 1.18 + style->y * scale, width, height};
    const int segments = style->segments ? style->segments : bar->segments;
    log_layout_box(cr, config, "bar", box.x, box.y, width, height);
    draw_segment_bar(cr, box.x, box.y, width, height, segments,
                     fmax(0, fmin(1, progress)), &bar->color, style->gap);
    draw_terminal_border(cr, config, style, &box, scale);
}

static const char *terminal_label(const Config *config, const TerminalRow *row)
{
    const char *source = row->value_source;
    if (strcmp(source, row->widgets->value->source) == 0)
        return row->widgets->label->text;
    const SensorConfig *sensor = get_sensor_config(config, source);
    if (sensor && sensor->label[0])
        return sensor->label;
    const char *name = strchr(source, ':');
    if (name)
        return name + 1;
    if (strncmp(source, "cpu", 3) == 0)
        return "CPU";
    if (strncmp(source, "gpu", 3) == 0)
        return "GPU";
    if (strncmp(source, "ram-", 4) == 0)
        return "RAM";
    return strcmp(source, "power") == 0 ? "PWR" : "LIQ";
}

static void draw_sensor_value(cairo_t *cr, const Config *config, const monitor_sensor_data_t *data,
                             const TerminalRow *row, WidgetReadings *readings)
{
    const char *slot = row->value_source;
    const char *label = terminal_label(config, row);
    const CustomSource source = get_custom_source(slot);
    char value[24] = "—";
    char fraction[sizeof(value)] = "";
    char unit[SENSOR_UNIT_LEN] = "";
    if (source == CUSTOM_SOURCE_POWER)
    {
        const char *power_label;
        double watts;
        if (read_processor_power(data, &watts, &power_label))
        {
            snprintf(value, sizeof(value), "%.0f", watts);
            snprintf(unit, sizeof(unit), "W");
        }
        if (strcmp(power_label, "PWR") != 0)
            label = power_label;
    }
    else
    {
        const sensor_entry_t *sensor = get_source_reading(config, data, slot, row->widgets->value->channel, readings);
        if (sensor)
        {
            const char *display_unit = row->widgets->value->channel == SENSOR_CATEGORY_TEMP &&
                source == CUSTOM_SOURCE_SENSOR && get_slot_is_temp(data, slot) ? "°" : sensor->unit;
            snprintf(unit, sizeof(unit), "%s", display_unit);
            snprintf(value, sizeof(value), "%.*f", sensor->use_decimal ? 1 : 0, sensor->value);
            if (strcmp(slot, "liquid") == 0)
            {
                char *decimal = strpbrk(value, ".,");
                if (decimal)
                {
                    snprintf(fraction, sizeof(fraction), "%s", decimal);
                    *decimal = '\0';
                }
            }
        }
    }
    draw_row(cr, config, row, label, value, fraction, unit);
}

static void draw_prompt(cairo_t *cr, const Config *config, const ScalingParams *params,
                        double left, double top, double height, double scale)
{
    if (config->tty_icon == TTY_ICON_OFF)
        return;

    const int large = config->tty_icon == TTY_ICON_LARGE;
    const double center_x = params->circle_center_x;
    const double tile_y = top + height * 0.175;
    if (large && tty_tile)
    {
        const WidgetTuning *style = get_widget_tuning(config, tty_tile);
        const double to_pixels = 240.0 / CUSTOM_LAYOUT_GRID;
        const double tile_width = (style->width ? style->width : round(tty_tile->width * to_pixels)) * scale;
        const double tile_height = (style->height ? style->height : round(tty_tile->height * to_pixels)) * scale;
        const LayoutBox box = {center_x - tile_width / 2.0 + style->x * scale,
                               tile_y - tile_height / 2.0 + style->y * scale,
                               tile_width, tile_height};
        paint_widget_frame(cr, tty_tile, &box, scale);
        draw_terminal_border(cr, config, style, &box, scale);
    }

    const WidgetTuning *style = get_widget_tuning(config, tty_prompt);
    set_cairo_color(cr, &config->font_color_label);
    select_terminal_font(cr, config, style, tty_prompt->bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    const int size = style->font_size ? style->font_size : large ? tty_prompt->font_size : 16;
    cairo_set_font_size(cr, size * scale);
    if (large)
    {
        draw_centered(cr, center_x + style->x * scale, tile_y + (6 + style->y) * scale, tty_prompt->text);
        return;
    }

    cairo_text_extents_t ink;
    cairo_text_extents(cr, tty_prompt->text, &ink);
    double prompt_top = top + height * 0.13;
    if (params->is_circular)
    {
        /* Lower the prompt until its left-aligned ink fits inside the circle. */
        const double radius = params->circle_radius;
        const double dx = fmax(fabs(left - center_x), fabs(left + ink.width - center_x));
        const double edge_y = params->circle_center_y - sqrt(fmax(0, radius * radius - dx * dx));
        prompt_top = fmax(prompt_top, edge_y + 2 * scale);
    }
    cairo_move_to(cr, left - ink.x_bearing + style->x * scale, prompt_top - ink.y_bearing + style->y * scale);
    cairo_show_text(cr, tty_prompt->text);
}

int paint_terminal_overlay(cairo_t *cr, const Config *config,
                           const monitor_sensor_data_t *data,
                           const ScalingParams *params)
{
    TerminalRow rows[CUSTOM_LAYOUT_MAX_ELEMENTS / 2];
    const int count = terminal_rows(config, rows);
    if (!tty_row_count)
        return 0;
    if (!count && config->tty_icon == TTY_ICON_OFF)
        return 1;

    const double height = params->is_circular ? params->circle_radius * 2.0
                                              : config->display_height;
    const double scale = params->is_circular ? height / 240.0 : params->scale_uniform;
    const double top = params->circle_center_y - height / 2.0;
    double first_row = 0.36;
    if (config->tty_icon == TTY_ICON_SMALL)
        first_row = 0.31;
    else if (config->tty_icon == TTY_ICON_OFF)
        first_row = params->is_circular ? 0.26 : 0.22;
    const double earliest = top + height * first_row;
    const double last = top + height * (params->is_circular ? 0.84 : 0.90);
    const int intervals = count ? count - 1 : 0;
    const int sparse = count > 0 && count < tty_row_count;
    const double ascent = 0.85;
    const double descent = 0.25;
    const double width_limit = config->display_width / (3.0 + 3.0 * count / tty_row_count);
    double step = fmin((last - earliest) / (intervals > 0 ? intervals : 1),
                       width_limit);
    double font_size = step * 1.10;
    double row_top = earliest;
    if (sparse && params->is_circular)
    {
        /* Fit the full text bands and keep the shared columns near the widest part of the LCD. */
        const double line_height = 0.92;
        row_top -= height * 0.08;
        font_size = fmin((last - row_top) / (intervals * line_height + ascent + descent),
                         width_limit * 1.10);
        step = font_size * line_height;
    }
    const double baseline_offset = sparse ? font_size * (ascent - descent) / 2.0 : 0.0;
    const double spacing = fmax(scale * 4, step + config->tty_row_spacing * scale);
    const double first = (row_top + last - intervals * spacing) / 2.0 + baseline_offset;
    const double margin = config->display_width * 0.05;
    const double fallback_width = config->display_width - 2 * margin;
    double column_left = margin;
    double column_width = fallback_width;
    int has_bars = 0;
    const char *heading_text = tty_heading->text;
    for (int i = 0; i < count; i++)
    {
        TerminalRow *row = &rows[i];
        row->baseline = first + i * spacing;
        row->font_size = font_size;
        row->scale = scale;
        row->fit_text_together = sparse;
        if (row->bar_source)
        {
            has_bars = 1;
            if (strcmp(row->bar_source, row->widgets->bar->source) != 0)
                heading_text = "GAUGE";
        }
        double left, width;
        calculate_safe_region_bounds(params, row->baseline - font_size * ascent,
                                     font_size * (ascent + descent), 0.94, margin, fallback_width,
                                     &left, &width);
        column_left = fmax(column_left, left);
        column_width = fmin(column_width, width);
    }

    const double value_right = column_left + column_width * (has_bars ? 0.73 : 1);
    const double bar_left = column_left + column_width * 0.78;
    const double bar_width = column_width * 0.22;
    for (int i = 0; i < count; i++)
    {
        rows[i].left = column_left;
        rows[i].value_right = !rows[i].bar_source && rows[i].widgets->bar
                                  ? column_left + column_width : value_right;
        rows[i].bar_left = rows[i].value_source ? bar_left : column_left;
        rows[i].bar_width = rows[i].value_source ? bar_width : column_width;
        log_layout_box(cr, config, "row", column_left, rows[i].baseline - font_size * ascent,
                       column_width, font_size * (ascent + descent));
    }

    cairo_save(cr);
    draw_prompt(cr, config, params, column_left, top, height, scale);

    cairo_select_font_face(cr, config->tty_font_face, CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    if (config->tty_icon != TTY_ICON_OFF && has_bars)
    {
        const WidgetTuning *style = get_widget_tuning(config, tty_heading);
        if (style->font_face[0])
            select_terminal_font(cr, config, style, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, style->font_size ? style->font_size * scale :
                            fmax(tty_heading->font_size * scale, font_size * 0.40));
        set_cairo_color(cr, &config->font_color_label);
        const double heading_y = first - font_size * 0.82;
        cairo_text_extents_t heading;
        cairo_text_extents(cr, heading_text, &heading);
        double heading_left, heading_width;
        calculate_safe_region_bounds(params, heading_y + heading.y_bearing, heading.height,
                                     0.94, margin, fallback_width, &heading_left, &heading_width);
        const double heading_x = fmin(bar_left + bar_width / 2.0,
                                      heading_left + heading_width - heading.width / 2.0);
        draw_centered(cr, heading_x + style->x * scale, heading_y + style->y * scale, heading_text);
        if (style->font_face[0])
            cairo_select_font_face(cr, config->tty_font_face, CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    }
    WidgetReadings readings = {0};
    for (int i = 0; i < count; i++)
    {
        if (rows[i].value_source)
            draw_sensor_value(cr, config, data, &rows[i], &readings);
        if (rows[i].bar_source)
            draw_terminal_bar(cr, config, data, &rows[i], &readings);
    }

    cairo_restore(cr);
    return cairo_status(cr) == CAIRO_STATUS_SUCCESS;
}
