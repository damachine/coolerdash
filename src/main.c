/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/**
 * @brief Daemon entry point: signal handling, version, main loop.
 */

// Define POSIX constants
#define _POSIX_C_SOURCE 200112L
#define _XOPEN_SOURCE 700

// Include necessary headers
// cppcheck-suppress-begin missingIncludeSystem
#include <errno.h>
#include <fcntl.h>
#include <jansson.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <curl/curl.h>
#include <time.h>
#include <unistd.h>
// cppcheck-suppress-end missingIncludeSystem

// Include project headers
#include "cli.h"
#include "device/config.h"
#include "device/hwreport.h"
#include "device/images.h"
#include "mods/display.h"
#include "mods/layout.h"
#include "mods/shutdown.h"
#include "mods/shutdown_test.h"
#include "mods/stream.h"
#include "srv/cc_conf.h"
#include "srv/cc_main.h"
#include "srv/cc_sensor.h"
#include "srv/device_info.h"
#include "srv/plugin_api.h"
#include "srv/plugin_http.h"
#include "srv/update.h"

// Security and performance constants
#define COOLERDASH_LOCK_NAME ".coolerdash.lock"
#define PLUGIN_HTTP_PORT 11989
#ifndef COOLERDASH_VERSION
#define COOLERDASH_VERSION "unknown"
#endif

static volatile sig_atomic_t running = 1;
static volatile sig_atomic_t reload_config = 0;

static int daemon_running(void)
{
    return __atomic_load_n(&running, __ATOMIC_RELAXED);
}

static const char *s_config_path = NULL;
static char s_display_mode_override[16] = {0};
static int s_instance_fd = -1;
static char s_instance_lock_path[CONFIG_MAX_PATH_LEN] = {0};

int verbose_logging = 0;

const Config *g_config_ptr = NULL;

/**
 * @brief Detect if started by CoolerControl plugin system.
 */
static int is_started_as_plugin(void)
{
    const char *invocation_id = getenv("INVOCATION_ID");
    return (invocation_id && invocation_id[0]) ? 1 : 0;
}

/** @brief Log display dimensions and refresh interval. */
static void show_system_diagnostics(const Config *config, int api_width,
                                    int api_height)
{
    if (!config)
        return;
    if (api_width > 0 && api_height > 0)
    {
        if (api_width != config->display_width ||
            api_height != config->display_height)
        {
            log_message(LOG_STATUS, "Display configuration: (%dx%d pixels)",
                        config->display_width, config->display_height);
            log_message(LOG_WARNING,
                        "API reports different dimensions: (%dx%d pixels)", api_width,
                        api_height);
        }
        else
        {
            log_message(LOG_STATUS,
                        "Display configuration: (%dx%d pixels) (Device confirmed)",
                        config->display_width, config->display_height);
        }
    }
    else
    {
        log_message(LOG_STATUS,
                    "Display configuration: (%dx%d pixels) (Device confirmed)",
                    config->display_width, config->display_height);
    }

    log_message(LOG_STATUS, "Refresh interval: %.2f seconds",
                config->display_refresh_interval);
}

static int acquire_single_instance(const char *runtime_dir)
{
    if (!runtime_dir || runtime_dir[0] == '\0')
        return 0;

    int written = snprintf(s_instance_lock_path, sizeof(s_instance_lock_path),
                           "%s/%s", runtime_dir, COOLERDASH_LOCK_NAME);
    if (written < 0 || (size_t)written >= sizeof(s_instance_lock_path))
    {
        log_message(LOG_ERROR, "Instance lock path is too long");
        return 0;
    }

    int fd = open(s_instance_lock_path, O_RDWR | O_CREAT, 0600);
    if (fd == -1)
    {
        log_message(LOG_ERROR, "Failed to open %s: %s",
                    s_instance_lock_path, strerror(errno));
        return 0;
    }

    if (fcntl(fd, F_SETFD, FD_CLOEXEC) == -1)
    {
        log_message(LOG_ERROR, "Failed to protect %s: %s",
                    s_instance_lock_path, strerror(errno));
        close(fd);
        return 0;
    }

    struct flock lock = {
        .l_type = F_WRLCK,
        .l_whence = SEEK_SET,
        .l_start = 0,
        .l_len = 0,
    };
    if (fcntl(fd, F_SETLK, &lock) != 0)
    {
        if (fcntl(fd, F_GETLK, &lock) == 0 && lock.l_pid > 1)
            log_message(LOG_ERROR,
                        "CoolerDash is already running (PID %ld)",
                        (long)lock.l_pid);
        else
            log_message(LOG_ERROR, "CoolerDash is already running");
        close(fd);
        return 0;
    }

    s_instance_fd = fd;
    return 1;
}

