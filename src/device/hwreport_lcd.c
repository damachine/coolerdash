/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <cairo/cairo.h>
#include <curl/curl.h>
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "hwreport_internal.h"

static volatile sig_atomic_t lcd_test_interrupted = 0;

static void lcd_test_signal_handler(int signum)
{
    (void)signum;
    lcd_test_interrupted = 1;
}

static ReportDevice *select_test_device(ReportContext *context,
                                        const HardwareReportOptions *options)
{
    if (context->device_count == 0)
        return NULL;

    if (options->device_uid && options->device_uid[0] != '\0')
    {
        for (size_t i = 0; i < context->device_count; i++)
        {
            if (strcmp(context->devices[i].uid, options->device_uid) == 0 ||
                strcmp(context->devices[i].report_id,
                       options->device_uid) == 0)
                return &context->devices[i];
        }
        return NULL;
    }

    if (context->device_count == 1)
        return &context->devices[0];

    if (!isatty(STDIN_FILENO))
        return NULL;

    printf("\nSelect the LCD device to test:\n");
    for (size_t i = 0; i < context->device_count; i++)
        printf("  %zu) %s\n", i + 1,
               context->devices[i].name[0] ? context->devices[i].name
                                           : context->devices[i].report_id);
    printf("Selection [1-%zu]: ", context->device_count);
    fflush(stdout);

    char input[32];
    if (!fgets(input, sizeof(input), stdin))
        return NULL;
    char *end = NULL;
    unsigned long selected = strtoul(input, &end, 10);
    if (end == input || selected == 0 || selected > context->device_count)
        return NULL;
    return &context->devices[selected - 1];
}

static int another_coolerdash_process_exists(void)
{
#ifdef HARDWARE_REPORT_TESTING
    /* Integration tests use an isolated mock API while the developer's real
     * CoolerDash service may be running in the host PID namespace. */
    const char *test_mode = getenv("COOLERDASH_REPORT_TESTING");
    if (test_mode && strcmp(test_mode, "1") == 0)
        return 0;
#endif

    DIR *proc = opendir("/proc");
    if (!proc)
        return 0;

    const pid_t self = getpid();
    const struct dirent *entry;
    while ((entry = readdir(proc)) != NULL)
    {
        if (!report_string_is_uint(entry->d_name))
            continue;
        pid_t pid = (pid_t)strtol(entry->d_name, NULL, 10);
        if (pid == self)
            continue;

        char path[128];
        int written = snprintf(path, sizeof(path), "/proc/%s/comm",
                               entry->d_name);
        if (written < 0 || (size_t)written >= sizeof(path))
            continue;

        char comm[128];
        if (report_read_small_file(path, comm, sizeof(comm)) &&
            strcmp(comm, "coolerdash") == 0)
        {
            closedir(proc);
            return 1;
        }
    }
    closedir(proc);
    return 0;
}

static int build_device_path(const char *uid, const char *suffix,
                             char *path, size_t path_size)
{
    CURL *curl = curl_easy_init();
    if (!curl)
        return 0;
    char *escaped = curl_easy_escape(curl, uid, 0);
    if (!escaped)
    {
        curl_easy_cleanup(curl);
        return 0;
    }
    int written = snprintf(path, path_size, "/devices/%s%s", escaped, suffix);
    curl_free(escaped);
    curl_easy_cleanup(curl);
    return written > 0 && (size_t)written < path_size;
}

static json_t *get_current_lcd_settings(ReportContext *context,
                                        const ReportDevice *device)
{
    char path[512];
    if (!build_device_path(device->uid, "/settings", path, sizeof(path)))
        return NULL;
    json_t *root = report_get_json_endpoint(
        context, path, "Unable to read current LCD settings for the test");
    if (!root)
        return NULL;

    const json_t *settings = json_object_get(root, "settings");
    json_t *snapshot = NULL;
    if (json_is_array(settings))
    {
        size_t index;
        json_t *setting;
        json_array_foreach(settings, index, setting)
        {
            const char *channel = report_json_string_or_null(setting, "channel_name");
            const json_t *lcd = json_object_get(setting, "lcd");
            if (channel && strcmp(channel, device->channel) == 0 &&
                json_is_object(lcd))
            {
                snapshot = json_deep_copy(lcd);
                break;
            }
        }
    }
    json_decref(root);
    return snapshot;
}

