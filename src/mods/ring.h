/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_RING_H
#define COOLERDASH_RING_H

#include "display.h"

void paint_widget_ring(cairo_t *cr, const CustomElement *element, const Color *color, double progress,
                       double width, double height, double scale,
                       const WidgetTuning *tuning, const Color *border_color, double track_opacity);

/** Draw two threshold-colored ring halves for a layout sensor pair. */
void draw_split_sensor_ring(cairo_t *cr, const struct Config *config,
                            const monitor_sensor_data_t *data,
                            const ScalingParams *params,
                            const char *left_slot, const char *right_slot);

#endif
