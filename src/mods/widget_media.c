/* SPDX-License-Identifier: MIT */
#include <glib.h>
#include <math.h>
#include <string.h>

#include "background.h"
#include "readings.h"
#include "widget_media.h"

#define CHART_SAMPLES 60
#define WIDGET_IMAGE_SIZE 512

/* The render thread owns this state. Editor previews use local image surfaces
   and synthetic chart readings, so they can run concurrently. */
static struct
{
    float values[CUSTOM_LAYOUT_MAX_SCREENS][CUSTOM_LAYOUT_MAX_ELEMENTS][CHART_SAMPLES];
    unsigned next, count;
    gint64 sampled_at;
} charts;

static struct
{
    char id[IMAGE_NONCE_SIZE];
    cairo_surface_t *surface;
} images[CUSTOM_LAYOUT_MAX_ELEMENTS];
static unsigned next_image;

void reset_widget_media(void)
{
    for (size_t i = 0; i < G_N_ELEMENTS(images); i++)
        if (images[i].surface)
            cairo_surface_destroy(images[i].surface);
    memset(images, 0, sizeof(images));
    next_image = 0;
    charts.count = charts.next = 0;
    charts.sampled_at = 0;
}

void sample_widget_charts(const Config *config, const monitor_sensor_data_t *data)
{
    const CustomLayout *layout = &config->custom_layout;
    if (config->preview_render || !layout->has_charts)
        return;

    const gint64 now = g_get_monotonic_time();
    if (charts.count && now - charts.sampled_at < G_USEC_PER_SEC)
        return;

    WidgetReadings readings = {0};
    for (int i = 0; i < layout->screen_count; i++)
    {
        const CustomScreen *screen = &layout->screens[i];
        for (int j = 0; j < screen->count; j++)
        {
            const CustomElement *element = &screen->elements[j];
            if (element->type != CUSTOM_CHART)
                continue;
            const sensor_entry_t *sensor = get_widget_reading(config, data, element, &readings);
            charts.values[i][j][charts.next] = sensor ? sensor->value : NAN;
        }
    }
    charts.next = (charts.next + 1) % CHART_SAMPLES;
    if (charts.count < CHART_SAMPLES)
        charts.count++;
    charts.sampled_at = now;
}

void paint_widget_chart(cairo_t *cr, const Config *config, int screen, int widget,
                        const sensor_entry_t *sensor, double width, double height)
{
    const CustomElement *element = &config->custom_layout.screens[screen].elements[widget];
    const unsigned count = config->preview_render ? CHART_SAMPLES : charts.count;
    const unsigned start = config->preview_render ? 0 : (charts.next + CHART_SAMPLES - count) % CHART_SAMPLES;
    const double line = fmin(element->line_width, fmin(width, height) / 4.0);
    int connected = 0;
    cairo_set_line_width(cr, line);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    for (unsigned i = 0; i < count; i++)
    {
        double progress;
        if (config->preview_render)
        {
            if (!sensor)
                break;
            progress = widget_progress(element, sensor->value);
            progress = fmin(1.0, fmax(0.0, progress + 0.16 * sin(i * 0.26) + 0.06 * cos(i * 0.72)));
        }
        else
        {
            const float value = charts.values[screen][widget][(start + i) % CHART_SAMPLES];
            if (!isfinite(value))
            {
                connected = 0;
                continue;
            }
            progress = widget_progress(element, value);
        }

        const double x = line + (width - 2 * line) * (CHART_SAMPLES - count + i) / (CHART_SAMPLES - 1);
        const double y = line + (height - 2 * line) * (1.0 - progress);
        if (!connected)
        {
            cairo_move_to(cr, x, y);
            cairo_line_to(cr, x, y);
        }
        else
            cairo_line_to(cr, x, y);
        connected = 1;
    }
    cairo_stroke(cr);
}