static void release_single_instance(void)
{
    if (s_instance_fd >= 0)
    {
        close(s_instance_fd);
        s_instance_fd = -1;
    }
}

/** @brief Async-signal-safe shutdown handler. */
static void handle_shutdown_signal(int signum)
{
    int saved_errno = errno;
    __atomic_store_n(&running, 0, __ATOMIC_RELAXED);

    static const char term_msg[] =
        "Received SIGTERM - initiating graceful shutdown\n";
    static const char int_msg[] =
        "Received SIGINT - initiating graceful shutdown\n";
    static const char quit_msg[] =
        "Received SIGQUIT - initiating graceful shutdown\n";
    static const char unknown_msg[] = "Received signal - initiating shutdown\n";

    const char *msg;
    size_t msg_len;

    switch (signum)
    {
    case SIGTERM:
        msg = term_msg;
        msg_len = sizeof(term_msg) - 1;
        break;
    case SIGINT:
        msg = int_msg;
        msg_len = sizeof(int_msg) - 1;
        break;
    case SIGQUIT:
        msg = quit_msg;
        msg_len = sizeof(quit_msg) - 1;
        break;
    default:
        msg = unknown_msg;
        msg_len = sizeof(unknown_msg) - 1;
        break;
    }

    ssize_t written = write(STDERR_FILENO, msg, msg_len);
    (void)written;
    errno = saved_errno;
}

/** @brief SIGHUP handler — sets reload flag. */
static void handle_reload_signal(int signum)
{
    (void)signum;
    static const char msg[] = "Received SIGHUP - scheduling config reload\n";
    ssize_t written = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)written;
    reload_config = 1;
}

/** @brief Install signal handlers for SIGTERM/SIGINT/SIGQUIT/SIGHUP. */
static void setup_enhanced_signal_handlers(void)
{
    struct sigaction sa;
    sigset_t signal_mask;

    // Initialize signal action structure with enhanced settings
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_shutdown_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART; // Restart interrupted system calls

    // Install handlers for graceful shutdown signals
    if (sigaction(SIGTERM, &sa, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGTERM handler: %s",
                    strerror(errno));
    }

    if (sigaction(SIGINT, &sa, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGINT handler: %s",
                    strerror(errno));
    }

    if (sigaction(SIGQUIT, &sa, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGQUIT handler: %s",
                    strerror(errno));
    }

    // Install SIGHUP handler for config reload
    struct sigaction sa_reload;
    memset(&sa_reload, 0, sizeof(sa_reload));
    sa_reload.sa_handler = handle_reload_signal;
    sigemptyset(&sa_reload.sa_mask);
    sa_reload.sa_flags = SA_RESTART;

    if (sigaction(SIGHUP, &sa_reload, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGHUP handler: %s",
                    strerror(errno));
    }

    sigemptyset(&signal_mask);
    sigaddset(&signal_mask, SIGTERM);
    sigaddset(&signal_mask, SIGINT);
    sigaddset(&signal_mask, SIGQUIT);
    sigaddset(&signal_mask, SIGHUP);

    int rc = pthread_sigmask(SIG_UNBLOCK, &signal_mask, NULL);
    if (rc != 0)
        log_message(LOG_ERROR, "Failed to unblock daemon signals: %s",
                    strerror(rc));

    /* A nonblocking CoolerControl open can request a token-redaction lease break. */
    sa.sa_handler = SIG_IGN;
    if (sigaction(SIGIO, &sa, NULL) != 0)
        log_message(LOG_ERROR, "Failed to ignore file lease notifications: %s", strerror(errno));

    sigemptyset(&signal_mask);
    sigaddset(&signal_mask, SIGPIPE);
    rc = pthread_sigmask(SIG_BLOCK, &signal_mask, NULL);
    if (rc != 0)
        log_message(LOG_ERROR, "Failed to block SIGPIPE: %s", strerror(rc));
}

