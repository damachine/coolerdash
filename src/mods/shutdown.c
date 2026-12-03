/* SPDX-License-Identifier: MIT */
#define _XOPEN_SOURCE 700

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../device/config.h"
#include "../srv/cc_conf.h"
#include "../srv/cc_main.h"
#include "display.h"
#include "shutdown.h"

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
                                            int device_width, int device_height,
                                            int save_preview)
{
    if (config->display_rotation == 0)
        return register_lcd_shutdown_image_with_cc(config, source_path,
                                                    device_uid, save_preview);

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
                                                       device_uid, save_preview);
    else
        log_message(LOG_ERROR, "Cannot rotate shutdown image: %s", source_path);
    unlink(rotated_path);
    return success;
}

int register_shutdown_image(const Config *config, int save_preview)
{
    if (cc_is_stopping())
        return 0;
    const char *path = resolve_shutdown_image_path(config);
    if (!path)
        return 0;

    char uid[CC_UID_SIZE] = {0};
    int width = 0, height = 0;
    if (get_cached_lcd_device_data(config, uid, sizeof(uid), NULL, 0, &width, &height) && uid[0])
    {
        if (strcmp(path, DEFAULT_SHUTDOWN_IMAGE_PATH) != 0)
            log_message(LOG_INFO, "Registering custom shutdown image with CoolerControl: %s", path);
        return register_oriented_shutdown_image(config, path, uid, width, height, save_preview);
    }
    else if (!cc_is_stopping())
        log_message(LOG_WARNING, "Skipping shutdown image registration because no LCD device UID was cached");
    return 0;
}
