/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/**
 * @brief JSON configuration loader.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../srv/cc_conf.h"
#include "config_internal.h"

#define LEGACY_LCD_IMAGE_PATH "/etc/coolercontrol/lcd_image.png"
#define DEFAULT_LCD_IMAGE_PATH DEFAULT_COOLERDASH_PLUGIN_DIR "/coolerdash.png"

void log_message(log_level_t level, const char *format, ...)
{
    if (level == LOG_INFO && !verbose_logging)
    {
        return;
    }
    const char *prefix[] = {"INFO", "STATUS", "WARNING", "ERROR"};
    FILE *output = (level == LOG_ERROR) ? stderr : stdout;
    enum
    {
        LOG_MSG_CAP = 1024
    };
    char msg_buf[LOG_MSG_CAP];
    msg_buf[0] = '\0';
    va_list args;
    va_start(args, format);
    vsnprintf(msg_buf, sizeof(msg_buf), (format ? format : "(null)"), args);
    va_end(args);
    fprintf(output, "[CoolerDash %s] %s\n", prefix[level], msg_buf);
    fflush(output);
}

/**
 * @brief Set daemon default values.
 */
static void set_daemon_defaults(Config *config)
{
    if (config->daemon_address[0] == '\0')
    {
        SAFE_STRCPY(config->daemon_address, DEFAULT_DAEMON_ADDRESS);
    }
}

/**
 * @brief Set paths default values.
 */
static void set_paths_defaults(Config *config)
{
    if (config->paths_images[0] == '\0')
    {
        SAFE_STRCPY(config->paths_images, DEFAULT_COOLERDASH_PLUGIN_DIR);
    }
    if (config->paths_image_coolerdash[0] == '\0')
    {
        SAFE_STRCPY(config->paths_image_coolerdash, DEFAULT_LCD_IMAGE_PATH);
    }
    if (config->paths_image_shutdown[0] == '\0')
    {
        SAFE_STRCPY(config->paths_image_shutdown, DEFAULT_SHUTDOWN_IMAGE_PATH);
    }
}

/**
 * @brief Set LCD device detection defaults.
 */
static void set_device_detection_defaults(Config *config)
{
    if (config->device_detection_mode[0] == '\0')
    {
        SAFE_STRCPY(config->device_detection_mode, "strict");
    }


    if (config->device_detection_blocklist[0] == '\0')
    {
        SAFE_STRCPY(config->device_detection_blocklist,
                    "mainboard\nmotherboard\nchipset");
    }
}

static void set_display_defaults(Config *config)
{
    if (config->display_refresh_interval == 0.0f)
        config->display_refresh_interval = 3.50f;
    if (!config->managed_gif_fps)
        config->managed_gif_fps = 1;
    if (config->display_rotation >= 360)
        config->display_rotation = 0;
    if (config->display_mode[0] == '\0')
        cc_safe_strcpy(config->display_mode, sizeof(config->display_mode), "dual");
    if (config->display_background_image_fit[0] == '\0')
        cc_safe_strcpy(config->display_background_image_fit,
                       sizeof(config->display_background_image_fit), "cover");
    if (config->circle_switch_interval == 0)
        config->circle_switch_interval = 8;
    if (strcmp(config->circle_layout, "centered") != 0)
        cc_safe_strcpy(config->circle_layout, sizeof(config->circle_layout), "classic");
    if (config->sensor_ring_sensor[0] == '\0' ||
        strcmp(config->sensor_ring_sensor, "none") == 0)
        cc_safe_strcpy(config->sensor_ring_sensor,
                       sizeof(config->sensor_ring_sensor), "liquid");
    if (config->display_content_scale_factor == 0.0f)
        config->display_content_scale_factor = 0.98f;
    if (config->background_image_scale_factor < 0.0f)
        config->background_image_scale_factor = 0.0f; // use fitted size
    else if (config->background_image_scale_factor > 2.0f)
        config->background_image_scale_factor = 2.0f;
    if (config->display_background_overlay_opacity < 0.0f ||
        config->display_background_overlay_opacity > 1.0f)
        config->display_background_overlay_opacity = 0.0f;
}