static void apply_display_mode_override(Config *config)
{
    const char *mode = s_display_mode_override;
    if (!mode[0])
        return;

    if (strcmp(config->sensor_slot_1, "cpu") == 0)
    {
        if ((strcmp(mode, "split") == 0 || strcmp(mode, "circle") == 0) &&
            strcmp(config->display_mode, "dual") == 0 &&
            strcmp(config->sensor_slot_2, "none") == 0 && strcmp(config->sensor_slot_3, "gpu") == 0)
        {
            cc_safe_strcpy(config->sensor_slot_2, sizeof(config->sensor_slot_2), "gpu");
            cc_safe_strcpy(config->sensor_slot_3, sizeof(config->sensor_slot_3), "none");
        }
        else if (strcmp(mode, "dual") == 0 && strcmp(config->display_mode, "split") == 0 &&
                 strcmp(config->sensor_slot_2, "gpu") == 0 && strcmp(config->sensor_slot_3, "none") == 0)
        {
            cc_safe_strcpy(config->sensor_slot_2, sizeof(config->sensor_slot_2), "none");
            cc_safe_strcpy(config->sensor_slot_3, sizeof(config->sensor_slot_3), "gpu");
        }
    }
    cc_safe_strcpy(config->display_mode, sizeof(config->display_mode), mode);
    config_set_builtin_elements(config);
    log_message(LOG_INFO, "Display mode overridden by CLI: %s", config->display_mode);
}

typedef struct
{
    json_t *devices;
    const json_t *lcd;
    StreamSource stream;
} PreparedDisplay;

static int prepare_display(const Config *config, PreparedDisplay *display)
{
    if (!daemon_running() || !config->access_token[0])
        return 0;

    display->devices = cc_fetch_devices(config, 0);
    if (!display->devices || !daemon_running())
        return 0;

    display->stream = stream_prepare(config);
    if (!daemon_running())
        return 0;
    display->lcd = cc_find_lcd_device(config, display->devices);

    return display->stream.profile || display->lcd;
}

static void cleanup_prepared_display(PreparedDisplay *display)
{
    stream_source_cleanup(&display->stream);
    json_decref(display->devices);
    *display = (PreparedDisplay){0};
}

static int prepare_activation(const Config *config, PreparedDisplay *display, int pending_token)
{
    if (pending_token < 0 || !prepare_display(config, display))
        return 0;
    /* Direct USB output only reads from CoolerControl. */
    return !pending_token ||
           ((display->stream.profile || cc_verify_lcd_write_access(config, display->lcd)) &&
            daemon_running() && commit_plugin_token(config, s_config_path));
}

static int activate_display(Config *config, PreparedDisplay *display)
{
    cc_set_device_cache(display->devices, display->lcd);
    cc_clear_cache_refresh();
    stream_start(config, &display->stream);
    if (!stream_selected())
    {
        if (!display->lcd)
            return 0;
        update_config_from_device(config);
    }
    return 1;
}

