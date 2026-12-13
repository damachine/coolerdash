/* SPDX-License-Identifier: MIT */

#include <string.h>

#include "../srv/cc_conf.h"
#include "config_internal.h"

#define CONFIG_LAYOUT_U16_UNSET UINT16_MAX
#define CONFIG_LAYOUT_U8_UNSET UINT8_MAX

/**
 * @brief Set layout default values.
 */
static void set_layout_defaults(Config *config)
{
    if (config->layout_bar_width == CONFIG_LAYOUT_U8_UNSET)
        config->layout_bar_width = 98;
    if (config->layout_label_margin_left == CONFIG_LAYOUT_U8_UNSET)
        config->layout_label_margin_left = 1;
    if (config->layout_label_margin_bar == CONFIG_LAYOUT_U8_UNSET)
        config->layout_label_margin_bar = 1;
    if (config->layout_bar_height == CONFIG_LAYOUT_U16_UNSET)
        config->layout_bar_height = 20;
    if (config->layout_bar_gap == CONFIG_LAYOUT_U16_UNSET)
        config->layout_bar_gap = 10.0f;
    // bar_border: -1 = use default (0.6), 0 = explicitly disabled, >0 = custom value
    if (config->layout_bar_border < 0.0f)
        config->layout_bar_border = 0.6f;
    if (config->layout_bar_opacity < 0.0f || config->layout_bar_opacity > 1.0f)
        config->layout_bar_opacity = 1.0f;
    if (config->layout_ring_width < 0.0f || config->layout_ring_width > 30.0f)
        config->layout_ring_width = 0.0f;
    if (config->layout_ring_opacity < 0.0f ||
        config->layout_ring_opacity > 1.0f)
        config->layout_ring_opacity = 1.0f;
    if (config->layout_bar_border_enabled < 0)
        config->layout_bar_border_enabled = strcmp(config->display_mode, "dual") != 0;

    // Individual bar heights default to inherit-from-global when unspecified.
    if (config->layout_bar_height_1 == CONFIG_LAYOUT_U16_UNSET)
        config->layout_bar_height_1 = 0;
    if (config->layout_bar_height_2 == CONFIG_LAYOUT_U16_UNSET)
        config->layout_bar_height_2 = 0;
    if (config->layout_bar_height_3 == CONFIG_LAYOUT_U16_UNSET)
        config->layout_bar_height_3 = 0;
}

/**
 * @brief Set display positioning default values.
 */
static void set_display_positioning_defaults(Config *config)
{
    // 0 = automatic positioning (default behavior)
    // Note: All offset values default to 0, which means automatic positioning

    if (config->display_degree_spacing < 0)
        config->display_degree_spacing = 12;
}

/**
 * @brief Set font default values with dynamic scaling.
 */
static void set_font_defaults(Config *config)
{
    if (config->font_face[0] == '\0')
        SAFE_STRCPY(config->font_face, "Roboto Black");
    if (config->tty_font_face[0] == '\0')
        SAFE_STRCPY(config->tty_font_face, "Roboto Black");

    if (config->font_size_temp == 0.0f)
        log_message(LOG_INFO,
                    "Font size (temp): automatic renderer sizing enabled");

    if (config->font_size_labels == 0.0f)
        log_message(LOG_INFO,
                    "Font size (labels): automatic renderer sizing enabled");

    if (config->font_size_duty == 0.0f)
        log_message(LOG_INFO,
                    "Font size (duty): automatic renderer sizing enabled");

    if (config->font_size_watts == 0.0f)
        log_message(LOG_INFO,
                    "Font size (watts): automatic renderer sizing enabled");

    set_display_positioning_defaults(config);
}

/**
 * @brief Check if color is unset.
 * @details Uses is_set flag - all RGB values (0,0,0 to 255,255,255) are valid.
 */
static inline int is_color_unset(const Color *color)
{
    return (color->is_set == 0);
}

/**
 * @brief Color default configuration entry.
 */
typedef struct
{
    Color *color_ptr;
    uint8_t r, g, b;
} ColorDefault;

/**
 * @brief Set color default values.
 */
static void set_color_defaults(Config *config)
{
    /* Global color defaults */
    const uint8_t bar_background = strcmp(config->display_mode, "dual") == 0 ||
                                   strcmp(config->display_mode, "terminal") == 0 ? 80 : 52;
    ColorDefault color_defaults[] = {
        {&config->display_background_color, 0, 0, 0},
        {&config->layout_bar_color_background, bar_background, bar_background, bar_background},
        {&config->layout_bar_color_border, 192, 192, 192},
        {&config->font_color_temp, 255, 255, 255},
        {&config->font_color_label, 200, 200, 200}};

    const size_t color_count = sizeof(color_defaults) / sizeof(color_defaults[0]);
    for (size_t i = 0; i < color_count; i++)
    {
        if (is_color_unset(color_defaults[i].color_ptr))
        {
            color_defaults[i].color_ptr->r = color_defaults[i].r;
            color_defaults[i].color_ptr->g = color_defaults[i].g;
            color_defaults[i].color_ptr->b = color_defaults[i].b;
        }
    }

}

