/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_ELEMENTS_H
#define COOLERDASH_ELEMENTS_H

#include <stdint.h>

#include "../device/images.h"
#include "../srv/cc_sensor.h"

#define CONFIG_MAX_FONT_NAME_LEN 256
#define CONFIG_MAX_SENSOR_SLOT_LEN 256

/** @brief RGB color; is_set=0 uses default, is_set=1 uses custom value. */
typedef struct
{
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t is_set; // 0 = use default, 1 = user-defined (allows all RGB values)
} Color;

#define CUSTOM_LAYOUT_MAX_ELEMENTS 24
#define CUSTOM_LAYOUT_MAX_SCREENS 5
#define CUSTOM_MAX_THRESHOLDS 3
#define CUSTOM_SCREEN_DEFAULT_DURATION 6
#define CUSTOM_LAYOUT_NAME_SIZE 65
#define CUSTOM_LAYOUT_TEXT_SIZE 97
#define CUSTOM_LAYOUT_GRID 1000
#define TUNING_KEY_SIZE 32

typedef enum
{
    CUSTOM_VALUE,
    CUSTOM_TEXT,
    CUSTOM_CLOCK,
    CUSTOM_BAR,
    CUSTOM_RING,
    CUSTOM_FRAME,
    CUSTOM_DATE,
    CUSTOM_IMAGE,
    CUSTOM_ICON,
    CUSTOM_CHART
} CustomElementType;

typedef enum
{
    CUSTOM_ICON_CHIP,
    CUSTOM_ICON_FAN,
    CUSTOM_ICON_DROPLET,
    CUSTOM_ICON_POWER
} CustomIcon;

int element_uses_font(CustomElementType type);
const char *element_log_name(CustomElementType type);
const char *layout_font_family(const char *font);

typedef enum
{
    CUSTOM_SOURCE_SENSOR,
    CUSTOM_SOURCE_CPU_LOAD,
    CUSTOM_SOURCE_GPU_LOAD,
    CUSTOM_SOURCE_CPU_POWER,
    CUSTOM_SOURCE_GPU_POWER,
    CUSTOM_SOURCE_POWER,
    CUSTOM_SOURCE_RAM_USED,
    CUSTOM_SOURCE_RAM_LOAD,
    CUSTOM_SOURCE_LIQUID_PUMP_DUTY,
    CUSTOM_SOURCE_LIQUID_PUMP_RPM
} CustomSource;

CustomSource get_custom_source(const char *source);
int layout_source_is_valid(const char *source);

typedef enum
{
    CUSTOM_TEXT_ALIGN_AUTO,
    CUSTOM_TEXT_ALIGN_LEFT,
    CUSTOM_TEXT_ALIGN_CENTER,
    CUSTOM_TEXT_ALIGN_RIGHT
} CustomTextAlignment;

typedef struct
{
    double value;
    Color color;
} ColorThreshold;

typedef struct
{
    CustomElementType type;
    int x, y, width, height;
    int rotation;
    int column, grow;
    int font_size, bold, segments;
    CustomTextAlignment align;
    CustomIcon icon;
    sensor_category_t channel;
    int ring_thickness, ring_start, ring_sweep;
    double minimum, maximum;
    double line_width;
    double fill_opacity;
    double image_opacity;
    Color color;
    int threshold_count;
    ColorThreshold thresholds[CUSTOM_MAX_THRESHOLDS];
    char font_face[CONFIG_MAX_FONT_NAME_LEN];
    char text[CUSTOM_LAYOUT_TEXT_SIZE];
    char source[CONFIG_MAX_SENSOR_SLOT_LEN];
    char image[IMAGE_NONCE_SIZE];
    char tuning_key[TUNING_KEY_SIZE];
} CustomElement;

typedef struct
{
    char key[TUNING_KEY_SIZE];
    char font_face[CONFIG_MAX_FONT_NAME_LEN];
    char source[CONFIG_MAX_SENSOR_SLOT_LEN];
    Color color;
    int x, y, width, height, font_size, thickness, segments;
    double border;
    double gap; /* -1 keeps the automatic segment gap. */
} WidgetTuning;

typedef enum
{
    CUSTOM_FREE,
    CUSTOM_COLUMNS,
    CUSTOM_SQUARE
} CustomArrangement;

typedef struct
{
    int count;
    int duration;
    CustomArrangement arrangement;
    CustomElement elements[CUSTOM_LAYOUT_MAX_ELEMENTS];
} CustomScreen;

typedef struct
{
    int screen_count;
    int needs_sensors;
    int has_charts;
    CustomScreen screens[CUSTOM_LAYOUT_MAX_SCREENS];
} CustomLayout;

struct json_t;
int load_custom_layout(struct json_t *item, CustomLayout *layout, Color *background);
int load_layout_preset(const char *name, CustomLayout *layout);
extern const char layout_presets_json[];
int load_active_custom_layout(struct json_t *root, CustomLayout *layout, Color *background);

#endif
