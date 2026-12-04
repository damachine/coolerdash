/* SPDX-License-Identifier: MIT */
#define _XOPEN_SOURCE 700

#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../device/config.h"
#include "../srv/cc_conf.h"
#include "../srv/cc_main.h"
#include "display.h"
#include "shutdown.h"

#define LCD_IMAGE_KEY_SIZE 65

/* Only the main loop registers images. These keys describe successful uploads. */
static char registered_shutdown[LCD_IMAGE_KEY_SIZE];
static char registered_preview[LCD_IMAGE_KEY_SIZE];

static int image_source_unchanged(const char *path, const struct stat *source)
{
    struct stat current;
    return stat(path, &current) == 0 && current.st_dev == source->st_dev &&
           current.st_ino == source->st_ino && current.st_size == source->st_size &&
           current.st_ctim.tv_sec == source->st_ctim.tv_sec &&
           current.st_ctim.tv_nsec == source->st_ctim.tv_nsec;
}

static void lcd_image_key(char key[LCD_IMAGE_KEY_SIZE], const char *path,
                          const Config *config, const char *uid, const char *channel,
                          const int *properties, size_t properties_size, struct stat *source)
{
    key[0] = '\0';
    if (!channel)
        return;

    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return;
    if (fstat(fd, source) != 0 || !S_ISREG(source->st_mode) ||
        source->st_size <= 0 || source->st_size > DISPLAY_IMAGE_MAX_BYTES)
    {
        close(fd);
        return;
    }

    GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA256);
    g_checksum_update(sum, (const guchar *)config->daemon_address, strlen(config->daemon_address) + 1);
    g_checksum_update(sum, (const guchar *)uid, strlen(uid) + 1);
    g_checksum_update(sum, (const guchar *)channel, strlen(channel) + 1);
    g_checksum_update(sum, (const guchar *)properties, properties_size);

    unsigned char buffer[8192];
    size_t total = 0;
    ssize_t count;
    do
    {
        count = read(fd, buffer, sizeof(buffer));
        if (count > 0)
        {
            total += (size_t)count;
            if (total > DISPLAY_IMAGE_MAX_BYTES)
                break;
            g_checksum_update(sum, buffer, count);
        }
    } while (count > 0 || (count < 0 && errno == EINTR));

    if (count == 0 && total == (size_t)source->st_size && image_source_unchanged(path, source))
        memcpy(key, g_checksum_get_string(sum), LCD_IMAGE_KEY_SIZE);
    g_checksum_free(sum);
    close(fd);
}

/** @brief Resolve configured shutdown image path with silent fallback to shutdown.png. */
static const char *resolve_shutdown_image_path(const Config *config)
{
    if (!config)
        return NULL;

    if (config->paths_image_shutdown[0] != '\0')
    {
        if (access(config->paths_image_shutdown, R_OK) == 0)
            return config->paths_image_shutdown;
        log_message(LOG_WARNING,
                    "Configured shutdown image is not readable: %s (%s); using default",
                    config->paths_image_shutdown, strerror(errno));
    }

    if (access(DEFAULT_SHUTDOWN_IMAGE_PATH, R_OK) == 0)
        return DEFAULT_SHUTDOWN_IMAGE_PATH;

    log_message(LOG_WARNING,
                "No readable shutdown image available. Checked configured path and default shutdown image: %s",
                DEFAULT_SHUTDOWN_IMAGE_PATH);
    return NULL;
}

