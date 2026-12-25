/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>

#include "hwreport_internal.h"

json_t *report_collect_system_info(ReportContext *context)
{
    json_t *system = json_object();
    if (!system)
        return NULL;

    struct utsname data;
    if (uname(&data) == 0)
    {
        json_object_set_new(system, "kernel", json_string(data.release));
        json_object_set_new(system, "architecture", json_string(data.machine));
        report_add_secret(context, data.nodename);
    }
    else
    {
        report_add_warning(context, "Unable to read kernel information");
    }

    FILE *os_release = fopen("/etc/os-release", "r");
    if (!os_release)
    {
        report_add_warning(context, "Unable to read /etc/os-release");
        return system;
    }

    char line[1024];
    while (fgets(line, sizeof(line), os_release))
    {
        char *separator = strchr(line, '=');
        if (!separator)
            continue;
        *separator = '\0';
        char *value = separator + 1;
        report_trim_line(value);
        size_t length = strlen(value);
        if (length >= 2 &&
            ((value[0] == '"' && value[length - 1] == '"') ||
             (value[0] == '\'' && value[length - 1] == '\'')))
        {
            value[length - 1] = '\0';
            value++;
        }

        if (strcmp(line, "ID") == 0)
            json_object_set_new(system, "distribution_id", json_string(value));
        else if (strcmp(line, "VERSION_ID") == 0)
            json_object_set_new(system, "distribution_version",
                                json_string(value));
        else if (strcmp(line, "PRETTY_NAME") == 0)
            json_object_set_new(system, "distribution", json_string(value));
    }
    fclose(os_release);
    return system;
}