/** @brief Validate a reload before replacing live settings or credentials. */
static void reload_daemon_config(Config *config)
{
    log_message(LOG_STATUS, "SIGHUP received — reloading configuration...");

    Config next;
    int pending_token;
    if (load_plugin_config(&next, s_config_path, &pending_token) != 1 ||
        next.invalid_custom_layout || pending_token < 0)
    {
        log_message(LOG_WARNING, "Config reload: could not load usable settings; keeping the running configuration");
        return;
    }
    apply_display_mode_override(&next);

    PreparedDisplay display = {0};
    if (!prepare_activation(&next, &display, pending_token) || !daemon_running())
    {
        if (daemon_running())
            log_message(LOG_WARNING, "Config reload: could not verify or save the new settings; keeping the running configuration");
        cleanup_prepared_display(&display);
        return;
    }

    plugin_api_publish_config(config, 0);
    stream_stop();
    cleanup_sensor_curl_handle();
    if (!init_coolercontrol_session(&next))
    {
        plugin_api_publish_config(config, 1);
        cleanup_prepared_display(&display);
        return;
    }

    reset_display_state();
    *config = next;
    int success = activate_display(config, &display);
    cleanup_prepared_display(&display);
    device_info_update(config);
    plugin_api_refresh_image_action_key(s_config_path);
    plugin_api_publish_config(config, 1);

    if (success)
        log_message(LOG_STATUS, "Configuration reloaded successfully");
    else
        log_message(LOG_ERROR, "Config reload: released LCD could not be opened");
}

/** @brief Convert the configured display refresh interval to a timespec. */
static void set_render_interval(const Config *config, struct timespec *interval)
{
    const double seconds = config->display_refresh_interval;
    interval->tv_sec = (time_t)seconds;
    interval->tv_nsec = (long)((seconds - interval->tv_sec) * 1000000000.0);
}

static void refresh_device_cache_if_needed(Config *config, time_t *retry_after)
{
    struct timespec now;
    if (!cc_cache_refresh_pending() || clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
        now.tv_sec < *retry_after)
        return;
    *retry_after = now.tv_sec + 5;
    if (!cc_refresh_device_cache(config) || !daemon_running())
        return;

    cc_clear_cache_refresh();
    update_config_from_device(config);
    reset_display_state();
    device_info_update(config);
    register_shutdown_image(config);
}

/** @brief Main daemon loop: renders display on interval, handles SIGHUP. */
static int run_daemon(Config *config)
{
    if (!config)
    {
        log_message(LOG_ERROR, "Invalid configuration provided to daemon");
        return -1;
    }

    struct timespec interval;
    set_render_interval(config, &interval);

    struct timespec next_time;
    if (clock_gettime(CLOCK_MONOTONIC, &next_time) != 0)
    {
        log_message(LOG_ERROR, "Failed to get current time: %s", strerror(errno));
        return -1;
    }

    time_t next_cache_refresh = 0;
    while (daemon_running())
    {
        if (reload_config)
        {
            reload_config = 0;
            reload_daemon_config(config);

            set_render_interval(config, &interval);
        }

        if (!stream_selected())
            refresh_device_cache_if_needed(config, &next_cache_refresh);
        shutdown_test_process(config);
        if (!daemon_running())
            break;
        if (stream_selected())
        {
            const int was_active = stream_active_profile() != NULL;
            const int64_t deadline_us = stream_draw(config);
            if (was_active != (stream_active_profile() != NULL))
                device_info_update(config);
            if (deadline_us)
            {
                next_time.tv_sec = deadline_us / 1000000;
                next_time.tv_nsec = (deadline_us % 1000000) * 1000;
                shutdown_test_wait_for_render(&next_time, &reload_config);
                continue;
            }
        }
        else
            draw_display_image(config);

        next_time.tv_sec += interval.tv_sec;
        next_time.tv_nsec += interval.tv_nsec;
        if (next_time.tv_nsec >= 1000000000L)
        {
            next_time.tv_sec++;
            next_time.tv_nsec -= 1000000000L;
        }

        /* Drop missed ticks after a slow render or the five-second LCD test. */
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) == 0 &&
            (next_time.tv_sec < now.tv_sec ||
             (next_time.tv_sec == now.tv_sec && next_time.tv_nsec < now.tv_nsec)))
        {
            next_time = now;
        }

        const int64_t screen_deadline = layout_screen_deadline_us(config);
        if (screen_deadline > 0)
        {
            const struct timespec switch_time = {screen_deadline / 1000000,
                                                 (screen_deadline % 1000000) * 1000};
            if (switch_time.tv_sec < next_time.tv_sec ||
                (switch_time.tv_sec == next_time.tv_sec && switch_time.tv_nsec < next_time.tv_nsec))
                next_time = switch_time;
        }

        shutdown_test_wait_for_render(&next_time, &reload_config);
    }

    return 0;
}

