/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "render.h"
#include "background.h"
#include "bar.h"
#include "readings.h"
#include "ring.h"
#include "text.h"
#include "widget_media.h"

static cairo_status_t write_oriented_surface_png(
    cairo_surface_t *source, const Config *config, int width, int height,
    const char *path, const monitor_sensor_data_t *ring_data,
    const ScalingParams *ring_params, const char *const ring_slots[2]);

int render_frame(const Config *config, const monitor_sensor_data_t *data,
                 const ScalingParams *params, OverlayPainter paint,
                 const char *const ring_slots[2])
{
    cairo_surface_t *surface = NULL;
    cairo_t *cr = create_cairo_context(config, &surface);
    if (!cr)
        return 0;

    paint_display_background(cr, config);
    int success = paint(cr, config, data, params);
    if (!success)
        log_message(LOG_ERROR, "Cairo drawing error: %s",
                    cairo_status_to_string(cairo_status(cr)));
    else
    {
        const char *path = config->paths_image_coolerdash;
        const cairo_status_t status = write_oriented_surface_png(
            surface, config, config->display_width, config->display_height,
            path, data, params, ring_slots);
        success = status == CAIRO_STATUS_SUCCESS;
        if (!success)
            log_message(LOG_ERROR, "Failed to write PNG image: %s", path);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return success;
}

static void paint_element_text(cairo_t *cr, const Config *config,
                               const CustomElement *element,
                               const sensor_entry_t *sensor, double scale,
                               double width, double height, int font_size)
{
    char text[CUSTOM_LAYOUT_TEXT_SIZE + 32];
    if (element->type == CUSTOM_VALUE)
    {
        const char *separator = element->text[0] ? "  " : "";
        if (sensor && element->channel == SENSOR_CATEGORY_FREQ)
        {
            char frequency[24];
            format_frequency_mhz(frequency, sizeof(frequency), sensor->value);
            snprintf(text, sizeof(text), "%s%s%s", element->text, separator, frequency);
        }
        else if (sensor)
        {
            const int temperature = strcmp(sensor->unit, "°C") == 0;
            snprintf(text, sizeof(text), "%s%s%.*f%s%s", element->text, separator,
                     sensor->use_decimal ? 1 : 0, sensor->value,
                     temperature ? "" : " ", temperature ? "°" : sensor->unit);
        }
        else
            snprintf(text, sizeof(text), "%s%s—", element->text, separator);
    }
    else if (element->type == CUSTOM_CLOCK || element->type == CUSTOM_DATE)
    {
        const int show_date = element->type == CUSTOM_DATE;
        snprintf(text, sizeof(text), "%s", show_date ? "2026-01-15" : "12:34");
        if (!config->preview_render)
        {
            time_t now = time(NULL);
            struct tm local;
            if (!localtime_r(&now, &local) ||
                !strftime(text, sizeof(text), show_date ? "%Y-%m-%d" : "%H:%M", &local))
                snprintf(text, sizeof(text), "—");
        }
    }
    else
        snprintf(text, sizeof(text), "%s", element->text);

    const double size = font_size ? font_size * scale : 64.0;
    cairo_set_font_size(cr, size);
    cairo_text_extents_t ink;
    cairo_text_extents(cr, text, &ink);
    if (ink.width <= 0 || ink.height <= 0)
        return;
    const double fit = fmin(width * 0.96 / ink.width, height * 0.92 / ink.height);
    if (!font_size || fit < 1.0)
    {
        cairo_set_font_size(cr, size * fit);
        cairo_text_extents(cr, text, &ink);
    }
    CustomTextAlignment align = element->align;
    if (align == CUSTOM_TEXT_ALIGN_AUTO)
        align = element->type == CUSTOM_CLOCK || !element->text[0]
                    ? CUSTOM_TEXT_ALIGN_CENTER : CUSTOM_TEXT_ALIGN_LEFT;
    render_text_line(cr, text, &ink, 0.0, (height - ink.height) / 2.0 - ink.y_bearing,
                     width, align);
}

void paint_widget_frame(cairo_t *cr, const CustomElement *element, const LayoutBox *box,
                        double scale)
{
    if (element->fill_opacity > 0.0)
    {
        set_cairo_color_alpha(cr, &element->color, element->fill_opacity);
        cairo_rectangle(cr, box->x, box->y, box->width, box->height);
        cairo_fill(cr);
        return;
    }

    const double line = fmin(1.5 * scale, fmin(box->width, box->height) / 4.0);
    set_cairo_color(cr, &element->color);
    cairo_set_line_width(cr, line);
    cairo_rectangle(cr, box->x + line / 2.0, box->y + line / 2.0,
                    box->width - line, box->height - line);
    cairo_stroke(cr);
}

void render_divider(cairo_t *cr, const Config *config, const LayoutBox *box, const Color *color)
{
    if (box->width <= 0.0 || box->height <= 0.0)
        return;

    log_layout_box(cr, config, "divider", box->x, box->y, box->width, box->height);
    const double x = box->x + box->width / 2.0;
    cairo_save(cr);
    cairo_set_line_width(cr, box->width);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    set_cairo_color_alpha(cr, color, 0.62);
    cairo_move_to(cr, x, box->y);
    cairo_line_to(cr, x, box->y + box->height);
    cairo_stroke(cr);
    cairo_restore(cr);
}

Color widget_default_color(const Config *config, const CustomElement *element,
                           const sensor_entry_t *sensor, int circle_rings)
{
    if (circle_rings && element->type == CUSTOM_TEXT)
        return config->font_color_label;
    if (circle_rings && element->type == CUSTOM_RING && element->channel == SENSOR_CATEGORY_TEMP &&
        is_legacy_sensor_slot(element->source))
        return get_slot_bar_color(config, element->source, sensor ? sensor->value : -INFINITY);

    Color color = element->color;
    if (sensor)
        for (int i = 0; i < element->threshold_count && sensor->value >= (float)element->thresholds[i].value; i++)
            color = element->thresholds[i].color;
    return color;
}

int paint_widget_layout(cairo_t *cr, const Config *config,
                        const monitor_sensor_data_t *data,
                        const ScalingParams *params,
                        const CustomLayout *layout, int index, const char *font_override)
{
    const CustomScreen *screen = &layout->screens[index];
    LayoutBox boxes[CUSTOM_LAYOUT_MAX_ELEMENTS];
    if (!layout_arrange_screen(config, params, screen, boxes))
        return 0;
    if (layout->screen_count > 1)
        log_message(LOG_INFO, "Layout screen: mode=%s output=%s screen=%d/%d",
                    config->display_mode, config->preview_render ? "preview" : "lcd",
                    index + 1, layout->screen_count);
    cairo_save(cr);
    if (params->is_circular)
    {
        cairo_arc(cr, params->circle_center_x, params->circle_center_y,
                  params->circle_radius, 0, 2.0 * DISPLAY_M_PI);
        cairo_clip(cr);
    }

    const int circle_rings = strcmp(config->display_mode, "circle-rings") == 0;
    WidgetReadings readings = {0};
    for (int i = 0; i < screen->count; i++)
    {
        const CustomElement *element = &screen->elements[i];
        LayoutBox box = boxes[i];
        if (screen->arrangement == CUSTOM_COLUMNS && element->column < 0)
        {
            render_divider(cr, config, &box, &element->color);
            continue;
        }
        const sensor_entry_t *sensor = get_widget_reading(config, data, element, &readings);
        const WidgetTuning *tuning = circle_rings ? get_widget_tuning(config, element) : NULL;
        const Color color = tuning && element->type == CUSTOM_RING && tuning->color.is_set
                                ? tuning->color : widget_default_color(config, element, sensor, circle_rings);
        const double scale = params->scale_uniform;
        if (tuning)
        {
            box.x += tuning->x * scale;
            box.y += tuning->y * scale;
            if (element->type == CUSTOM_RING && tuning->width)
            {
                const double diameter = tuning->width * scale;
                box.x += (box.width - diameter) / 2;
                box.y += (box.height - diameter) / 2;
                box.width = box.height = diameter;
            }
        }
        const double width = box.width, height = box.height;
        if (width <= 0.0 || height <= 0.0)
            continue;
        cairo_save(cr);
        cairo_translate(cr, box.x, box.y);
        if (element->rotation)
        {
            cairo_translate(cr, width / 2.0, height / 2.0);
            cairo_rotate(cr, element->rotation * DISPLAY_M_PI / 180.0);
            cairo_translate(cr, -width / 2.0, -height / 2.0);
        }
        log_layout_box(cr, config, element_log_name(element->type), 0, 0, width, height);
        cairo_rectangle(cr, 0, 0, width, height);
        cairo_clip(cr);
        if (element_uses_font(element->type))
        {
            set_cairo_color(cr, &color);
            const char *face = font_override && *font_override ? font_override : element->font_face;
            if (tuning && tuning->font_face[0])
                face = tuning->font_face;
            cairo_select_font_face(cr, face, CAIRO_FONT_SLANT_NORMAL,
                                   element->bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
            const int size = tuning && tuning->font_size ? tuning->font_size : element->font_size;
            if (circle_rings && element->type == CUSTOM_VALUE && sensor && strcmp(sensor->unit, "°C") == 0)
            {
                char number[32];
                snprintf(number, sizeof(number), "%.*f", sensor->use_decimal ? 1 : 0, sensor->value);
                render_centered_temperature(cr, number, width / 2.0, height / 2.0, size * scale,
                                            width * 0.96, height * 0.92, &color, params,
                                            TEMPERATURE_FIT_INK_HEIGHT);
            }
            else
                paint_element_text(cr, config, element, sensor, scale, width, height, size);
        }
        else if (element->type == CUSTOM_FRAME)
        {
            const LayoutBox local = {0, 0, width, height};
            paint_widget_frame(cr, element, &local, params->scale_uniform);
        }
        else if (element->type == CUSTOM_ICON)
        {
            set_cairo_color(cr, &color);
            paint_widget_icon(cr, element->icon, width, height);
        }
        else if (element->type == CUSTOM_IMAGE)
            paint_widget_image(cr, config, element->image, width, height);
        else if (element->type == CUSTOM_CHART)
        {
            set_cairo_color(cr, &color);
            paint_widget_chart(cr, config, index, i, sensor, width, height);
        }
        else
        {
            const double progress = sensor ? widget_progress(element, sensor->value) : 0;
            if (element->type == CUSTOM_BAR)
                draw_segment_bar(cr, 0, 0, width, height, element->segments,
                                 progress, &color, NULL, -1);
            else
                paint_widget_ring(cr, element, &color, progress, width, height, scale,
                                  tuning, &config->layout_bar_color_border, circle_rings ? 0.32 : 0.22);
        }
        cairo_restore(cr);
    }
    cairo_restore(cr);
    return cairo_status(cr) == CAIRO_STATUS_SUCCESS;
}

/**
 * @brief Convert color component into a 0.0-1.0 range.
 */
double cairo_color_convert(uint8_t color_component)
{
    return color_component / 255.0;
}

/**
 * @brief Set cairo source color from Color structure.
 */
void set_cairo_color(cairo_t *cr, const Color *color)
{
    cairo_set_source_rgb(cr, cairo_color_convert(color->r),
                         cairo_color_convert(color->g),
                         cairo_color_convert(color->b));
}

/**
 * @brief Set cairo source color from Color structure with alpha.
 */
void set_cairo_color_alpha(cairo_t *cr, const Color *color, double alpha)
{
    cairo_set_source_rgba(cr, cairo_color_convert(color->r),
                          cairo_color_convert(color->g),
                          cairo_color_convert(color->b), alpha);
}

/**
 * @brief Create cairo surface and context for display rendering.
 * @details Creates ARGB32 surface with dimensions from config.
 */
cairo_t *create_cairo_context(const struct Config *config,
                              cairo_surface_t **surface)
{
    *surface = cairo_image_surface_create(
        CAIRO_FORMAT_ARGB32, config->display_width, config->display_height);
    if (!*surface || cairo_surface_status(*surface) != CAIRO_STATUS_SUCCESS)
    {
        log_message(LOG_ERROR, "Failed to create cairo surface");
        if (*surface)
            cairo_surface_destroy(*surface);
        *surface = NULL;
        return NULL;
    }

    cairo_t *cr = cairo_create(*surface);
    if (!cr || cairo_status(cr) != CAIRO_STATUS_SUCCESS)
    {
        log_message(LOG_ERROR, "Failed to create cairo context");
        if (cr)
            cairo_destroy(cr);
        cairo_surface_destroy(*surface);
        *surface = NULL;
        return NULL;
    }

    return cr;
}

/**
 * @brief Rotate the complete rendered image into the physical LCD canvas.
 * @details Fit the rotated bounds inside the canvas so no content is cut off.
 * The configured background color fills corners outside the rotated image.
 */
static cairo_status_t write_oriented_surface_png(
    cairo_surface_t *source, const Config *config, int width, int height,
    const char *path, const monitor_sensor_data_t *ring_data,
    const ScalingParams *ring_params, const char *const ring_slots[2])
{
    if (!source || !config || !path)
        return CAIRO_STATUS_NULL_POINTER;
    if (width <= 0 || height <= 0 ||
        cairo_surface_get_type(source) != CAIRO_SURFACE_TYPE_IMAGE)
        return CAIRO_STATUS_INVALID_SIZE;

    const int source_width = cairo_image_surface_get_width(source);
    const int source_height = cairo_image_surface_get_height(source);
    if (source_width <= 0 || source_height <= 0)
        return CAIRO_STATUS_INVALID_SIZE;

    if (config->display_rotation == 0 &&
        source_width == width && source_height == height)
        return cairo_surface_write_to_png(source, path);

    cairo_surface_t *target =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_status_t status = cairo_surface_status(target);
    if (status != CAIRO_STATUS_SUCCESS)
    {
        cairo_surface_destroy(target);
        return status;
    }

    cairo_t *cr = cairo_create(target);
    status = cairo_status(cr);
    if (status == CAIRO_STATUS_SUCCESS)
    {
        set_cairo_color(cr, &config->display_background_color);
        cairo_paint(cr);

        const double radians = config->display_rotation * DISPLAY_M_PI / 180.0;
        double cosine = cos(radians);
        double sine = sin(radians);
        if (fabs(cosine) < 1e-12)
            cosine = 0.0;
        if (fabs(sine) < 1e-12)
            sine = 0.0;
        const double bounds_width =
            fabs(source_width * cosine) + fabs(source_height * sine);
        const double bounds_height =
            fabs(source_width * sine) + fabs(source_height * cosine);
        const double scale = fmin((double)width / bounds_width,
                                  (double)height / bounds_height);

        cairo_translate(cr, width / 2.0, height / 2.0);
        cairo_rotate(cr, radians);
        cairo_scale(cr, scale, scale);
        cairo_set_source_surface(cr, source,
                                 -source_width / 2.0, -source_height / 2.0);
        cairo_pattern_set_filter(cairo_get_source(cr),
                                 config->display_rotation % 90 == 0
                                     ? CAIRO_FILTER_NEAREST
                                     : CAIRO_FILTER_BILINEAR);
        cairo_paint(cr);
        if (ring_slots && !ring_params->is_circular)
        {
            /* The ring uses physical display coordinates after content rotation. */
            cairo_identity_matrix(cr);
            draw_split_sensor_ring(cr, config, ring_data, ring_params,
                                   ring_slots[0], ring_slots[1]);
        }
        status = cairo_status(cr);
    }
    cairo_destroy(cr);
    if (status == CAIRO_STATUS_SUCCESS)
        status = cairo_surface_write_to_png(target, path);
    cairo_surface_destroy(target);
    return status;
}

cairo_status_t write_display_png(cairo_surface_t *surface,
                                 const struct Config *config,
                                 const char *path)
{
    if (!surface || !config || !path)
        return CAIRO_STATUS_NULL_POINTER;
    return write_oriented_surface_png(surface, config,
                                      config->display_width,
                                      config->display_height, path,
                                      NULL, NULL, NULL);
}

int render_rotated_image_to_png(const char *source_path,
                                const struct Config *config,
                                int width, int height, const char *output_path)
{
    if (!source_path || !config || !output_path || width <= 0 || height <= 0)
        return 0;

    /* Animated source formats use their first frame for the shutdown image. */
    cairo_surface_t *source = image_file_load_surface(source_path, 0);
    if (!source)
        return 0;
    const cairo_status_t status = write_oriented_surface_png(
        source, config, width, height, output_path,
        NULL, NULL, NULL);
    cairo_surface_destroy(source);
    return status == CAIRO_STATUS_SUCCESS;
}
