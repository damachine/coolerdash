/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "hwreport_internal.h"

static int append_format(ReportBuffer *buffer, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    va_list copy;
    va_copy(copy, arguments);
    int required = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (required < 0)
    {
        va_end(arguments);
        return 0;
    }

    char *formatted = malloc((size_t)required + 1);
    if (!formatted)
    {
        va_end(arguments);
        return 0;
    }
    vsnprintf(formatted, (size_t)required + 1, format, arguments);
    va_end(arguments);
    int result = report_buffer_append(buffer, formatted, (size_t)required);
    free(formatted);
    return result;
}

static const char *json_object_string(const json_t *object, const char *key,
                                      const char *fallback)
{
    const char *value = report_json_string_or_null(object, key);
    return value ? value : fallback;
}

static long long json_object_integer(const json_t *object, const char *key)
{
    const json_t *value = json_object_get(object, key);
    return json_is_integer(value) ? json_integer_value(value) : 0;
}

char *report_render_markdown(const json_t *root)
{
    ReportBuffer markdown;
    if (!report_buffer_init(&markdown, 8192))
        return NULL;

    const json_t *system = json_object_get(root, "system");
    const json_t *coolercontrol = json_object_get(root, "coolercontrol");
    const json_t *health = json_object_get(coolercontrol, "health");
    const json_t *details = json_object_get(health, "details");
    const json_t *devices = json_object_get(coolercontrol, "devices");
    const json_t *liquidctl = json_object_get(root, "liquidctl");
    const json_t *usb = json_object_get(root, "usb_devices");
    const json_t *test = json_object_get(root, "lcd_test");
    const json_t *collection = json_object_get(root, "collection");
    const json_t *warnings = json_object_get(collection, "warnings");

    append_format(&markdown,
                  "# CoolerDash Hardware Report\n\n"
                  "- Generated: %s\n"
                  "- CoolerDash: %s\n"
                  "- Distribution: %s\n"
                  "- Kernel: %s (%s)\n"
                  "- CoolerControl: %s\n"
                  "- liquidctl: %s\n\n",
                  json_object_string(root, "generated_at", "unknown"),
                  json_object_string(root, "coolerdash_version", "unknown"),
                  json_object_string(system, "distribution", "unknown"),
                  json_object_string(system, "kernel", "unknown"),
                  json_object_string(system, "architecture", "unknown"),
                  json_object_string(details, "version", "unavailable"),
                  json_object_string(liquidctl, "version", "unavailable"));

    append_format(&markdown, "## Detected LCD devices\n\n");
    if (!json_is_array(devices) || json_array_size(devices) == 0)
    {
        append_format(&markdown, "No Liquidctl/LCD device was detected.\n\n");
    }
    else
    {
        append_format(&markdown,
                      "| ID | Device | Type | Driver | LCD |\n"
                      "|---|---|---|---|---|\n");
        size_t index;
        json_t *device;
        json_array_foreach(devices, index, device)
        {
            const json_t *driver = json_object_get(device, "driver");
            const json_t *channels = json_object_get(device, "channels");
            int width = 0;
            int height = 0;
            if (json_is_array(channels))
            {
                size_t channel_index;
                json_t *channel;
                json_array_foreach(channels, channel_index, channel)
                {
                    const json_t *lcd_info =
                        json_object_get(channel, "lcd_info");
                    if (json_is_object(lcd_info))
                    {
                        width = (int)json_object_integer(lcd_info,
                                                         "screen_width");
                        height = (int)json_object_integer(lcd_info,
                                                          "screen_height");
                        break;
                    }
                }
            }
            char dimensions[64] = "not reported";
            if (width > 0 && height > 0)
                snprintf(dimensions, sizeof(dimensions), "%dx%d", width, height);
            append_format(
                &markdown, "| %s | %s | %s | %s %s | %s |\n",
                json_object_string(device, "id", "unknown"),
                json_object_string(device, "name", "unknown"),
                json_object_string(device, "type", "unknown"),
                json_object_string(driver, "name", "unknown"),
                json_object_string(driver, "version", ""),
                dimensions);
        }
        append_format(&markdown, "\n");
    }

    append_format(&markdown, "## USB matches\n\n");
    if (!json_is_array(usb) || json_array_size(usb) == 0)
    {
        append_format(&markdown, "No matching USB descriptor was collected.\n\n");
    }
    else
    {
        append_format(&markdown,
                      "| VID:PID | Match | Manufacturer | Product | Release | USB | Interfaces |\n"
                      "|---|---|---|---|---|---|---|\n");
        size_t index;
        json_t *device;
        json_array_foreach(usb, index, device)
        {
            const json_t *interfaces = json_object_get(device, "interfaces");
            size_t interface_count = json_is_array(interfaces)
                                         ? json_array_size(interfaces)
                                         : 0;
            append_format(
                &markdown, "| %s | %s | %s | %s | %s | %s Mbps | %zu |\n",
                json_object_string(device, "vid_pid", "unknown"),
                json_object_string(device, "matched_by", "unknown"),
                json_object_string(device, "manufacturer", "unknown"),
                json_object_string(device, "product", "unknown"),
                json_object_string(device, "release", "unknown"),
                json_object_string(device, "speed_mbps", "unknown"),
                interface_count);
        }
        append_format(&markdown, "\n");
    }

    append_format(&markdown, "## LCD test\n\n");
    append_format(&markdown, "- Status: %s\n",
                  json_object_string(test, "status", "not requested"));
    const char *result = report_json_string_or_null(test, "result");
    const char *reason = report_json_string_or_null(test, "reason");
    if (result)
        append_format(&markdown, "- Result: %s\n", result);
    if (reason)
        append_format(&markdown, "- Reason: %s\n", reason);
    const char *observed_shape = report_json_string_or_null(test, "observed_shape");
    const char *observed_centering =
        report_json_string_or_null(test, "observed_centering");
    const json_t *visible_circle =
        json_object_get(test, "largest_visible_circle_ratio");
    if (observed_shape)
        append_format(&markdown, "- Observed shape: %s\n", observed_shape);
    if (json_is_number(visible_circle))
        append_format(&markdown, "- Largest fully visible guide circle: %.0f%%\n",
                      json_number_value(visible_circle) * 100.0);
    if (observed_centering)
        append_format(&markdown, "- Observed centering: %s\n",
                      observed_centering);
    append_format(&markdown, "\n");

    append_format(&markdown, "## Collection warnings\n\n");
    if (!json_is_array(warnings) || json_array_size(warnings) == 0)
    {
        append_format(&markdown, "None.\n\n");
    }
    else
    {
        size_t index;
        json_t *warning;
        json_array_foreach(warnings, index, warning)
        {
            if (json_is_string(warning))
                append_format(&markdown, "- %s\n",
                              json_string_value(warning));
        }
        append_format(&markdown, "\n");
    }

    append_format(
        &markdown,
        "## Submission\n\n"
        "Review both report files, attach the JSON file to the CoolerDash "
        "device issue, and paste this Markdown summary into the issue.\n");
    return markdown.data;
}

