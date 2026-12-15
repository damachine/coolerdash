/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "stream.h"

#include "../device/lcd.h"
#include "../srv/cc_conf.h"
#include "../srv/cc_main.h"
#include "display.h"
#include "ring.h"
#include "split.h"
#include <fcntl.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Leave time for the normal one-second poll, but stop if CoolerControl
 * cannot confirm the handoff within this window. */
#define LCD_OWNERSHIP_WINDOW_US (3 * G_USEC_PER_SEC)

static struct
{
    Config config;
    const DisplayProfile *profile;
    int managed;
    char uid[CC_UID_SIZE];
    gint64 ownership_until;
    StreamLcd *lcd;
    GdkPixbufAnimationIter *gif;
    cairo_surface_t *background;
    cairo_surface_t *overlay;
    cairo_surface_t *ring;
    cairo_surface_t *frame;
    cairo_t *cr;
    unsigned char *sent_pixels;
    int frame_sent;
    unsigned uploads;
    gint64 upload_total;
    gint64 upload_max;
    ScalingParams scaling;
    pthread_t sensor_thread;
    int sensor_thread_started;
    int sensor_stop;
    int overlay_dirty;
    gint64 next_frame;
    gint64 frame_interval;
    gint64 next_overlay;
    monitor_sensor_data_t sensors;
} animation;

static int selected;
static const char *background_notice = "";
static gint64 retry_at;
static GMutex sensor_lock;
static GCond sensor_changed;

/* Check the encoded GIF before passing it to GdkPixbuf. Limit both the input
 * size and the total decoded canvas area over all frames. */
static int bounded_gif(const uint8_t *data, size_t size)
{
    if (size < 13 ||
        (memcmp(data, "GIF87a", 6) != 0 && memcmp(data, "GIF89a", 6) != 0))
        return 0;
    const unsigned width = data[6] | (data[7] << 8);
    const unsigned height = data[8] | (data[9] << 8);
    if (!width || !height || width > 2048 || height > 2048)
        return 0;
    const unsigned frame_limit = (64U * 1024U * 1024U) / (4U * width * height);
    size_t pos = 13;
    unsigned frames = 0;
    if (data[10] & 0x80)
        pos += 3U << ((data[10] & 7) + 1);

    while (pos < size)
    {
        const uint8_t marker = data[pos++];
        if (marker == 0x3b)
            return frames > 1;
        if (marker == 0x21 && pos < size)
            pos++; /* extension type */
        else if (marker == 0x2c && size - pos >= 9)
        {
            const unsigned x = data[pos] | (data[pos + 1] << 8);
            const unsigned y = data[pos + 2] | (data[pos + 3] << 8);
            const unsigned w = data[pos + 4] | (data[pos + 5] << 8);
            const unsigned h = data[pos + 6] | (data[pos + 7] << 8);
            if (++frames > frame_limit || !w || !h ||
                x + w > width || y + h > height)
                return 0;
            const uint8_t flags = data[pos + 8];
            pos += 10; /* descriptor and minimum LZW code size */
            if (flags & 0x80)
                pos += 3U << ((flags & 7) + 1);
        }
        else
            return 0;

        while (pos < size)
        {
            const size_t part = data[pos++];
            if (!part)
                break;
            pos += part;
        }
    }
    return 0;
}

/* GdkPixbuf 2.44 deprecates the animation interface. Keep it confined to this
 * optional decoder. The device session and the sensor loop use monotonic time. */
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
static GTimeVal gif_time(void)
{
    const gint64 now = g_get_monotonic_time();
    return (GTimeVal){now / G_USEC_PER_SEC, now % G_USEC_PER_SEC};
}

static GdkPixbufAnimationIter *open_gif(const char *path)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    FILE *file = fdopen(fd, "rb");
    if (!file)
    {
        close(fd);
        return NULL;
    }
    struct stat info;
    uint8_t *data = NULL;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) &&
        info.st_size > 0 && info.st_size <= DISPLAY_IMAGE_MAX_BYTES)
        data = malloc((size_t)info.st_size);
    const size_t size = data ? fread(data, 1, (size_t)info.st_size, file) : 0;
    fclose(file);

    GdkPixbufAnimationIter *iter = NULL;
    if (data && size == (size_t)info.st_size && bounded_gif(data, size))
    {
        GdkPixbufLoader *loader = gdk_pixbuf_loader_new_with_type("gif", NULL);
        if (loader)
        {
            const int loaded = gdk_pixbuf_loader_write(loader, data, size, NULL);
            if (gdk_pixbuf_loader_close(loader, NULL) && loaded)
            {
                GdkPixbufAnimation *gif = gdk_pixbuf_loader_get_animation(loader);
                GTimeVal now = gif_time();
                if (gif && !gdk_pixbuf_animation_is_static_image(gif))
                    iter = gdk_pixbuf_animation_get_iter(gif, &now);
            }
            g_object_unref(loader);
        }
    }
    free(data);
    return iter;
}