/** @brief Check plugin dir is writable. */
static int verify_plugin_dir_permissions(const char *plugin_dir)
{
    if (!plugin_dir || !plugin_dir[0])
        return 1;

    if (access(plugin_dir, W_OK) != 0)
    {
        log_message(LOG_WARNING,
                    "Plugin directory not writable: %s (errno: %d) - Generated images may fail",
                    plugin_dir, errno);
        return 0;
    }

    log_message(LOG_INFO, "Plugin directory verified: %s", plugin_dir);
    return 1;
}

/** @brief Load config.json and check dir permissions. */
static int initialize_config_and_instance(const char *config_path, Config *config,
                                          int *pending_token)
{
    if (!load_plugin_config(config, config_path, pending_token))
        log_message(LOG_INFO, "Using hardcoded defaults (no usable config.json found)");

    log_message(LOG_INFO, "Running mode: %s",
                is_started_as_plugin() ? "CoolerControl plugin" : "standalone");

    if (!verify_plugin_dir_permissions(config->paths_images))
    {
        log_message(LOG_ERROR, "Failed to verify plugin directory permissions");
        return 0;
    }

    return 1;
}

/** @brief Verify the selected credential before activating it. */
static int initialize_coolercontrol_services(Config *config, int pending_token)
{
    PreparedDisplay display = {0};
    int ready = prepare_activation(config, &display, pending_token);
    if (!ready && pending_token && daemon_running())
    {
        log_message(LOG_WARNING, "Startup: pending token could not be activated; trying saved credentials");
        cleanup_prepared_display(&display);
        load_saved_plugin_token(config, s_config_path);
        ready = prepare_display(config, &display);
    }

    int success = ready && daemon_running() && init_coolercontrol_session(config) &&
                  activate_display(config, &display);
    cleanup_prepared_display(&display);
    if (!success && daemon_running())
    {
        log_message(LOG_ERROR, "CoolerControl session or LCD initialization failed");
        fprintf(stderr,
                "Check the CoolerControl connection to %s, the access token and LCD availability.\n",
                config->daemon_address);
    }
    return success;
}

/** @brief Fetch device info, validate sensors, log system state. */
static void initialize_device_info(Config *config)
{
    char device_uid[128] = {0};
    monitor_sensor_data_t temp_data = {0};
    char device_name[CONFIG_MAX_STRING_LEN] = {0};
    int api_screen_width = 0, api_screen_height = 0;

    if (!get_cached_lcd_device_data(config, device_uid, sizeof(device_uid),
                                    device_name, sizeof(device_name),
                                    &api_screen_width, &api_screen_height))
    {
        log_message(LOG_ERROR, "Could not retrieve device information");
        return;
    }

    const char *uid_display =
        (device_uid[0] != '\0') ? device_uid : "Unknown device UID";
    const char *name_display =
        (device_name[0] != '\0') ? device_name : "Unknown device";

    log_message(LOG_STATUS, "Device: %s [%s]", name_display, uid_display);

    if (!display_needs_sensor_data(config))
    {
        log_message(LOG_STATUS, "%s", display_uses_sensor_slots(config)
                     ? "Background-only mode: all sensor slots disabled"
                     : "Custom layout does not need sensor data");
    }
    else if (get_sensor_monitor_data(config, &temp_data))
    {
        if (temp_data.sensor_count > 0)
        {
            log_message(LOG_STATUS, "Sensor values successfully detected (%d sensors)",
                        temp_data.sensor_count);
        }
        else
        {
            log_message(LOG_WARNING,
                        "Sensor detection issues - no sensor values available");
        }
    }
    else if (daemon_running())
    {
        log_message(LOG_WARNING,
                    "Sensor detection issues - check CoolerControl connection");
    }

    if (daemon_running())
    {
        show_system_diagnostics(config, api_screen_width, api_screen_height);
        device_info_update(config);
    }
}

static void cleanup_daemon_curl(void)
{
    cleanup_sensor_curl_handle();
    reset_coolercontrol_session();
    curl_global_cleanup();
}