/** Register the shutdown image with the same software rotation as live frames. */
static int register_oriented_shutdown_image(const Config *config,
                                            const char *source_path,
                                            const char *device_uid,
                                            int device_width, int device_height)
{
    if (config->display_rotation == 0)
        return register_lcd_shutdown_image_with_cc(config, source_path,
                                                    device_uid);

    const int width = device_width > 0 ? device_width : config->display_width;
    const int height = device_height > 0 ? device_height : config->display_height;
    if (width <= 0 || height <= 0)
    {
        log_message(LOG_WARNING,
                    "Cannot rotate shutdown image without LCD dimensions");
        return 0;
    }

    char rotated_path[] = "/tmp/coolerdash-shutdown-XXXXXX";
    int fd = mkstemp(rotated_path);
    if (fd < 0)
    {
        log_message(LOG_ERROR, "Cannot create rotated shutdown image: %s",
                    strerror(errno));
        return 0;
    }
    close(fd);

    /* Paths from the local config may point to a symlink. */
    char *resolved = realpath(source_path, NULL);
    int success = resolved && render_rotated_image_to_png(resolved, config, width,
                                                           height, rotated_path);
    free(resolved);
    if (success)
        success = register_lcd_shutdown_image_with_cc(config, rotated_path,
                                                       device_uid);
    else
        log_message(LOG_ERROR, "Cannot rotate shutdown image: %s", source_path);
    unlink(rotated_path);
    return success;
}

void register_lcd_images(const Config *config, int save_preview)
{
    if (cc_is_stopping())
        return;
    const char *shutdown_path = resolve_shutdown_image_path(config);
    if (!shutdown_path && (!save_preview || !config->paths_image_background[0]))
        return;

    char uid[CC_UID_SIZE] = {0};
    int width = 0, height = 0;
    if (!get_cached_lcd_device_data(config, uid, sizeof(uid), NULL, 0, &width, &height) || !uid[0])
    {
        if (!cc_is_stopping())
            log_message(LOG_WARNING, "Skipping LCD image registration because no LCD device UID was cached");
        return;
    }

    const char *channel = get_cached_lcd_channel(config);
    if (!save_preview)
    {
        /* Recovery can mean CoolerControl has lost the saved images. */
        registered_shutdown[0] = '\0';
        registered_preview[0] = '\0';
    }

    if (shutdown_path)
    {
        const int rotation = config->display_rotation;
        const int properties[] = {
            width > 0 ? width : config->display_width,
            height > 0 ? height : config->display_height,
            config->lcd_brightness, rotation,
            rotation ? config->display_background_color.r : 0,
            rotation ? config->display_background_color.g : 0,
            rotation ? config->display_background_color.b : 0,
        };
        char key[LCD_IMAGE_KEY_SIZE];
        struct stat source;
        lcd_image_key(key, shutdown_path, config, uid, channel, properties, sizeof(properties), &source);
        if (!key[0] || strcmp(key, registered_shutdown) != 0)
        {
            registered_shutdown[0] = '\0';
            if (strcmp(shutdown_path, DEFAULT_SHUTDOWN_IMAGE_PATH) != 0)
                log_message(LOG_INFO, "Registering custom shutdown image with CoolerControl: %s", shutdown_path);
            if (register_oriented_shutdown_image(config, shutdown_path, uid, width, height) &&
                key[0] && image_source_unchanged(shutdown_path, &source))
                g_strlcpy(registered_shutdown, key, sizeof(registered_shutdown));
        }
    }
    if (!save_preview || cc_is_stopping())
        return;

    char *background = config->paths_image_background[0] ? realpath(config->paths_image_background, NULL) : NULL;
    const int use_background = background && image_file_is_supported(background);
    if (config->paths_image_background[0] && !use_background)
        log_message(LOG_WARNING, "Cannot use background for LCD preview: %s", config->paths_image_background);
    const char *preview = use_background ? background : shutdown_path;
    if (preview)
    {
        const int properties[] = {width, height};
        char key[LCD_IMAGE_KEY_SIZE];
        struct stat source;
        lcd_image_key(key, preview, config, uid, channel, properties, sizeof(properties), &source);
        if (!key[0] || strcmp(key, registered_preview) != 0)
        {
            registered_preview[0] = '\0';
            if (save_lcd_preview_image(config, preview, uid) &&
                key[0] && image_source_unchanged(preview, &source))
                g_strlcpy(registered_preview, key, sizeof(registered_preview));
        }
    }
    free(background);
}
