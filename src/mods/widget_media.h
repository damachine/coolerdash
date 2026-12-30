/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_WIDGET_MEDIA_H
#define COOLERDASH_WIDGET_MEDIA_H

#include "display.h"

void reset_widget_media(void);
void sample_widget_charts(const Config *config, const monitor_sensor_data_t *data);
void paint_widget_chart(cairo_t *cr, const Config *config, int screen, int widget,
                        const sensor_entry_t *sensor, double width, double height);
void paint_widget_icon(cairo_t *cr, CustomIcon icon, double width, double height);
void paint_widget_image(cairo_t *cr, const Config *config, const CustomElement *element,
                        double width, double height);

#endif
