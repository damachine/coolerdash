/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_RENDER_H
#define COOLERDASH_RENDER_H

#include "layout.h"

typedef int (*OverlayPainter)(cairo_t *, const Config *, const monitor_sensor_data_t *,
                              const ScalingParams *);

int render_frame(const Config *config, const monitor_sensor_data_t *data,
                 const ScalingParams *params, OverlayPainter paint,
                 const char *const ring_slots[2]);

int paint_widget_layout(cairo_t *cr, const Config *config,
                        const monitor_sensor_data_t *data,
                        const ScalingParams *params,
                        const CustomLayout *layout, int index, const char *font_override);
Color widget_default_color(const Config *config, const CustomElement *element,
                           const sensor_entry_t *sensor, int circle_rings);
void paint_widget_frame(cairo_t *cr, const CustomElement *element, const LayoutBox *box,
                        double scale);
void render_divider(cairo_t *cr, const Config *config, const LayoutBox *box, const Color *color);
#endif