/**
 * @brief Read color from JSON object.
 */
int config_read_color(json_t *color_obj, Color *color)
{
    if (!color_obj || !json_is_object(color_obj))
        return 0;

    json_t *r = json_object_get(color_obj, "r");
    json_t *g = json_object_get(color_obj, "g");
    json_t *b = json_object_get(color_obj, "b");

    if (!r || !g || !b || !json_is_integer(r) || !json_is_integer(g) || !json_is_integer(b))
        return 0;

    json_int_t r_val = json_integer_value(r);
    json_int_t g_val = json_integer_value(g);
    json_int_t b_val = json_integer_value(b);

    if (r_val < 0 || r_val > 255 || g_val < 0 || g_val > 255 || b_val < 0 || b_val > 255)
        return 0;

    color->r = (uint8_t)r_val;
    color->g = (uint8_t)g_val;
    color->b = (uint8_t)b_val;
    color->is_set = 1; // Mark as user-defined

    return 1;
}

static int tuning_integer(json_t *object, const char *key, int min, int max)
{
    const json_int_t value = json_integer_value(json_object_get(object, key));
    return value >= min && value <= max ? (int)value : 0;
}

static void load_widget_tuning(json_t *layout, Config *config)
{
    const char *key;
    json_t *object;
    json_object_foreach(json_object_get(layout, "element_tuning"), key, object)
    {
        if (!key[0] || strlen(key) >= TUNING_KEY_SIZE || !json_is_object(object))
            continue;
        if ((size_t)config->widget_tuning_count >= sizeof(config->widget_tuning) / sizeof(*config->widget_tuning))
            break;
        WidgetTuning *tuning = &config->widget_tuning[config->widget_tuning_count++];
        SAFE_STRCPY(tuning->key, key);
        const char *font = config_json_string(object, "font", sizeof(tuning->font_face));
        if (font && font[strspn(font, " ")])
            SAFE_STRCPY(tuning->font_face, layout_font_family(font));
        if (strncmp(key, "tty-", 4) == 0)
        {
            const char *source = config_json_string(object, "source", sizeof(tuning->source));
            if (layout_source_is_valid(source))
                SAFE_STRCPY(tuning->source, source);
        }
        config_read_color(json_object_get(object, "color"), &tuning->color);
        tuning->x = tuning_integer(object, "x", -120, 120);
        tuning->y = tuning_integer(object, "y", -120, 120);
        tuning->width = tuning_integer(object, "width", 0, 240);
        tuning->height = tuning_integer(object, "height", 0, 120);
        tuning->font_size = tuning_integer(object, "size", 0, 120);
        tuning->thickness = tuning_integer(object, "thickness", 0, 120);
        tuning->segments = tuning_integer(object, "segments", 0, 80);
        const double border = json_number_value(json_object_get(object, "border"));
        if (border > 0 && border <= 10)
            tuning->border = border;
        const json_t *gap = json_object_get(object, "gap");
        const json_int_t percent = json_integer_value(gap);
        tuning->gap = json_is_integer(gap) && percent >= 0 && percent <= 90 ? percent / 100.0 : -1;
    }
}

const WidgetTuning *get_widget_tuning(const Config *config, const CustomElement *element)
{
    static const WidgetTuning automatic = {.gap = -1};
    for (int i = 0; i < config->widget_tuning_count; i++)
        if (strcmp(config->widget_tuning[i].key, element->tuning_key) == 0)
            return &config->widget_tuning[i];
    return &automatic;
}

/**
 * @brief Load layout settings from JSON.
 */