static int report_owner(uid_t *uid, gid_t *gid)
{
    *uid = getuid();
    *gid = getgid();
    if (geteuid() != 0)
        return 1;

    const char *sudo_uid = getenv("SUDO_UID");
    const char *sudo_gid = getenv("SUDO_GID");
    if (!report_string_is_uint(sudo_uid) || !report_string_is_uint(sudo_gid))
        return 1;

    unsigned long parsed_uid = strtoul(sudo_uid, NULL, 10);
    unsigned long parsed_gid = strtoul(sudo_gid, NULL, 10);
    if (parsed_uid > (unsigned long)(uid_t)-1 ||
        parsed_gid > (unsigned long)(gid_t)-1)
        return 0;
    *uid = (uid_t)parsed_uid;
    *gid = (gid_t)parsed_gid;
    return 1;
}

int report_write_atomic_file(const char *path, const char *contents,
                             size_t length)
{
    char temporary[HARDWARE_REPORT_PATH_SIZE + 64];
    int written = snprintf(temporary, sizeof(temporary), "%s.tmp.%ld",
                           path, (long)getpid());
    if (written < 0 || (size_t)written >= sizeof(temporary))
        return 0;

    int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return 0;

    size_t offset = 0;
    while (offset < length)
    {
        ssize_t count = write(fd, contents + offset, length - offset);
        if (count < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            unlink(temporary);
            return 0;
        }
        offset += (size_t)count;
    }

    int ok = fsync(fd) == 0;
    uid_t uid;
    gid_t gid;
    if (ok && report_owner(&uid, &gid) &&
        geteuid() == 0 && (uid != 0 || gid != 0))
        ok = fchown(fd, uid, gid) == 0;
    if (close(fd) != 0)
        ok = 0;
    if (ok)
        ok = rename(temporary, path) == 0;
    if (!ok)
        unlink(temporary);
    return ok;
}

int report_validate_output_directory(const char *path)
{
    struct stat metadata;
    return path && stat(path, &metadata) == 0 &&
           S_ISDIR(metadata.st_mode) && access(path, W_OK) == 0;
}