static int update_gif(int *changed)
{
    GTimeVal now = gif_time();
    if (!gdk_pixbuf_animation_iter_advance(animation.gif, &now) &&
        animation.background)
        return 1;

    cairo_surface_t *image =
        pixbuf_to_cairo_surface(gdk_pixbuf_animation_iter_get_pixbuf(animation.gif));
    if (!image)
        return 0;
    if (!animation.background)
        animation.background = cairo_image_surface_create(
            CAIRO_FORMAT_ARGB32, animation.config.display_width,
            animation.config.display_height);
    cairo_t *cr = cairo_create(animation.background);
    paint_display_background_surface(cr, &animation.config, image);
    cairo_status_t status = cairo_status(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(image);
    *changed = 1;
    return status == CAIRO_STATUS_SUCCESS;
}
G_GNUC_END_IGNORE_DEPRECATIONS

static int64_t check_lcd_ownership(const Config *config, const DisplayProfile **profile,
                                   char uid[CC_UID_SIZE])
{
    const gint64 started = g_get_monotonic_time();
    json_t *devices = cc_fetch_devices(config, 1);
    *profile = devices ? cc_released_lcd_profile(config, devices, uid) : NULL;
    json_decref(devices);
    return *profile ? started + LCD_OWNERSHIP_WINDOW_US : 0;
}

static void *poll_stream(void *arg)
{
    const Config *config = arg;
    const int needs_sensors = display_needs_sensor_data(config);
    const int uses_slots = display_uses_sensor_slots(config);
    g_mutex_lock(&sensor_lock);
    while (!animation.sensor_stop)
    {
        g_mutex_unlock(&sensor_lock);
        if (!animation.managed)
        {
            const DisplayProfile *profile;
            char uid[CC_UID_SIZE];
            const gint64 until = check_lcd_ownership(config, &profile, uid);
            g_mutex_lock(&sensor_lock);
            if (animation.sensor_stop)
                break;
            if (!until || profile != animation.profile || strcmp(uid, animation.uid) != 0 ||
                g_get_monotonic_time() >= animation.ownership_until)
            {
                animation.ownership_until = 0;
                break;
            }
            animation.ownership_until = until;
            g_mutex_unlock(&sensor_lock);
        }

        monitor_sensor_data_t sensors = {0};
        const int success = needs_sensors && get_sensor_monitor_data(config, &sensors);
        g_mutex_lock(&sensor_lock);
        if (needs_sensors && (success || !uses_slots))
        {
            if (!success)
                sensors.sensor_count = 0;
            if (sensors.sensor_count != animation.sensors.sensor_count ||
                memcmp(sensors.sensors, animation.sensors.sensors,
                       (size_t)sensors.sensor_count * sizeof(sensors.sensors[0])) != 0)
            {
                animation.sensors = sensors;
                animation.overlay_dirty = 1;
            }
        }
        const gint64 next = g_get_monotonic_time() + G_USEC_PER_SEC;
        while (!animation.sensor_stop &&
               g_cond_wait_until(&sensor_changed, &sensor_lock, next))
        {
        }
    }
    g_mutex_unlock(&sensor_lock);
    return NULL;
}

static int update_overlay(gint64 now, int *changed)
{
    g_mutex_lock(&sensor_lock);
    if (!animation.overlay_dirty && now < animation.next_overlay)
    {
        g_mutex_unlock(&sensor_lock);
        return 1;
    }
    monitor_sensor_data_t sensors = animation.sensors;
    animation.overlay_dirty = 0;
    g_mutex_unlock(&sensor_lock);
    animation.next_overlay = now + G_USEC_PER_SEC;

    cairo_t *cr = cairo_create(animation.overlay);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    int success = cairo_status(cr) == CAIRO_STATUS_SUCCESS;
    if (success)
        log_layout_box(cr, &animation.config, "canvas", 0, 0,
                       animation.config.display_width, animation.config.display_height);
    if (success && !display_uses_sensor_slots(&animation.config))
        success = paint_display_overlay(cr, &animation.config, &sensors, &animation.scaling);
    else if (success && sensors.sensor_count)
    {
        Config layout = animation.config;
        char *slots[] = {layout.sensor_slot_1, layout.sensor_slot_2, layout.sensor_slot_3};
        for (size_t i = 0; i < sizeof(slots) / sizeof(slots[0]); i++)
        {
            if (!find_sensor_for_slot(&sensors, slots[i]))
                memcpy(slots[i], "none", sizeof("none"));
        }
        if (display_has_active_sensor_slots(&layout))
            success = paint_display_overlay(cr, &layout, &sensors,
                                             &animation.scaling);
    }
    const int64_t screen_deadline = layout_screen_deadline_us(&animation.config);
    if (screen_deadline > 0 && screen_deadline < animation.next_overlay)
        animation.next_overlay = screen_deadline;
    success = success && cairo_status(cr) == CAIRO_STATUS_SUCCESS;
    cairo_destroy(cr);
    if (success && animation.ring)
    {
        const char *slots[2] = {NULL, NULL};
        get_split_slots(&animation.config, slots);
        cr = cairo_create(animation.ring);
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        draw_split_sensor_ring(cr, &animation.config, &sensors, &animation.scaling,
                               slots[0], slots[1]);
        success = cairo_status(cr) == CAIRO_STATUS_SUCCESS;
        cairo_destroy(cr);
    }
    *changed = 1;
    return success;
}

static void close_animation(void)
{
    lcd_stream_close(animation.lcd);
    if (animation.sensor_thread_started)
    {
        g_mutex_lock(&sensor_lock);
        animation.sensor_stop = 1;
        g_cond_signal(&sensor_changed);
        g_mutex_unlock(&sensor_lock);
        pthread_join(animation.sensor_thread, NULL);
    }
    if (animation.gif)
        g_object_unref(animation.gif);
    if (animation.cr)
        cairo_destroy(animation.cr);
    if (animation.frame)
        cairo_surface_destroy(animation.frame);
    if (animation.background)
        cairo_surface_destroy(animation.background);
    if (animation.overlay)
        cairo_surface_destroy(animation.overlay);
    if (animation.ring)
        cairo_surface_destroy(animation.ring);
    if (animation.uploads)
        log_message(LOG_STATUS, "CoolerControl GIF: %u uploads, mean %.1f ms, max %.1f ms",
                    animation.uploads, animation.upload_total / (1000.0 * animation.uploads),
                    animation.upload_max / 1000.0);
    free(animation.sent_pixels);
    memset(&animation, 0, sizeof(animation));
}

void stream_stop(void)
{
    close_animation();
    selected = 0;
    background_notice = "";
    retry_at = 0;
}

static gint64 retry_stream_later(void)
{
    retry_at = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    return retry_at;
}

StreamSource stream_prepare(const Config *config, const json_t *lcd)
{
    StreamSource source = {0};
    if (!config->paths_image_background[0])
        return source;

    source.gif = open_gif(config->paths_image_background);
    if (!source.gif)
        return source;

    if (lcd)
    {
        const json_t *info = cc_lcd_info(lcd, NULL);
        const json_t *gif_supported = json_object_get(info, "gif_supported");
        if (!json_is_false(gif_supported) && background_can_use_native_gif(config))
        {
            stream_source_cleanup(&source);
            return source;
        }

        /* In the verified CoolerControl versions only the Kraken 2023 with
         * firmware 2.x reports this GIF refusal. Its static frames use RGB565,
         * without the older bucket allocation and deletion on every upload. */
        const char *driver = json_string_value(json_object_get(json_object_get(lcd, "lc_info"),
                                                               "driver_type"));
        int width, height;
        const char *uid = json_string_value(json_object_get(lcd, "uid"));
        const DisplayProfile *base = resolve_display_profile(0x1e71, 0x300e, NULL, 0, 0);
        if (base && uid && uid[0] && driver && strcmp(driver, "KrakenZ3") == 0 &&
            json_is_false(gif_supported) && cc_lcd_dimensions(info, &width, &height) &&
            width == base->native_width && height == base->native_height &&
            cc_supports_temporary_lcd(config))
        {
            source.profile = base;
            source.managed = 1;
            cc_safe_strcpy(source.uid, sizeof(source.uid), uid);
            return source;
        }
        stream_source_cleanup(&source);
        source.notice = "Animated background unavailable for this LCD or CoolerControl version. Showing a still image.";
        return source;
    }
    else if (!display_uses_sensor_slots(config) || display_needs_sensor_data(config))
    {
        source.ownership_until = check_lcd_ownership(config, &source.profile, source.uid);
        if (g_get_monotonic_time() < source.ownership_until)
            return source;
    }
    stream_source_cleanup(&source);
    return source;
}

void stream_source_cleanup(StreamSource *source)
{
    if (source->gif)
        g_object_unref(source->gif);
    *source = (StreamSource){0};
}

void stream_start(const Config *config, StreamSource *source)
{
    background_notice = source->notice ? source->notice : "";
    if (background_notice[0])
        log_message(LOG_WARNING, "%s", background_notice);
    const DisplayProfile *profile = source->profile;
    if (!profile)
        return;

    selected = 1;
    animation.gif = source->gif;
    animation.profile = profile;
    animation.managed = source->managed;
    cc_safe_strcpy(animation.uid, sizeof(animation.uid), source->uid);
    animation.ownership_until = source->ownership_until;
    *source = (StreamSource){0};
    animation.config = *config;
    const unsigned fps = animation.managed ? MAX(1U, (unsigned)config->managed_gif_fps)
                                           : profile->stream_fps;
    animation.frame_interval = (G_USEC_PER_SEC + fps - 1) / fps;
    animation.config.display_width = profile->native_width;
    animation.config.display_height = profile->native_height;
    animation.cr = create_cairo_context(&animation.config, &animation.frame);
    animation.overlay = cairo_image_surface_create(
        CAIRO_FORMAT_ARGB32, profile->native_width, profile->native_height);
    calculate_scaling_params(&animation.config, &animation.scaling,
                              profile->name);
    if (config->display_rotation != 0 && !animation.scaling.is_circular &&
        strcmp(config->display_mode, "split") == 0)
        animation.ring = cairo_image_surface_create(
            CAIRO_FORMAT_ARGB32, profile->native_width, profile->native_height);

    if (animation.cr &&
        cairo_surface_status(animation.overlay) == CAIRO_STATUS_SUCCESS &&
        (!animation.ring || cairo_surface_status(animation.ring) == CAIRO_STATUS_SUCCESS))
    {
        if (animation.managed)
            animation.sent_pixels = malloc((size_t)cairo_image_surface_get_stride(animation.frame) *
                                            profile->native_height);
        else if (g_get_monotonic_time() < animation.ownership_until)
            animation.lcd = lcd_stream_open(profile);
        const int needs_polling = !animation.managed || display_needs_sensor_data(config);
        if ((animation.sent_pixels || animation.lcd) &&
            (!needs_polling ||
             pthread_create(&animation.sensor_thread, NULL, poll_stream, &animation.config) == 0))
        {
            animation.sensor_thread_started = needs_polling;
            retry_at = 0;
            log_message(LOG_STATUS, "LCD stream: %s (%s), up to %u fps", profile->name,
                        animation.managed ? "CoolerControl" :
                        display_transport_name(profile->preferred_transport),
                        fps);
            return;
        }
    }
    log_message(LOG_ERROR, "LCD stream could not start");
    if (animation.managed)
    {
        stream_stop();
        background_notice = "Animated background could not start. Showing a still image.";
        return;
    }
    close_animation();
    retry_stream_later();
}

const DisplayProfile *stream_active_profile(void)
{
    return animation.lcd || animation.sent_pixels ? animation.profile : NULL;
}

int stream_selected(void)
{
    return selected;
}

int stream_uses_usb(void)
{
    return selected && !animation.managed;
}

const char *stream_background_notice(void)
{
    return background_notice;
}

void stream_invalidate_frame(void)
{
    animation.frame_sent = 0;
    animation.next_overlay = 0;
}

static int send_managed_frame(void)
{
    cairo_surface_flush(animation.frame);
    const unsigned char *pixels = cairo_image_surface_get_data(animation.frame);
    const size_t size = (size_t)cairo_image_surface_get_stride(animation.frame) *
                        animation.profile->native_height;
    if (animation.frame_sent && memcmp(animation.sent_pixels, pixels, size) == 0)
        return 1;

    /* Each request gets its own file so a timeout cannot expose a newer
     * frame to a delayed request. CoolerControl reads it during the PUT. */
    char path[] = "/tmp/coolerdash-frame-XXXXXX.png";
    const int fd = mkstemps(path, 4);
    if (fd < 0)
        return 0;
    int success = close(fd) == 0 &&
                  cairo_surface_write_to_png(animation.frame, path) == CAIRO_STATUS_SUCCESS;
    if (success)
    {
        const gint64 started = g_get_monotonic_time();
        success = send_image_to_lcd(&animation.config, path, animation.uid);
        const gint64 elapsed = g_get_monotonic_time() - started;
        animation.next_frame = started + elapsed + animation.frame_interval;
        if (success)
        {
            animation.uploads++;
            animation.upload_total += elapsed;
            animation.upload_max = MAX(animation.upload_max, elapsed);
            memcpy(animation.sent_pixels, pixels, size);
            animation.frame_sent = 1;
        }
    }
    unlink(path);
    return success;
}

static int lcd_ownership_is_current(void)
{
    g_mutex_lock(&sensor_lock);
    const int current = g_get_monotonic_time() < animation.ownership_until;
    g_mutex_unlock(&sensor_lock);
    return current;
}

int64_t stream_draw(const Config *config)
{
    const DisplayProfile *profile = stream_active_profile();
    const gint64 now = g_get_monotonic_time();
    if (!profile)
    {
        if (!selected || cc_is_stopping())
            return 0;
        if (now < retry_at)
            return retry_at;

        StreamSource source = stream_prepare(config, NULL);
        if (source.profile && !cc_is_stopping())
            stream_start(config, &source);
        else
            retry_stream_later();
        stream_source_cleanup(&source);
        return stream_active_profile() ? g_get_monotonic_time() : retry_at;
    }

    if (!animation.managed && !lcd_ownership_is_current())
        goto ownership_lost;
    if (!animation.managed && !lcd_stream_is_present(animation.lcd))
        goto frame_failed;
    if (now < animation.next_frame)
        return animation.next_frame;
    animation.next_frame = now + animation.frame_interval;

    int changed = 0;
    if (update_gif(&changed) && update_overlay(now, &changed))
    {
        if (!changed && profile->preferred_transport == DISPLAY_TRANSPORT_STREAM_RGB565)
            return animation.next_frame;

        cairo_t *cr = animation.cr;
        const double angle = animation.config.display_rotation * DISPLAY_M_PI / 180.0;
        const double width = animation.config.display_width;
        const double height = animation.config.display_height;
        const double cosine = fabs(cos(angle));
        const double sine = fabs(sin(angle));
        const double scale = fmin(width / (width * cosine + height * sine),
                                  height / (width * sine + height * cosine));
        set_cairo_color(cr, &animation.config.display_background_color);
        cairo_paint(cr);
        cairo_save(cr);
        cairo_translate(cr, width / 2.0, height / 2.0);
        cairo_rotate(cr, angle);
        cairo_scale(cr, scale, scale);
        cairo_translate(cr, -width / 2.0, -height / 2.0);
        cairo_set_source_surface(cr, animation.background, 0, 0);
        cairo_paint(cr);
        cairo_set_source_surface(cr, animation.overlay, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
        if (animation.ring)
        {
            /* Like the PNG path, paint the ring in physical display coordinates. */
            cairo_set_source_surface(cr, animation.ring, 0, 0);
            cairo_paint(cr);
        }

        if (!animation.managed && !lcd_ownership_is_current())
            goto ownership_lost;
        if (cairo_status(cr) == CAIRO_STATUS_SUCCESS &&
            (animation.managed ? send_managed_frame() :
             lcd_stream_send_frame(animation.lcd, animation.frame)))
            return animation.next_frame;
    }
frame_failed:
    if (animation.managed)
    {
        stream_stop();
        background_notice = "Animated background stopped after an LCD update failed. Showing a still image.";
        log_message(LOG_WARNING, "%s", background_notice);
        reset_layout_screen_state();
        return retry_stream_later();
    }
    log_message(LOG_ERROR, "LCD stream: frame failed, retrying connection");
    goto reconnect;
ownership_lost:
    log_message(LOG_WARNING, "LCD stream: CoolerControl LCD release could not be confirmed");
reconnect:
    close_animation();
    reset_layout_screen_state();
    return retry_stream_later();
}