static void load_layout_from_json(json_t *root, Config *config)
{
    json_t *layout = json_object_get(root, "layout");
    if (!layout || !json_is_object(layout))
        return;

    config->tty_row_spacing = tuning_integer(layout, "tty_row_spacing", -20, 20);
    const json_t *tty_slots = json_object_get(layout, "tty_slots");
    if (json_array_size(tty_slots) == TTY_SLOT_COUNT)
    {
        for (size_t i = 0; i < TTY_SLOT_COUNT; i++)
        {
            const json_t *slot = json_array_get(tty_slots, i);
            const char *source = json_string_value(slot);
            if (source && json_string_length(slot) < sizeof(config->tty_slots[i]))
                SAFE_STRCPY(config->tty_slots[i], source);
        }
    }
    load_widget_tuning(layout, config);

    json_t *bar_height = json_object_get(layout, "bar_height");
    if (bar_height && json_is_integer(bar_height))
    {
        json_int_t val = json_integer_value(bar_height);
        if (val > 0 && val <= 100)
            config->layout_bar_height = (uint16_t)val;
    }

    json_t *bar_width = json_object_get(layout, "bar_width");
    if (bar_width && json_is_integer(bar_width))
    {
        json_int_t val = json_integer_value(bar_width);
        if (val >= 1 && val <= 100)
            config->layout_bar_width = (uint8_t)val;
    }

    json_t *bar_gap = json_object_get(layout, "bar_gap");
    if (bar_gap && json_is_number(bar_gap))
    {
        double val = json_number_value(bar_gap);
        if (val >= 0 && val <= 100)
            config->layout_bar_gap = (uint16_t)val;
    }

    json_t *bar_opacity = json_object_get(layout, "bar_opacity");
    if (bar_opacity && json_is_number(bar_opacity))
    {
        double val = json_number_value(bar_opacity);
        if (val >= 0.0 && val <= 1.0)
            config->layout_bar_opacity = (float)val;
    }

    json_t *ring_width = json_object_get(layout, "ring_width");
    if (ring_width && json_is_number(ring_width))
    {
        double val = json_number_value(ring_width);
        if (val >= 0.0 && val <= 30.0)
            config->layout_ring_width = (float)val;
    }

    json_t *ring_opacity = json_object_get(layout, "ring_opacity");
    if (ring_opacity && json_is_number(ring_opacity))
    {
        double val = json_number_value(ring_opacity);
        if (val >= 0.0 && val <= 1.0)
            config->layout_ring_opacity = (float)val;
    }


    json_t *bar_border = json_object_get(layout, "bar_border");
    if (bar_border && json_is_number(bar_border))
    {
        double val = json_number_value(bar_border);
        if (val >= 0.0 && val <= 10.0)
            config->layout_bar_border = (float)val;
        // Note: -1 in JSON means "use default" (handled in set_layout_defaults)
    }

    json_t *bar_border_enabled = json_object_get(layout, "bar_border_enabled");
    if (bar_border_enabled)
    {
        if (json_is_boolean(bar_border_enabled))
            config->layout_bar_border_enabled = json_is_true(bar_border_enabled) ? 1 : 0;
        else if (json_is_integer(bar_border_enabled))
            config->layout_bar_border_enabled = json_integer_value(bar_border_enabled) != 0;
    }

    json_t *label_margin_left = json_object_get(layout, "label_margin_left");
    if (label_margin_left && json_is_integer(label_margin_left))
    {
        json_int_t val = json_integer_value(label_margin_left);
        if (val >= 0 && val <= 50)
            config->layout_label_margin_left = (uint8_t)val;
    }

    json_t *label_margin_bar = json_object_get(layout, "label_margin_bar");
    if (label_margin_bar && json_is_integer(label_margin_bar))
    {
        json_int_t val = json_integer_value(label_margin_bar);
        if (val >= 0 && val <= 20)
            config->layout_label_margin_bar = (uint8_t)val;
    }

    // Individual bar heights per slot
    json_t *bar_height_1 = json_object_get(layout, "bar_height_1");
    if (bar_height_1 && json_is_integer(bar_height_1))
    {
        json_int_t val = json_integer_value(bar_height_1);
        if (val >= 0 && val <= 100)
            config->layout_bar_height_1 = (uint16_t)val;
    }

    json_t *bar_height_2 = json_object_get(layout, "bar_height_2");
    if (bar_height_2 && json_is_integer(bar_height_2))
    {
        json_int_t val = json_integer_value(bar_height_2);
        if (val >= 0 && val <= 100)
            config->layout_bar_height_2 = (uint16_t)val;
    }

    json_t *bar_height_3 = json_object_get(layout, "bar_height_3");
    if (bar_height_3 && json_is_integer(bar_height_3))
    {
        json_int_t val = json_integer_value(bar_height_3);
        if (val >= 0 && val <= 100)
            config->layout_bar_height_3 = (uint16_t)val;
    }
}

/**
 * @brief Load colors from JSON.
 */
static void load_colors_from_json(json_t *root, Config *config)
{
    json_t *colors = json_object_get(root, "colors");
    if (!colors || !json_is_object(colors))
        return;

    config_read_color(json_object_get(colors, "display_background"), &config->display_background_color);
    config_read_color(json_object_get(colors, "bar_background"), &config->layout_bar_color_background);
    config_read_color(json_object_get(colors, "bar_border"), &config->layout_bar_color_border);
    config_read_color(json_object_get(colors, "font_temp"), &config->font_color_temp);
    config_read_color(json_object_get(colors, "font_label"), &config->font_color_label);
}