void paint_widget_icon(cairo_t *cr, CustomIcon icon, double width, double height)
{
    const double size = fmin(width, height);
    cairo_translate(cr, (width - size) / 2.0, (height - size) / 2.0);
    cairo_scale(cr, size / 24.0, size / 24.0);
    cairo_set_line_width(cr, 1.6);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    switch (icon)
    {
        case CUSTOM_ICON_CHIP:
            cairo_rectangle(cr, 5, 5, 14, 14);
            cairo_rectangle(cr, 9, 9, 6, 6);
            for (int pin = 8; pin <= 16; pin += 4)
            {
                cairo_move_to(cr, pin, 2);
                cairo_line_to(cr, pin, 5);
                cairo_move_to(cr, pin, 19);
                cairo_line_to(cr, pin, 22);
                cairo_move_to(cr, 2, pin);
                cairo_line_to(cr, 5, pin);
                cairo_move_to(cr, 19, pin);
                cairo_line_to(cr, 22, pin);
            }
            break;
        case CUSTOM_ICON_FAN:
            cairo_translate(cr, 12, 12);
            cairo_arc(cr, 0, 0, 2.4, 0, 2 * DISPLAY_M_PI);
            for (int blade = 0; blade < 3; blade++)
            {
                cairo_move_to(cr, 0, -2.4);
                cairo_curve_to(cr, -5, -12, 7, -13, 5, -6);
                cairo_curve_to(cr, 4.5, -4, 3, -2, 2, -1.3);
                cairo_rotate(cr, 2 * DISPLAY_M_PI / 3);
            }
            break;
        case CUSTOM_ICON_DROPLET:
            cairo_move_to(cr, 12, 2);
            cairo_curve_to(cr, 9, 7, 5, 10, 5, 15);
            cairo_curve_to(cr, 5, 24, 19, 24, 19, 15);
            cairo_curve_to(cr, 19, 10, 15, 7, 12, 2);
            cairo_close_path(cr);
            break;
        case CUSTOM_ICON_POWER:
            cairo_move_to(cr, 12, 2);
            cairo_line_to(cr, 12, 11);
            cairo_new_sub_path(cr);
            cairo_arc(cr, 12, 13, 8.5, -DISPLAY_M_PI / 3, 4 * DISPLAY_M_PI / 3);
            break;
    }
    cairo_stroke(cr);
}

static cairo_surface_t *load_widget_image(const char *id, int preview)
{
    if (!preview)
        for (size_t i = 0; i < G_N_ELEMENTS(images); i++)
            if (strcmp(images[i].id, id) == 0)
                return images[i].surface ? cairo_surface_reference(images[i].surface) : NULL;

    char path[CONFIG_MAX_PATH_LEN];
    widget_image_path(id, path, sizeof(path));
    cairo_surface_t *surface = image_file_load_scaled_surface(path, WIDGET_IMAGE_SIZE);
    if (!preview)
    {
        if (images[next_image].surface)
            cairo_surface_destroy(images[next_image].surface);
        memcpy(images[next_image].id, id, IMAGE_NONCE_SIZE);
        images[next_image].surface = surface ? cairo_surface_reference(surface) : NULL;
        next_image = (next_image + 1) % G_N_ELEMENTS(images);
    }
    return surface;
}

void paint_widget_image(cairo_t *cr, const Config *config, const CustomElement *element,
                        double width, double height)
{
    if (!element->image[0] || element->image_opacity == 0.0)
        return;
    cairo_surface_t *surface = load_widget_image(element->image, config->preview_render);
    if (!surface)
        return;
    const int image_width = cairo_image_surface_get_width(surface);
    const int image_height = cairo_image_surface_get_height(surface);
    const double scale = fmin(width / image_width, height / image_height);
    cairo_translate(cr, (width - image_width * scale) / 2, (height - image_height * scale) / 2);
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_paint_with_alpha(cr, element->image_opacity);
    cairo_surface_destroy(surface);
}