static int put_lcd_settings(const ReportContext *context,
                            const ReportDevice *device,
                            const json_t *settings)
{
    CURL *curl = curl_easy_init();
    if (!curl)
        return 0;
    char *escaped_uid = curl_easy_escape(curl, device->uid, 0);
    char *escaped_channel = curl_easy_escape(curl, device->channel, 0);
    if (!escaped_uid || !escaped_channel)
    {
        if (escaped_uid)
            curl_free(escaped_uid);
        if (escaped_channel)
            curl_free(escaped_channel);
        curl_easy_cleanup(curl);
        return 0;
    }

    char path[768];
    int written = snprintf(path, sizeof(path),
                           "/devices/%s/settings/%s/lcd",
                           escaped_uid, escaped_channel);
    curl_free(escaped_uid);
    curl_free(escaped_channel);
    curl_easy_cleanup(curl);
    if (written < 0 || (size_t)written >= sizeof(path))
        return 0;

    char *body = json_dumps(settings, JSON_COMPACT);
    if (!body)
        return 0;

    ReportBuffer response;
    if (!report_buffer_init(&response, 1024))
    {
        free(body);
        return 0;
    }
    long code = 0;
    int ok = report_http_request(context->config, "PUT", path, body,
                          "Content-Type: application/json", &response, &code);
    report_buffer_free(&response);
    free(body);
    return ok && (code == 200 || code == 204);
}

static int create_lcd_test_image(const char *path, int width, int height)
{
    cairo_surface_t *surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS)
    {
        cairo_surface_destroy(surface);
        return 0;
    }
    cairo_t *cr = cairo_create(surface);
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS)
    {
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        return 0;
    }

    const double half_width = width / 2.0;
    const double half_height = height / 2.0;
    const double colors[4][3] = {
        {0.85, 0.10, 0.10}, {0.10, 0.65, 0.15},
        {0.10, 0.25, 0.85}, {0.95, 0.75, 0.05}};
    for (int row = 0; row < 2; row++)
    {
        for (int column = 0; column < 2; column++)
        {
            int color = row * 2 + column;
            cairo_set_source_rgb(cr, colors[color][0],
                                 colors[color][1], colors[color][2]);
            cairo_rectangle(cr, column * half_width, row * half_height,
                            half_width, half_height);
            cairo_fill(cr);
        }
    }

    double border = (width < height ? width : height) * 0.025;
    if (border < 3.0)
        border = 3.0;
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_set_line_width(cr, border);
    cairo_rectangle(cr, border / 2.0, border / 2.0,
                    width - border, height - border);
    cairo_stroke(cr);

    const double center_x = width / 2.0;
    const double center_y = height / 2.0;
    const double base_radius = (width < height ? width : height) / 2.0;
    const double guide_ratios[] = {0.98, 0.94, 0.90};
    const double guide_colors[][3] = {
        {0.0, 1.0, 1.0}, {1.0, 1.0, 0.0}, {1.0, 0.0, 1.0}};
    cairo_set_line_width(cr, border * 0.35);
    for (size_t i = 0; i < 3; i++)
    {
        cairo_set_source_rgb(cr, guide_colors[i][0], guide_colors[i][1],
                             guide_colors[i][2]);
        cairo_arc(cr, center_x, center_y, base_radius * guide_ratios[i],
                  0.0, 2.0 * 3.14159265358979323846);
        cairo_stroke(cr);
    }

    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_set_line_width(cr, border * 0.25);
    cairo_move_to(cr, center_x - base_radius * 0.12, center_y);
    cairo_line_to(cr, center_x + base_radius * 0.12, center_y);
    cairo_move_to(cr, center_x, center_y - base_radius * 0.12);
    cairo_line_to(cr, center_x, center_y + base_radius * 0.12);
    cairo_stroke(cr);

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, (width < height ? width : height) * 0.09);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    char label[128];
    snprintf(label, sizeof(label), "CoolerDash %dx%d", width, height);
    cairo_text_extents_t extents;
    cairo_text_extents(cr, label, &extents);
    cairo_move_to(cr, (width - extents.width) / 2.0 - extents.x_bearing,
                  height * 0.68 - extents.y_bearing);
    cairo_show_text(cr, label);

    cairo_surface_flush(surface);
    cairo_status_t status = cairo_surface_write_to_png(surface, path);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    if (status != CAIRO_STATUS_SUCCESS)
        return 0;
    return chmod(path, 0644) == 0;
}

