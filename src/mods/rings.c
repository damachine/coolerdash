/* SPDX-License-Identifier: MIT */
#include <pthread.h>
#include <jansson.h>
#include <stdio.h>

#include "readings.h"
#include "rings.h"
#include "render.h"

static CustomLayout circle_rings_layout;
static pthread_once_t circle_rings_once = PTHREAD_ONCE_INIT;

static void load_circle_rings_preset(void)
{
    load_layout_preset("circle-rings", &circle_rings_layout);
}

static int preview_ring_screen(const Config *config)
{
    return config->preview_screen < circle_rings_layout.screen_count ? config->preview_screen : 0;
}

json_t *circle_ring_preview_colors(const Config *config, const monitor_sensor_data_t *data)
{
    const CustomScreen *screen = &circle_rings_layout.screens[preview_ring_screen(config)];
    json_t *colors = json_object();
    if (!colors)
        return NULL;

    WidgetReadings readings = {0};
    for (int i = 0; i < screen->count; i++)
    {
        const CustomElement *element = &screen->elements[i];
        if (element->type != CUSTOM_RING || !element->tuning_key[0])
            continue;
        const sensor_entry_t *sensor = get_widget_reading(config, data, element, &readings);
        const Color color = widget_default_color(config, element, sensor, 1);
        char hex[8];
        snprintf(hex, sizeof(hex), "#%02x%02x%02x", (unsigned)color.r, (unsigned)color.g, (unsigned)color.b);
        if (json_object_set_new(colors, element->tuning_key, json_string(hex)) != 0)
        {
            json_decref(colors);
            return NULL;
        }
    }
    return colors;
}

int paint_circle_rings_overlay(cairo_t *cr, const Config *config,
                               const monitor_sensor_data_t *data,
                               const ScalingParams *params)
{
    pthread_once(&circle_rings_once, load_circle_rings_preset);
    if (!circle_rings_layout.screen_count)
        return 0;

    const int index = config->preview_render ? preview_ring_screen(config)
                                             : layout_screen_index(config, circle_rings_layout.screen_count);
    return paint_widget_layout(cr, config, data, params, &circle_rings_layout, index,
                               config->rings_font_face);
}
