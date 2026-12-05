/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "hwreport_internal.h"

int report_string_is_uint(const char *value)
{
    if (!value || value[0] == '\0')
        return 0;
    for (size_t i = 0; value[i] != '\0'; i++)
    {
        if (!isdigit((unsigned char)value[i]))
            return 0;
    }
    return 1;
}

void report_add_warning(ReportContext *context, const char *message)
{
    if (!context || !context->warnings || !message)
        return;
    json_array_append_new(context->warnings, json_string(message));
}

static uid_t report_invoking_uid(uid_t real_uid, uid_t effective_uid,
                                 const char *sudo_uid)
{
    if (effective_uid != 0 || !sudo_uid || !report_string_is_uint(sudo_uid))
        return real_uid;

    errno = 0;
    unsigned long parsed = strtoul(sudo_uid, NULL, 10);
    return errno == 0 && parsed <= (unsigned long)(uid_t)-1
               ? (uid_t)parsed
               : real_uid;
}

static int resolve_default_output_dir(char *buffer, size_t buffer_size,
                                      uid_t real_uid, uid_t effective_uid,
                                      const char *sudo_uid)
{
    if (!buffer || buffer_size == 0)
        return 0;

    const struct passwd *entry = getpwuid(
        report_invoking_uid(real_uid, effective_uid, sudo_uid));
    if (!entry || !entry->pw_dir || entry->pw_dir[0] != '/')
        return 0;

    int written = snprintf(buffer, buffer_size, "%s", entry->pw_dir);
    return written > 0 && (size_t)written < buffer_size;
}

int hardware_report_default_output_dir(char *buffer, size_t buffer_size)
{
    return resolve_default_output_dir(buffer, buffer_size, getuid(), geteuid(),
                                      getenv("SUDO_UID"));
}

#ifdef HARDWARE_REPORT_TESTING
int hardware_report_default_output_dir_for_test(
    char *buffer, size_t buffer_size, uid_t real_uid, uid_t effective_uid,
    const char *sudo_uid)
{
    return resolve_default_output_dir(buffer, buffer_size, real_uid,
                                      effective_uid, sudo_uid);
}
#endif

static json_t *collect_display_config(const Config *config)
{
    json_t *display = json_object();
    json_object_set_new(display, "mode", json_string(config->display_mode));
    json_object_set_new(display, "width",
                        json_integer(config->display_width));
    json_object_set_new(display, "height",
                        json_integer(config->display_height));
    json_object_set_new(display, "brightness",
                        json_integer(config->lcd_brightness));
    json_object_set_new(display, "orientation",
                        json_integer(config->display_rotation));
    json_object_set_new(display, "refresh_interval",
                        json_real(config->display_refresh_interval));
    json_object_set_new(display, "content_scale_factor",
                        json_real(config->display_content_scale_factor));
    json_object_set_new(display, "background_image_scale_factor",
                        json_real(config->background_image_scale_factor));
    return display;
}

static void make_timestamp(char *iso, size_t iso_size,
                           char *filename, size_t filename_size)
{
    time_t now = time(NULL);
    struct tm utc;
    if (!gmtime_r(&now, &utc))
    {
        snprintf(iso, iso_size, "unknown");
        snprintf(filename, filename_size, "%ld", (long)now);
        return;
    }
    strftime(iso, iso_size, "%Y-%m-%dT%H:%M:%SZ", &utc);
    strftime(filename, filename_size, "%Y%m%d-%H%M%S", &utc);
}

