/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hwreport_internal.h"

#define REPORT_LOG_LIMIT (64U * 1024U)
#define REPORT_LOG_LINES 200

static int contains_ci(const char *haystack, const char *needle)
{
    if (!haystack || !needle || needle[0] == '\0')
        return 0;

    const size_t needle_len = strlen(needle);
    for (size_t i = 0; haystack[i] != '\0'; i++)
    {
        size_t j = 0;
        while (j < needle_len && haystack[i + j] != '\0' &&
               tolower((unsigned char)haystack[i + j]) ==
                   tolower((unsigned char)needle[j]))
        {
            j++;
        }
        if (j == needle_len)
            return 1;
    }
    return 0;
}

void report_add_secret(ReportContext *context, const char *value)
{
    if (!context || !value || strlen(value) < 3 ||
        context->secret_count >= REPORT_MAX_SECRETS)
        return;

    for (size_t i = 0; i < context->secret_count; i++)
    {
        if (strcmp(context->secrets[i], value) == 0)
            return;
    }

    char *copy = strdup(value);
    if (copy)
        context->secrets[context->secret_count++] = copy;
}

void report_free_secrets(ReportContext *context)
{
    if (!context)
        return;
    for (size_t i = 0; i < context->secret_count; i++)
        free(context->secrets[i]);
    context->secret_count = 0;
}

static int replace_all(ReportBuffer *output, const char *input,
                       const char *needle, const char *replacement)
{
    if (!output || !input || !needle || needle[0] == '\0' || !replacement)
        return 0;

    const size_t needle_len = strlen(needle);
    const size_t replacement_len = strlen(replacement);
    const char *cursor = input;
    const char *match;

    while ((match = strstr(cursor, needle)) != NULL)
    {
        if (!report_buffer_append(output, cursor, (size_t)(match - cursor)) ||
            !report_buffer_append(output, replacement, replacement_len))
            return 0;
        cursor = match + needle_len;
    }
    return report_buffer_append(output, cursor, strlen(cursor));
}

static int looks_like_ipv4_at(const char *text, size_t *length)
{
    size_t pos = 0;
    for (int part = 0; part < 4; part++)
    {
        int digits = 0;
        int value = 0;
        while (isdigit((unsigned char)text[pos]) && digits < 3)
        {
            value = value * 10 + (text[pos] - '0');
            pos++;
            digits++;
        }
        if (digits == 0 || value > 255)
            return 0;
        if (part < 3)
        {
            if (text[pos] != '.')
                return 0;
            pos++;
        }
    }
    if (isdigit((unsigned char)text[pos]) || text[pos] == '.')
        return 0;
    *length = pos;
    return 1;
}

static size_t ipv6_length_at(const char *text)
{
    size_t length = 0;
    int colon_count = 0;
    while (length < INET6_ADDRSTRLEN &&
           (isxdigit((unsigned char)text[length]) || text[length] == ':'))
    {
        if (text[length] == ':')
            colon_count++;
        length++;
    }
    if (colon_count < 2 || length < 2 || length >= INET6_ADDRSTRLEN)
        return 0;

    char candidate[INET6_ADDRSTRLEN];
    memcpy(candidate, text, length);
    candidate[length] = '\0';
    struct in6_addr address;
    return inet_pton(AF_INET6, candidate, &address) == 1 ? length : 0;
}

static char *redact_ip_addresses(const char *input)
{
    ReportBuffer output;
    if (!report_buffer_init(&output, strlen(input) + 32))
        return NULL;

    size_t i = 0;
    while (input[i] != '\0')
    {
        size_t ip_length = 0;
        if ((i == 0 || !isalnum((unsigned char)input[i - 1])) &&
            looks_like_ipv4_at(input + i, &ip_length))
        {
            if (!report_buffer_append(&output, "[redacted-ip]", 13))
            {
                report_buffer_free(&output);
                return NULL;
            }
            i += ip_length;
            continue;
        }
        size_t ipv6_length = ipv6_length_at(input + i);
        if (ipv6_length > 0)
        {
            if (!report_buffer_append(&output, "[redacted-ip]", 13))
            {
                report_buffer_free(&output);
                return NULL;
            }
            i += ipv6_length;
            continue;
        }
        if (!report_buffer_append(&output, input + i, 1))
        {
            report_buffer_free(&output);
            return NULL;
        }
        i++;
    }
    return output.data;
}