/**
 * @brief Load LCD device detection settings from JSON.
 */
static void load_device_detection_from_json(json_t *root, Config *config)
{
    json_t *device_detection = json_object_get(root, "device_detection");
    if (!device_detection || !json_is_object(device_detection))
        return;

    json_t *mode = json_object_get(device_detection, "mode");
    if (mode && json_is_string(mode))
    {
        const char *value = json_string_value(mode);
        if (value &&
            (strcmp(value, "strict") == 0 || strcmp(value, "balanced") == 0 ||
             strcmp(value, "relaxed") == 0))
        {
            SAFE_STRCPY(config->device_detection_mode, value);
        }
    }

    json_t *allowlist = json_object_get(device_detection, "allowlist");
    if (allowlist && json_is_string(allowlist))
    {
        SAFE_STRCPY(config->device_detection_allowlist,
                    json_string_value(allowlist));
    }

    json_t *blocklist = json_object_get(device_detection, "blocklist");
    if (blocklist && json_is_string(blocklist))
    {
        SAFE_STRCPY(config->device_detection_blocklist,
                    json_string_value(blocklist));
    }
}

/**
 * @brief Apply all system default values for missing fields.
 */
static void apply_system_defaults(Config *config)
{
    if (!config)
        return;

    set_daemon_defaults(config);
    set_paths_defaults(config);
    set_device_detection_defaults(config);
    set_display_defaults(config);
    config_apply_style_defaults(config);
    config_apply_sensor_defaults(config);
}

/** @brief Load daemon address and stage a token supplied in config.json. */
static int load_daemon_from_json(json_t *root, Config *config)
{
    const json_t *daemon = json_object_get(root, "daemon");
    const char *address = json_string_value(json_object_get(daemon, "address"));
    if (address && *address)
        SAFE_STRCPY(config->daemon_address, address);

    const char *token = json_string_value(json_object_get(daemon, "access_token"));
    if (!token || !*token || strcmp(token, "***") == 0)
        return 0;
    if (strlen(token) >= sizeof(config->access_token) || strpbrk(token, "\r\n"))
        return -1;

    SAFE_STRCPY(config->access_token, token);
    return 1;
}

/**
 * @brief Load paths from JSON.
 */
static void load_paths_from_json(json_t *root, Config *config)
{
    json_t *paths = json_object_get(root, "paths");
    const char *images = json_string_value(json_object_get(paths, "images"));
    if (images)
        SAFE_STRCPY(config->paths_images, images);

    const char *image = json_string_value(json_object_get(paths, "image_coolerdash"));
    if (image && strcmp(image, LEGACY_LCD_IMAGE_PATH) == 0)
    {
        log_message(LOG_WARNING,
                    "Detected legacy image_coolerdash path '%s'. Using '%s' instead.",
                    LEGACY_LCD_IMAGE_PATH, DEFAULT_LCD_IMAGE_PATH);
        image = DEFAULT_LCD_IMAGE_PATH;
    }
    if (image)
        SAFE_STRCPY(config->paths_image_coolerdash, image);

    const char *background = json_string_value(json_object_get(paths, "image_background"));
    if (background)
        SAFE_STRCPY(config->paths_image_background, background);

    const char *shutdown = json_string_value(json_object_get(paths, "image_shutdown"));
    if (shutdown)
        SAFE_STRCPY(config->paths_image_shutdown, shutdown);
}

/**
 * @brief Load display settings from JSON.
 */
