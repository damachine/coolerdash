/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../daemon_process.h"
#include "../device/config.h"
#include "../device/images.h"
#include "../srv/cc_conf.h"
#include "../srv/cc_main.h"
#include "../srv/plugin_http.h"
#include "display.h"
#include "shutdown_test.h"
#include "stream.h"

typedef enum
{
    TEST_IDLE,
    TEST_QUEUED,
    TEST_SHOWING,
} ShutdownTestState;

static struct
{
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    char path[CONFIG_MAX_PATH_LEN];
    struct timespec deadline;
    int rotation;
    ShutdownTestState state;
    ShutdownTestResult result;
} s_shutdown_test = {
    .mutex = PTHREAD_MUTEX_INITIALIZER,
};

int shutdown_test_init(void)
{
    pthread_condattr_t attributes;
    int result = pthread_condattr_init(&attributes);
    if (result == 0)
    {
        result = pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC);
        if (result == 0)
            result = pthread_cond_init(&s_shutdown_test.changed, &attributes);
        pthread_condattr_destroy(&attributes);
    }
    if (result != 0)
        log_message(LOG_ERROR, "Could not initialize LCD test condition: %s", strerror(result));
    return result == 0;
}

void shutdown_test_wake(void)
{
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
}

void shutdown_test_destroy(void)
{
    pthread_cond_destroy(&s_shutdown_test.changed);
}

ShutdownTestResult shutdown_test_submit(const char *path, int rotation,
                                        const struct timespec *deadline)
{
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    if (cc_is_stopping() || plugin_http_time_left_ms(deadline) == 0)
    {
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        return SHUTDOWN_TEST_UNAVAILABLE;
    }
    if (s_shutdown_test.state != TEST_IDLE)
    {
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        return SHUTDOWN_TEST_BUSY;
    }

    cc_safe_strcpy(s_shutdown_test.path, sizeof(s_shutdown_test.path), path);
    s_shutdown_test.deadline = *deadline;
    s_shutdown_test.rotation = rotation;
    s_shutdown_test.result = SHUTDOWN_TEST_UNAVAILABLE;
    s_shutdown_test.state = TEST_QUEUED;
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    int wait_result = 0;
    while (!cc_is_stopping() && s_shutdown_test.result == SHUTDOWN_TEST_UNAVAILABLE &&
           wait_result == 0)
        wait_result = pthread_cond_timedwait(&s_shutdown_test.changed,
                                             &s_shutdown_test.mutex, deadline);
    const ShutdownTestResult result = s_shutdown_test.result;
    if (result == SHUTDOWN_TEST_UNAVAILABLE && s_shutdown_test.state == TEST_QUEUED)
        s_shutdown_test.state = TEST_IDLE;
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
    return wait_result == 0 ? result : SHUTDOWN_TEST_UNAVAILABLE;
}

/* A manual test uses the live LCD API; native shutdown registration stays intact. */
static int show_shutdown_image_for_test(const Config *config, const char *path,
                                        int rotation, char *temporary,
                                        size_t temporary_size)
{
    char uid[CC_UID_SIZE] = {0};
    char name[CONFIG_MAX_STRING_LEN] = {0};
    int width = 0, height = 0;
    if (!get_cached_lcd_device_data(config, uid, sizeof(uid), name,
                                    sizeof(name), &width, &height) || !uid[0])
        return 0;
    if (!image_file_is_supported(path))
        return 0;
    if (width <= 0)
        width = config->display_width;
    if (height <= 0)
        height = config->display_height;

    const char *display_path = path;
    if (rotation != 0)
    {
        if (width <= 0 || height <= 0 ||
            temporary_size < sizeof("/tmp/coolerdash-shutdown-test-XXXXXX"))
            return 0;
        memcpy(temporary, "/tmp/coolerdash-shutdown-test-XXXXXX",
               sizeof("/tmp/coolerdash-shutdown-test-XXXXXX"));
        int fd = mkstemp(temporary);
        if (fd < 0)
            return 0;
        close(fd);
        Config rotated = *config;
        rotated.display_rotation = rotation;
        if (!render_rotated_image_to_png(path, &rotated, width, height,
                                         temporary) || chmod(temporary, 0644) != 0)
        {
            unlink(temporary);
            temporary[0] = '\0';
            return 0;
        }
        display_path = temporary;
    }
    if (!send_image_to_lcd(config, display_path, uid))
    {
        if (temporary[0])
            unlink(temporary);
        temporary[0] = '\0';
        return 0;
    }
    return 1;
}

void shutdown_test_process(const Config *config)
{
    char path[CONFIG_MAX_PATH_LEN];
    int rotation;
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    if (s_shutdown_test.state != TEST_QUEUED)
    {
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        return;
    }
    if (cc_is_stopping() || plugin_http_time_left_ms(&s_shutdown_test.deadline) == 0)
    {
        s_shutdown_test.state = TEST_IDLE;
        (void)pthread_cond_broadcast(&s_shutdown_test.changed);
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        return;
    }
    cc_safe_strcpy(path, sizeof(path), s_shutdown_test.path);
    rotation = s_shutdown_test.rotation;
    s_shutdown_test.state = TEST_SHOWING;
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);

    char temporary[64] = {0};
    const int streaming = stream_uses_usb();
    int success = !streaming &&
                  show_shutdown_image_for_test(config, path, rotation,
                                               temporary, sizeof(temporary));
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    s_shutdown_test.result = streaming ? SHUTDOWN_TEST_STREAMING :
                            success ? SHUTDOWN_TEST_SHOWN : SHUTDOWN_TEST_FAILED;
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);

    if (success)
    {
        struct timespec end;
        if (clock_gettime(CLOCK_MONOTONIC, &end) == 0)
        {
            end.tv_sec += 5;
            while (!cc_is_stopping() && clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
                                               &end, NULL) == EINTR)
            {
            }
        }
    }
    if (temporary[0])
        unlink(temporary);
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    s_shutdown_test.state = TEST_IDLE;
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
    restore_native_gif_after_test();
    if (success)
        stream_invalidate_frame();
}

void shutdown_test_wait_for_render(const struct timespec *deadline)
{
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    while (!cc_is_stopping() && !daemon_reload_pending() && s_shutdown_test.state != TEST_QUEUED)
    {
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            break;
        if (deadline->tv_sec < now.tv_sec ||
            (deadline->tv_sec == now.tv_sec && deadline->tv_nsec <= now.tv_nsec))
            break;
        /* Poll signals at most once a second: condvar waits need not return on SIGHUP. */
        struct timespec next = {now.tv_sec + 1, now.tv_nsec};
        if (deadline->tv_sec < next.tv_sec ||
            (deadline->tv_sec == next.tv_sec && deadline->tv_nsec < next.tv_nsec))
            next = *deadline;
        int result = pthread_cond_timedwait(&s_shutdown_test.changed,
                                             &s_shutdown_test.mutex, &next);
        if (result != 0 && result != ETIMEDOUT)
            break;
    }
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
}