static char *redact_home_paths(const char *input)
{
    ReportBuffer output;
    if (!report_buffer_init(&output, strlen(input) + 32))
        return NULL;

    size_t i = 0;
    while (input[i] != '\0')
    {
        int home_path = strncmp(input + i, "/home/", 6) == 0;
        int root_path = strncmp(input + i, "/root/", 6) == 0;
        if (home_path || root_path)
        {
            if (!report_buffer_append(&output, "[redacted-path]", 15))
            {
                report_buffer_free(&output);
                return NULL;
            }
            i += 6;
            while (input[i] != '\0' &&
                   !isspace((unsigned char)input[i]) &&
                   input[i] != '"' && input[i] != '\'' &&
                   input[i] != ')' && input[i] != ']')
                i++;
            continue;
        }
        if (!report_buffer_append(&output, input + i, 1))
        {
            report_buffer_free(&output);
            return NULL;
        }
        i++;
    }
    return output.data;
}

char *report_redact_text(const ReportContext *context, const char *input)
{
    if (!input)
        return strdup("");

    char *current = redact_ip_addresses(input);
    if (!current)
        return NULL;
    char *paths_redacted = redact_home_paths(current);
    free(current);
    current = paths_redacted;
    if (!current)
        return NULL;

    for (size_t i = 0; context && i < context->secret_count; i++)
    {
        if (context->secrets[i][0] == '\0')
            continue;

        ReportBuffer replaced;
        if (!report_buffer_init(&replaced, strlen(current) + 32) ||
            !replace_all(&replaced, current, context->secrets[i], "[redacted]"))
        {
            report_buffer_free(&replaced);
            free(current);
            return NULL;
        }
        free(current);
        current = replaced.data;
    }
    return current;
}

static int log_line_is_sensitive(const char *line)
{
    const char *sensitive[] = {
        "authorization", "bearer", "password", "cookie", "access_token",
        "serial_number", "serial number", NULL};
    for (size_t i = 0; sensitive[i]; i++)
    {
        if (contains_ci(line, sensitive[i]))
            return 1;
    }
    return 0;
}

static int log_line_is_relevant(const ReportContext *context,
                                const char *line)
{
    const char *terms[] = {
        "coolerdash", "liquidctl", "lcd", "usb", "warning", "error",
        "failed", "failure", NULL};
    for (size_t i = 0; terms[i]; i++)
    {
        if (contains_ci(line, terms[i]))
            return 1;
    }
    for (size_t i = 0; i < context->device_count; i++)
    {
        if (context->devices[i].name[0] &&
            contains_ci(line, context->devices[i].name))
            return 1;
    }
    return 0;
}

json_t *report_collect_filtered_logs(ReportContext *context)
{
    json_t *logs = json_array();
    ReportBuffer response;
    if (!report_buffer_init(&response, 8192))
        return logs;

    long code = 0;
    if (!report_http_request(context->config, "GET", "/logs", NULL, NULL,
                      &response, &code) ||
        code != 200)
    {
        report_add_warning(context, "Unable to collect CoolerControl logs");
        report_buffer_free(&response);
        return logs;
    }

    size_t kept_bytes = 0;
    size_t kept_lines = 0;
    char *save = NULL;
    const char *line = strtok_r(response.data, "\n", &save);
    while (line && kept_lines < REPORT_LOG_LINES &&
           kept_bytes < REPORT_LOG_LIMIT)
    {
        if (!log_line_is_sensitive(line) &&
            log_line_is_relevant(context, line))
        {
            char *clean = report_redact_text(context, line);
            if (clean)
            {
                size_t length = strlen(clean);
                if (kept_bytes + length <= REPORT_LOG_LIMIT)
                {
                    json_array_append_new(logs, json_string(clean));
                    kept_bytes += length;
                    kept_lines++;
                }
                free(clean);
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    report_buffer_free(&response);
    return logs;
}

int report_redact_json_strings(const ReportContext *context, json_t *value)
{
    if (json_is_string(value))
    {
        char *clean = report_redact_text(context, json_string_value(value));
        int success = clean && json_string_set(value, clean) == 0;
        free(clean);
        return success;
    }

    if (json_is_object(value))
    {
        const char *key;
        json_t *child;
        json_object_foreach(value, key, child)
        {
            (void)key;
            if (!report_redact_json_strings(context, child))
                return 0;
        }
    }
    else if (json_is_array(value))
    {
        size_t index;
        json_t *child;
        json_array_foreach(value, index, child)
            if (!report_redact_json_strings(context, child))
                return 0;
    }
    return 1;
}