static void load_display_from_json(json_t *root, Config *config)
{
    json_t *display = json_object_get(root, "display");
    if (!display || !json_is_object(display))
        return;

    json_t *mode = json_object_get(display, "mode");
    if (mode && json_is_string(mode))
    {
        const char *value = json_string_value(mode);
        if (value)
        {
            SAFE_STRCPY(config->display_mode,
                        strcmp(value, "activity-rings") == 0 ? "circle-rings" : value);
        }
    }

    const char *tty_icon = json_string_value(json_object_get(display, "tty_icon"));
    if (tty_icon && strcmp(tty_icon, "small") == 0)
        config->tty_icon = TTY_ICON_SMALL;
    else if (tty_icon && strcmp(tty_icon, "off") == 0)
        config->tty_icon = TTY_ICON_OFF;

    const json_t *dual_bars = json_object_get(display, "dual_show_bars");
    if (json_is_boolean(dual_bars) || json_is_integer(dual_bars))
        config->dual_show_bars = json_is_true(dual_bars) || json_integer_value(dual_bars) != 0;
    const char *dual_bar_style = json_string_value(json_object_get(display, "dual_bar_style"));
    config->dual_bar_rounded = dual_bar_style && strcmp(dual_bar_style, "round") == 0;
    config->split_show_ring = !json_is_false(json_object_get(display, "split_show_ring"));
    config->split_color_temperature = json_is_true(json_object_get(display, "split_color_temperature"));

    json_t *circle_layout = json_object_get(display, "circle_layout");
    if (json_is_string(circle_layout))
        SAFE_STRCPY(config->circle_layout, json_string_value(circle_layout));

    json_t *circle_interval = json_object_get(display, "circle_switch_interval");
    if (circle_interval && json_is_integer(circle_interval))
    {
        json_int_t val = json_integer_value(circle_interval);
        if (val >= 1 && val <= 60)
            config->circle_switch_interval = (uint16_t)val;
    }

    json_t *ring_sensor = json_object_get(display, "sensor_ring_sensor");
    if (ring_sensor && json_is_string(ring_sensor))
    {
        const char *value = json_string_value(ring_sensor);
        if (value && value[0] != '\0' && strcmp(value, "none") != 0)
            SAFE_STRCPY(config->sensor_ring_sensor, value);
    }

    json_t *background_fit = json_object_get(display, "background_image_fit");
    if (background_fit && json_is_string(background_fit))
    {
        const char *value = json_string_value(background_fit);
        if (value && (strcmp(value, "cover") == 0 ||
                      strcmp(value, "contain") == 0 ||
                      strcmp(value, "stretch") == 0))
        {
            SAFE_STRCPY(config->display_background_image_fit, value);
        }
    }

    json_t *background_scale =
        json_object_get(display, "background_image_scale_factor");
    if (background_scale && json_is_number(background_scale))
    {
        double val = json_number_value(background_scale);
        if (val >= 0.0)
            config->background_image_scale_factor =
                (float)(val > 2.0 ? 2.0 : val);
    }

    json_t *background_overlay =
        json_object_get(display, "background_overlay_opacity");
    if (background_overlay && json_is_number(background_overlay))
    {
        double val = json_number_value(background_overlay);
        if (val >= 0.0 && val <= 1.0)
            config->display_background_overlay_opacity = (float)val;
    }

    json_t *refresh = json_object_get(display, "refresh_interval");
    if (refresh && json_is_number(refresh))
    {
        double val = json_number_value(refresh);
        if (val >= 0.2 && val <= 60.0)
            config->display_refresh_interval = (float)val;
    }

    const json_int_t gif_fps = json_integer_value(json_object_get(display, "managed_gif_fps"));
    if (gif_fps >= 1 && gif_fps <= MANAGED_GIF_MAX_FPS)
        config->managed_gif_fps = (uint8_t)gif_fps;

    json_t *brightness = json_object_get(display, "brightness");
    if (brightness && json_is_integer(brightness))
    {
        json_int_t val = json_integer_value(brightness);
        if (val >= 0 && val <= 100)
            config->lcd_brightness = (uint8_t)val;
    }

    json_t *orientation = json_object_get(display, "orientation");
    if (orientation && json_is_integer(orientation))
    {
        json_int_t val = json_integer_value(orientation);
        if (val >= 0 && val < 360)
            config->display_rotation = (uint16_t)val;
    }

    json_t *width = json_object_get(display, "width");
    if (width && json_is_integer(width))
    {
        json_int_t val = json_integer_value(width);
        if (val >= 100 && val <= 1024)
            config->display_width = (uint16_t)val;
    }

    json_t *height = json_object_get(display, "height");
    if (height && json_is_integer(height))
    {
        json_int_t val = json_integer_value(height);
        if (val >= 100 && val <= 1024)
            config->display_height = (uint16_t)val;
    }

    json_t *scale_factor = json_object_get(display, "content_scale_factor");
    if (scale_factor && json_is_number(scale_factor))
    {
        double val = json_number_value(scale_factor);
        if (val >= 0.5 && val <= 1.0)
            config->display_content_scale_factor = (float)val;
    }
}