/** @brief Release daemon resources and log shutdown. */
static void perform_cleanup(void)
{
    log_message(LOG_INFO, "Daemon shutdown initiated");
    __atomic_store_n(&running, 0, __ATOMIC_RELAXED);
    shutdown_test_wake();
    plugin_http_server_join();
    shutdown_test_destroy();
    stream_stop();
    image_import_cleanup();
    cleanup_daemon_curl();
    log_message(LOG_INFO, "CoolerDash shutdown complete");
}

/** @brief Daemon entry point. */
int main(int argc, char **argv)
{
    CliOptions cli;
    cli_parse_arguments(argc, argv, COOLERDASH_VERSION, &cli);
    verbose_logging = cli.verbose;

    cc_safe_strcpy(s_display_mode_override, sizeof(s_display_mode_override),
                   cli.display_mode_override);

    log_message(LOG_STATUS, "CoolerDash v%s starting up...",
                COOLERDASH_VERSION);

    Config config = {0};
    int pending_token = 0;
    log_message(LOG_STATUS, "Loading configuration...");

    if (!cli.hardware_report)
    {
        setup_enhanced_signal_handlers();
        cc_set_running_check(daemon_running);
        s_config_path = find_plugin_config_path(cli.config_path);
        if (!initialize_config_and_instance(s_config_path, &config, &pending_token))
            return EXIT_FAILURE;
        if (!daemon_running())
            return EXIT_SUCCESS;

        if (!acquire_single_instance(config.paths_images))
            return EXIT_FAILURE;

        reset_update_status(COOLERDASH_VERSION);
        /* Start the separate worker before initializing libcurl in this process. */
        if (daemon_running())
            refresh_update_status_async(COOLERDASH_VERSION);
    }

    CURLcode curl_status = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (curl_status != CURLE_OK)
    {
        log_message(LOG_ERROR, "Failed to initialize libcurl: %s",
                    curl_easy_strerror(curl_status));
        release_single_instance();
        return EXIT_FAILURE;
    }

    if (cli.hardware_report)
    {
        int loaded =
            load_plugin_config_read_only(&config, cli.config_path);
        if (!loaded)
            log_message(LOG_INFO,
                        "Using hardcoded defaults (no config.json found)");
        int success = run_hardware_report(
            &config, &cli.report, COOLERDASH_VERSION);
        memset(config.access_token, 0, sizeof(config.access_token));
        curl_global_cleanup();
        return success ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    if (!shutdown_test_init())
    {
        cleanup_daemon_curl();
        release_single_instance();
        return EXIT_FAILURE;
    }

    apply_display_mode_override(&config);

    g_config_ptr = &config;

    log_message(LOG_STATUS, "Initializing CoolerControl session...");
    if (!initialize_coolercontrol_services(&config, pending_token))
    {
        shutdown_test_destroy();
        cleanup_daemon_curl();
        release_single_instance();
        return daemon_running() ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    int result = EXIT_SUCCESS;
    if (!daemon_running())
        goto cleanup;
    plugin_api_refresh_image_action_key(s_config_path);
    plugin_api_publish_config(&config, 1);
    plugin_http_server_start(PLUGIN_HTTP_PORT, daemon_running, plugin_api_handle_request);

    if (stream_selected())
    {
        device_info_update(&config);
    }
    else
    {
        log_message(LOG_STATUS, "CoolerDash initializing device cache...\n");
        initialize_device_info(&config);
    }

    if (!daemon_running())
        goto cleanup;
    if (!stream_selected())
        register_shutdown_image(&config);

    if (!daemon_running())
        goto cleanup;
    // Apply the initial display immediately, including generating the PNG
    // before CoolerControl tries to restore a saved image path.
    if (stream_selected())
    {
        stream_draw(&config);
        device_info_update(&config);
    }
    else
    {
        log_message(LOG_INFO, "Rendering initial display image...");
        draw_display_image(&config);
    }

    if (daemon_running())
    {
        log_message(LOG_STATUS, "Starting daemon");
        result = run_daemon(&config);
    }

cleanup:
    perform_cleanup();
    release_single_instance();
    return result;
}