/**
 * @brief Load font settings from JSON.
 */
static void load_font_from_json(json_t *root, Config *config)
{
    json_t *font = json_object_get(root, "font");
    if (!font || !json_is_object(font))
        return;

    const char *face = config_json_string(font, "face", sizeof(config->font_face));
    if (face)
        SAFE_STRCPY(config->font_face, face);
    const char *tty_face = config_json_string(font, "tty_face", sizeof(config->tty_font_face));
    if (tty_face)
        SAFE_STRCPY(config->tty_font_face, tty_face);
    const char *rings_face = config_json_string(font, "rings_face", sizeof(config->rings_font_face));
    if (rings_face)
        SAFE_STRCPY(config->rings_font_face, layout_font_family(rings_face));

    json_t *size_temp = json_object_get(font, "size_temp");
    if (size_temp && json_is_number(size_temp))
    {
        double val = json_number_value(size_temp);
        if (val >= 0.0 && val <= 500.0)
            config->font_size_temp = (float)val;
    }

    json_t *size_labels = json_object_get(font, "size_labels");
    if (size_labels && json_is_number(size_labels))
    {
        double val = json_number_value(size_labels);
        if (val >= 0.0 && val <= 100.0)
            config->font_size_labels = (float)val;
    }

    json_t *size_duty = json_object_get(font, "size_duty");
    if (size_duty && json_is_number(size_duty))
    {
        double val = json_number_value(size_duty);
        if (val >= 0.0 && val <= 100.0)
            config->font_size_duty = (float)val;
    }

    json_t *size_watts = json_object_get(font, "size_watts");
    if (size_watts && json_is_number(size_watts))
    {
        double val = json_number_value(size_watts);
        if (val >= 0.0 && val <= 100.0)
            config->font_size_watts = (float)val;
    }
}

/**
 * @brief Load global positioning settings from JSON.
 * @details Per-sensor offsets are now handled in config_read_sensors().
 */
static void load_positioning_from_json(json_t *root, Config *config)
{
    json_t *positioning = json_object_get(root, "positioning");
    if (!positioning || !json_is_object(positioning))
        return;

    json_t *degree_spacing = json_object_get(positioning, "degree_spacing");
    if (degree_spacing && json_is_integer(degree_spacing))
    {
        config->display_degree_spacing = (int)json_integer_value(degree_spacing);
    }

    json_t *label_offset_x = json_object_get(positioning, "label_offset_x");
    if (label_offset_x && json_is_integer(label_offset_x))
    {
        config->display_label_offset_x = (int)json_integer_value(label_offset_x);
    }

    json_t *label_offset_y = json_object_get(positioning, "label_offset_y");
    if (label_offset_y && json_is_integer(label_offset_y))
    {
        config->display_label_offset_y = (int)json_integer_value(label_offset_y);
    }

    json_t *margin_top = json_object_get(positioning, "margin_top");
    if (margin_top && json_is_integer(margin_top))
    {
        config->display_margin_top = (int)json_integer_value(margin_top);
    }

    json_t *margin_bottom = json_object_get(positioning, "margin_bottom");
    if (margin_bottom && json_is_integer(margin_bottom))
    {
        config->display_margin_bottom = (int)json_integer_value(margin_bottom);
    }
}

void config_init_style(Config *config)
{
    config->layout_bar_height = CONFIG_LAYOUT_U16_UNSET;
    config->layout_bar_height_1 = CONFIG_LAYOUT_U16_UNSET;
    config->layout_bar_height_2 = CONFIG_LAYOUT_U16_UNSET;
    config->layout_bar_height_3 = CONFIG_LAYOUT_U16_UNSET;
    config->layout_bar_gap = CONFIG_LAYOUT_U16_UNSET;
    config->layout_bar_width = CONFIG_LAYOUT_U8_UNSET;
    config->layout_label_margin_left = CONFIG_LAYOUT_U8_UNSET;
    config->layout_label_margin_bar = CONFIG_LAYOUT_U8_UNSET;
    config->layout_bar_border = -1.0f;      // Sentinel for "use default"
    config->layout_bar_opacity = -1.0f;     // Sentinel for "use default"
    config->layout_ring_width = -1.0f;      // Sentinel for automatic width
    config->layout_ring_opacity = -1.0f;    // Sentinel for fully visible
    config->layout_bar_border_enabled = -1; // Sentinel for the mode default
    config->display_degree_spacing = -1;
}

void config_read_style(json_t *root, Config *config)
{
    load_layout_from_json(root, config);
    load_colors_from_json(root, config);
    load_font_from_json(root, config);
    load_positioning_from_json(root, config);
}

void config_apply_style_defaults(Config *config)
{
    set_layout_defaults(config);
    set_font_defaults(config);
    set_color_defaults(config);
}