const char *config_json_string(json_t *object, const char *key, size_t limit)
{
    json_t *field = json_object_get(object, key);
    const char *value = json_string_value(field);
    if (!value || json_string_length(field) >= limit)
        return NULL;
    for (const unsigned char *p = (const unsigned char *)value; *p; p++)
        if (*p < 32 || *p == 127)
            return NULL;
    return value;
}

static void init_config(Config *config)
{
    memset(config, 0, sizeof(Config));
    /* Brightness accepts zero, so initialize its default before JSON loading. */
    config->lcd_brightness = 80;
    config->dual_show_bars = 1;
    config->split_show_ring = 1;
    config_init_style(config);
}

static void read_display_config(json_t *root, Config *config, const char *source)
{
    load_paths_from_json(root, config);
    load_device_detection_from_json(root, config);
    load_display_from_json(root, config);
    config_read_style(root, config);
    config_read_sensors(root, config);
    if (strcmp(config->display_mode, "custom") == 0 &&
        !load_active_custom_layout(root, &config->custom_layout,
                                   &config->display_background_color))
    {
        config->invalid_custom_layout = 1;
        SAFE_STRCPY(config->display_mode, "split");
        log_message(LOG_WARNING, "Invalid active custom layout in %s", source);
    }
}

static int load_plugin_config_internal(Config *config, const char *json_path,
                                       int *pending_token)
{
    if (!config)
        return 0;

    init_config(config);
    int token = 0;
    int loaded_from_json = 0;

    if (json_path)
    {
        log_message(LOG_INFO, "Loading plugin config from: %s", json_path);

        json_error_t error;
        json_t *root = json_load_file(json_path, JSON_REJECT_DUPLICATES, &error);

        if (json_is_object(root))
        {
            token = load_daemon_from_json(root, config);
            read_display_config(root, config, json_path);
            loaded_from_json = 1;
            log_message(LOG_STATUS, "Plugin configuration loaded from JSON");
        }
        else if (root)
        {
            log_message(LOG_WARNING, "Expected a JSON object in %s", json_path);
        }
        else
        {
            log_message(LOG_WARNING, "Failed to parse %s: %s (line %d)",
                        json_path, error.text, error.line);
        }

        if (!pending_token || token <= 0)
            config_load_credentials(json_path, config);
        json_decref(root);
    }
    else
    {
        log_message(LOG_INFO, "No config.json found, using hardcoded defaults");
    }

    /* LCD dimensions are available after device discovery. */
    apply_system_defaults(config);
    if (pending_token)
        *pending_token = token;

    return loaded_from_json;
}

int load_plugin_config(Config *config, const char *config_path, int *pending_token)
{
    return load_plugin_config_internal(config, config_path, pending_token);
}

int load_plugin_config_read_only(Config *config, const char *config_path)
{
    return load_plugin_config_internal(config, find_plugin_config_path(config_path), NULL);
}

int load_preview_config(Config *config, const char *json, size_t length)
{
    if (!config || !json)
        return 0;

    json_t *root = json_loadb(json, length, JSON_REJECT_DUPLICATES, NULL);
    const int loaded = json_is_object(root);
    if (loaded)
    {
        init_config(config);
        read_display_config(root, config, "preview request");
        const json_int_t screen = json_integer_value(json_object_get(root, "preview_screen"));
        if (screen > 0 && screen < CUSTOM_LAYOUT_MAX_SCREENS)
            config->preview_screen = (int)screen;
        apply_system_defaults(config);
    }
    json_decref(root);
    return loaded;
}