void report_set_test_status(json_t *test, const char *status,
                            const char *reason)
{
    json_object_set_new(test, "status", json_string(status));
    if (reason)
        json_object_set_new(test, "reason", json_string(reason));
}

static void record_lcd_geometry_observations(json_t *test)
{
    char input[32];

    printf("\nWhat is the physically visible LCD shape?\n");
    printf("  1) Circular\n");
    printf("  2) Square or rectangular\n");
    printf("  3) Rounded square\n");
    printf("  4) Unsure\n");
    printf("Selection [1-4]: ");
    fflush(stdout);
    if (!fgets(input, sizeof(input), stdin) || lcd_test_interrupted)
        return;
    const char *shape = "unknown";
    if (input[0] == '1')
        shape = "circular";
    else if (input[0] == '2')
        shape = "rectangular";
    else if (input[0] == '3')
        shape = "rounded_square";
    json_object_set_new(test, "observed_shape", json_string(shape));

    printf("\nWhich colored circle is the largest one fully visible?\n");
    printf("  1) Cyan (98%%)\n");
    printf("  2) Yellow (94%%)\n");
    printf("  3) Magenta (90%%)\n");
    printf("  4) None or unsure\n");
    printf("Selection [1-4]: ");
    fflush(stdout);
    if (!fgets(input, sizeof(input), stdin) || lcd_test_interrupted)
        return;
    double ratio = 0.0;
    if (input[0] == '1')
        ratio = 0.98;
    else if (input[0] == '2')
        ratio = 0.94;
    else if (input[0] == '3')
        ratio = 0.90;
    if (ratio > 0.0)
        json_object_set_new(test, "largest_visible_circle_ratio",
                            json_real(ratio));

    printf("\nIs the white center cross centered in the visible panel?\n");
    printf("  1) Yes\n");
    printf("  2) No\n");
    printf("  3) Unsure\n");
    printf("Selection [1-3]: ");
    fflush(stdout);
    if (!fgets(input, sizeof(input), stdin) || lcd_test_interrupted)
        return;
    const char *centering = "unknown";
    if (input[0] == '1')
        centering = "centered";
    else if (input[0] == '2')
        centering = "off_center";
    json_object_set_new(test, "observed_centering", json_string(centering));
}