int run_hardware_report(const Config *config,
                        const HardwareReportOptions *options,
                        const char *coolerdash_version)
{
    if (!config || !options || !coolerdash_version)
        return 0;

    ReportContext context;
    memset(&context, 0, sizeof(context));
    context.config = config;
    context.options = options;
    json_t *root = json_object();
    context.warnings = json_array();
    if (!root || !context.warnings)
    {
        if (root)
            json_decref(root);
        if (context.warnings)
            json_decref(context.warnings);
        return 0;
    }

    if (!hardware_report_default_output_dir(context.home_dir,
                                            sizeof(context.home_dir)))
        context.home_dir[0] = '\0';
    report_add_secret(&context, context.home_dir);
    report_add_secret(&context, config->access_token);
    report_add_secret(&context, config->daemon_address);

    uid_t invoking_uid = report_invoking_uid(getuid(), geteuid(), getenv("SUDO_UID"));
    const struct passwd *invoking_user = getpwuid(invoking_uid);
    if (invoking_user)
        report_add_secret(&context, invoking_user->pw_name);

    char generated_at[64];
    char file_timestamp[64];
    make_timestamp(generated_at, sizeof(generated_at),
                   file_timestamp, sizeof(file_timestamp));
    json_object_set_new(root, "schema_version",
                        json_integer(REPORT_SCHEMA_VERSION));
    json_object_set_new(root, "generated_at",
                        json_string(generated_at));
    json_object_set_new(root, "coolerdash_version",
                        json_string(coolerdash_version));
    json_object_set_new(root, "system",
                        report_collect_system_info(&context));
    json_object_set_new(root, "display_configuration",
                        collect_display_config(config));

    json_t *coolercontrol = json_object();
    json_t *health = report_get_json_endpoint(
        &context, "/health", "Unable to collect CoolerControl health data");
    if (health)
    {
        json_object_set_new(coolercontrol, "health", report_sanitize_health(health));
        json_decref(health);
    }
    else
    {
        json_object_set_new(coolercontrol, "health", json_object());
    }

    json_t *raw_devices = report_get_json_endpoint(
        &context, "/devices", "Unable to collect CoolerControl device data");
    if (raw_devices)
    {
        json_object_set_new(coolercontrol, "devices",
                            report_collect_devices(&context, raw_devices));
        json_decref(raw_devices);
    }
    else
    {
        json_object_set_new(coolercontrol, "devices", json_array());
    }

    json_object_set_new(root, "liquidctl",
                        report_collect_liquidctl(&context));
    json_object_set_new(root, "usb_devices",
                        report_collect_usb_devices(&context));
    json_object_set_new(coolercontrol, "filtered_logs",
                        report_collect_filtered_logs(&context));
    json_object_set_new(root, "coolercontrol", coolercontrol);

    if (options->test_lcd)
        json_object_set_new(root, "lcd_test",
                            report_run_optional_lcd_test(&context, options));
    else
    {
        json_t *test = json_object();
        json_object_set_new(test, "requested", json_false());
        report_set_test_status(test, "not_requested", NULL);
        json_object_set_new(root, "lcd_test", test);
    }

    json_t *collection = json_object();
    json_object_set_new(collection, "warnings", context.warnings);
    context.warnings = NULL;
    json_object_set_new(root, "collection", collection);
    if (!report_redact_json_strings(&context, root))
    {
        fprintf(stderr, "Error: could not sanitize hardware report\n");
        json_decref(root);
        report_free_secrets(&context);
        return 0;
    }

    const char *output_dir = options->output_dir;
    if (!output_dir || output_dir[0] == '\0')
        output_dir = context.home_dir;
    if (!report_validate_output_directory(output_dir))
    {
        fprintf(stderr, "Error: report output directory is not writable: %s\n",
                output_dir && output_dir[0] ? output_dir : "(unknown)");
        json_decref(root);
        report_free_secrets(&context);
        return 0;
    }

    char json_path[HARDWARE_REPORT_PATH_SIZE];
    char markdown_path[HARDWARE_REPORT_PATH_SIZE];
    int json_written = snprintf(
        json_path, sizeof(json_path), "%s/coolerdash-hardware-report-%s.json",
        output_dir, file_timestamp);
    int markdown_written = snprintf(
        markdown_path, sizeof(markdown_path),
        "%s/coolerdash-hardware-report-%s.md",
        output_dir, file_timestamp);
    if (json_written < 0 || (size_t)json_written >= sizeof(json_path) ||
        markdown_written < 0 ||
        (size_t)markdown_written >= sizeof(markdown_path))
    {
        fprintf(stderr, "Error: report output path is too long\n");
        json_decref(root);
        report_free_secrets(&context);
        return 0;
    }

    char *json_output =
        json_dumps(root, JSON_INDENT(2) | JSON_SORT_KEYS);
    char *markdown_output = report_render_markdown(root);
    if (!json_output || !markdown_output)
    {
        free(json_output);
        free(markdown_output);
        json_decref(root);
        report_free_secrets(&context);
        return 0;
    }

    int json_ok = report_write_atomic_file(json_path, json_output,
                                    strlen(json_output));
    int markdown_ok = report_write_atomic_file(markdown_path, markdown_output,
                                        strlen(markdown_output));
    free(json_output);
    free(markdown_output);
    json_decref(root);
    report_free_secrets(&context);

    if (!json_ok || !markdown_ok)
    {
        fprintf(stderr, "Error: could not write both report files\n");
        return 0;
    }

    printf("\nHardware report created locally:\n");
    printf("  JSON: %s\n", json_path);
    printf("  Markdown: %s\n", markdown_path);
    printf("Review both files before attaching them to a GitHub issue.\n");
    return 1;
}
