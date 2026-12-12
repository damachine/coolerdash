/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include <jansson.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../device/profile.h"
#include "../srv/cc_conf.h"
#include "display.h"
#include "layout.h"
#include "preview.h"

static json_t *preview_layout_boxes(const Config *config, const ScalingParams *params,
                                   const CustomScreen *screen)
{
    LayoutBox boxes[CUSTOM_LAYOUT_MAX_ELEMENTS];
    if (!layout_arrange_screen(config, params, screen, boxes))
        return NULL;

    json_t *result = json_array();
    if (!result)
        return NULL;
    const double sx = (double)CUSTOM_LAYOUT_GRID / config->display_width;
    const double sy = (double)CUSTOM_LAYOUT_GRID / config->display_height;
    for (int i = 0; i < screen->count; i++)
    {
        const LayoutBox *box = &boxes[i];
        if (json_array_append_new(result, json_pack("[f,f,f,f]", box->x * sx, box->y * sy,
                                                    box->width * sx, box->height * sy)) != 0)
        {
            json_decref(result);
            return NULL;
        }
    }
    return result;
}

char *render_preview_json(Config *preview, int screen_width, int screen_height,
                          const char *device_name)
{
    char image_path[] = "/tmp/coolerdash-preview-image-XXXXXX";
    int image_fd = mkstemp(image_path);
    if (image_fd < 0)
        return NULL;
    close(image_fd);
    cc_safe_strcpy(preview->paths_image_coolerdash,
                   sizeof(preview->paths_image_coolerdash), image_path);

    const int custom_mode = strcmp(preview->display_mode, "custom") == 0;
    const CustomScreen *screen = &preview->custom_layout.screens[0];
    const int use_device_size = screen_width > 0 && screen_height > 0 &&
                               (strcmp(preview->display_mode, "dual") == 0 ||
                                strcmp(preview->display_mode, "circle-rings") == 0 ||
                                strcmp(preview->display_mode, "terminal") == 0 ||
                                (custom_mode && screen->arrangement == CUSTOM_SQUARE));
    if (screen_width > 0 && (use_device_size || preview->display_width == 0))
        preview->display_width = (uint16_t)screen_width;
    if (screen_height > 0 && (use_device_size || preview->display_height == 0))
        preview->display_height = (uint16_t)screen_height;
    preview->preview_render = 1;
    if (!preview->display_width)
        preview->display_width = 240;
    if (!preview->display_height)
        preview->display_height = 240;

    char *image = NULL;
    json_t *ring_defaults = NULL;
    if (render_display_preview(preview, device_name, &ring_defaults))
        image = rendered_png_data_uri(image_path);
    unlink(image_path);
    if (!image)
    {
        json_decref(ring_defaults);
        return NULL;
    }

    ScalingParams params = {0};
    calculate_scaling_params(preview, &params, device_name);
    json_t *root = json_pack("{s:s,s:i,s:i,s:s}", "image", image,
                            "width", (int)preview->display_width,
                            "height", (int)preview->display_height,
                            "shape", display_shape_name(params.shape));
    free(image);
    if (!root)
    {
        json_decref(ring_defaults);
        return NULL;
    }
    if (ring_defaults)
        json_object_set_new(root, "ring_defaults", ring_defaults);
    if (custom_mode && screen->arrangement == CUSTOM_COLUMNS &&
        json_object_set_new(root, "boxes", preview_layout_boxes(preview, &params, screen)) != 0)
    {
        json_decref(root);
        return NULL;
    }
    char *payload = json_dumps(root, JSON_COMPACT);
    json_decref(root);
    return payload;
}