json_t *report_run_optional_lcd_test(
    ReportContext *context, const HardwareReportOptions *options)
{
    json_t *test = json_object();
    json_object_set_new(test, "requested", json_true());

    if (!isatty(STDIN_FILENO))
    {
        report_set_test_status(test, "skipped", "interactive terminal required");
        return test;
    }
    if (another_coolerdash_process_exists())
    {
        report_set_test_status(test, "skipped",
                        "another CoolerDash process is running");
        return test;
    }

    ReportDevice *device = select_test_device(context, options);
    if (!device)
    {
        report_set_test_status(test, "skipped",
                        "no unique LCD device was selected");
        return test;
    }
    json_object_set_new(test, "device", json_string(device->report_id));
    if (device->width <= 0 || device->height <= 0 ||
        device->channel[0] == '\0')
    {
        report_set_test_status(test, "skipped",
                        "device has no usable LCD metadata");
        return test;
    }
    json_object_set_new(test, "image_width", json_integer(device->width));
    json_object_set_new(test, "image_height", json_integer(device->height));
    json_object_set_new(test, "applied_orientation", json_integer(0));
    json_t *snapshot = get_current_lcd_settings(context, device);
    if (!snapshot)
    {
        report_set_test_status(test, "skipped",
                        "current LCD settings could not be saved");
        return test;
    }

    printf("\nThe optional test changes only the selected LCD image.\n");
    printf("Current LCD settings will be restored afterwards.\n");
    printf("Type TEST to continue: ");
    fflush(stdout);
    char input[32];
    if (!fgets(input, sizeof(input), stdin))
    {
        json_decref(snapshot);
        report_set_test_status(test, "cancelled", "confirmation was not provided");
        return test;
    }
    report_trim_line(input);
    if (strcmp(input, "TEST") != 0)
    {
        json_decref(snapshot);
        report_set_test_status(test, "cancelled", "confirmation was not provided");
        return test;
    }

    char image_dir[] = "/tmp/coolerdash-hardware-report-XXXXXX";
    if (!mkdtemp(image_dir))
    {
        json_decref(snapshot);
        report_set_test_status(test, "failed", "test image directory could not be created");
        return test;
    }
    char image_path[sizeof(image_dir) + sizeof("/test.png") - 1];
    snprintf(image_path, sizeof(image_path), "%s/test.png", image_dir);
    if (!create_lcd_test_image(image_path, device->width, device->height) ||
        chmod(image_dir, 0755) != 0)
    {
        unlink(image_path);
        rmdir(image_dir);
        json_decref(snapshot);
        report_set_test_status(test, "failed", "test image could not be created");
        return test;
    }

    json_t *test_settings = json_object();
    json_object_set_new(test_settings, "mode", json_string("image"));
    json_object_set_new(test_settings, "image_file_processed",
                        json_string(image_path));
    json_object_set_new(test_settings, "brightness",
                        json_integer(context->config->lcd_brightness));
    json_object_set_new(test_settings, "orientation",
                        json_integer(0));
    json_object_set_new(test_settings, "colors", json_array());

    struct sigaction action;
    struct sigaction old_int;
    struct sigaction old_term;
    memset(&action, 0, sizeof(action));
    action.sa_handler = lcd_test_signal_handler;
    sigemptyset(&action.sa_mask);
    lcd_test_interrupted = 0;
    const int int_ready = sigaction(SIGINT, &action, &old_int) == 0;
    if (!int_ready || sigaction(SIGTERM, &action, &old_term) != 0)
    {
        if (int_ready)
            sigaction(SIGINT, &old_int, NULL);
        json_decref(test_settings);
        json_decref(snapshot);
        unlink(image_path);
        rmdir(image_dir);
        report_set_test_status(test, "failed", "signal handlers could not be installed");
        return test;
    }

    int uploaded = !lcd_test_interrupted && put_lcd_settings(context, device, test_settings);
    json_decref(test_settings);
    if (uploaded && !lcd_test_interrupted)
    {
        printf("\nHow does the test image look?\n");
        printf("  1) Correct\n");
        printf("  2) Rotated\n");
        printf("  3) Distorted or incorrectly scaled\n");
        printf("  4) Not visible\n");
        printf("Selection [1-4]: ");
        fflush(stdout);
        if (fgets(input, sizeof(input), stdin))
        {
            switch (input[0])
            {
            case '1':
                json_object_set_new(test, "result", json_string("correct"));
                break;
            case '2':
                json_object_set_new(test, "result", json_string("rotated"));
                break;
            case '3':
                json_object_set_new(test, "result",
                                    json_string("distorted_or_scaled"));
                break;
            case '4':
                json_object_set_new(test, "result", json_string("not_visible"));
                break;
            default:
                json_object_set_new(test, "result", json_string("unknown"));
                break;
            }
            if (!lcd_test_interrupted && input[0] >= '1' && input[0] <= '3')
                record_lcd_geometry_observations(test);
        }
    }

    int restored = put_lcd_settings(context, device, snapshot);
    json_decref(snapshot);
    unlink(image_path);
    rmdir(image_dir);
    sigaction(SIGINT, &old_int, NULL);
    sigaction(SIGTERM, &old_term, NULL);

    json_object_set_new(test, "restored", json_boolean(restored));
    if (!restored)
    {
        fprintf(stderr,
                "Warning: LCD settings could not be restored. Restart "
                "CoolerControl/CoolerDash.\n");
        report_set_test_status(test, "failed", "LCD settings restore failed");
    }
    else if (lcd_test_interrupted)
    {
        report_set_test_status(test, "cancelled", "test interrupted");
    }
    else if (!uploaded)
    {
        report_set_test_status(test, "failed", "test image upload failed");
    }
    else
    {
        report_set_test_status(test, "completed", NULL);
    }
    return test;
}
