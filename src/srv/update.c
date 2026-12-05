/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <jansson.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../file_io.h"
#include "update.h"

#define UPDATE_API_URL \
    "https://api.github.com/repos/damachine/coolerdash/releases/latest"
#define UPDATE_RESPONSE_LIMIT (64U * 1024U)
#define UPDATE_VERSION_SIZE 64
#define UPDATE_PATH_SIZE 4096
#define UPDATE_RETRY_ATTEMPTS 4
#define UPDATE_RETRY_DELAY_SECONDS 5

static pid_t update_worker;

typedef struct
{
    char *data;
    size_t size;
} UpdateResponse;

static int parse_version(const char *version, unsigned long parts[],
                         size_t *part_count)
{
    if (!version || !parts || !part_count)
        return 0;

    if (*version == 'v' || *version == 'V')
        version++;
    if (*version == '\0')
        return 0;

    size_t count = 0;
    while (*version != '\0')
    {
        if (count >= 8 || *version < '0' || *version > '9')
            return 0;

        errno = 0;
        char *end = NULL;
        unsigned long value = strtoul(version, &end, 10);
        if (errno == ERANGE || end == version)
            return 0;

        parts[count++] = value;
        if (*end == '\0')
            break;
        if (*end != '.' || end[1] == '\0')
            return 0;
        version = end + 1;
    }

    *part_count = count;
    return count > 0;
}

static int update_compare_versions(const char *left, const char *right,
                                   int *result)
{
    unsigned long left_parts[8] = {0};
    unsigned long right_parts[8] = {0};
    size_t left_count = 0;
    size_t right_count = 0;

    if (!result || !parse_version(left, left_parts, &left_count) ||
        !parse_version(right, right_parts, &right_count))
        return 0;

    size_t count = left_count > right_count ? left_count : right_count;
    *result = 0;
    for (size_t i = 0; i < count; i++)
    {
        if (left_parts[i] == right_parts[i])
            continue;
        *result = left_parts[i] < right_parts[i] ? -1 : 1;
        break;
    }
    return 1;
}

static int update_parse_release(const char *json, char *version,
                                size_t version_size)
{
    if (!json || !version || version_size == 0)
        return 0;

    json_error_t error;
    json_t *root = json_loads(json, JSON_REJECT_DUPLICATES, &error);
    if (!root)
        return 0;

    const json_t *tag = json_object_get(root, "tag_name");
    const char *tag_value = json_string_value(tag);
    int comparison = 0;
    int valid = tag_value && strlen(tag_value) < version_size &&
                update_compare_versions(tag_value, tag_value, &comparison);
    if (valid)
        memcpy(version, tag_value, strlen(tag_value) + 1);

    json_decref(root);
    return valid;
}

static size_t update_write_callback(char *contents, size_t size, size_t nmemb,
                                    void *userdata)
{
    UpdateResponse *response = userdata;
    if (!response || (size != 0 && nmemb > SIZE_MAX / size))
        return 0;

    size_t bytes = size * nmemb;
    if (bytes > UPDATE_RESPONSE_LIMIT - response->size - 1)
        return 0;

    char *new_data = realloc(response->data, response->size + bytes + 1);
    if (!new_data)
        return 0;

    response->data = new_data;
    memcpy(response->data + response->size, contents, bytes);
    response->size += bytes;
    response->data[response->size] = '\0';
    return bytes;
}

static int update_error_is_temporary(CURLcode status)
{
    return status == CURLE_COULDNT_RESOLVE_PROXY ||
           status == CURLE_COULDNT_RESOLVE_HOST ||
           status == CURLE_COULDNT_CONNECT ||
           status == CURLE_OPERATION_TIMEDOUT || status == CURLE_SEND_ERROR ||
           status == CURLE_RECV_ERROR || status == CURLE_GOT_NOTHING;
}

static void update_retry_delay(void)
{
    struct timespec delay = {.tv_sec = UPDATE_RETRY_DELAY_SECONDS,
                             .tv_nsec = 0};
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR)
    {
    }
}

static int fetch_latest_version(const char *current_version, char *latest,
                                size_t latest_size)
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return 0;

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        curl_global_cleanup();
        return 0;
    }

    UpdateResponse response = {0};
    char user_agent[96];
    snprintf(user_agent, sizeof(user_agent), "CoolerDash/%s", current_version);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    if (!headers)
    {
        curl_easy_cleanup(curl);
        curl_global_cleanup();
        return 0;
    }
    struct curl_slist *new_headers =
        curl_slist_append(headers, "X-GitHub-Api-Version: 2022-11-28");
    if (!new_headers)
    {
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        curl_global_cleanup();
        return 0;
    }
    headers = new_headers;

    curl_easy_setopt(curl, CURLOPT_URL, UPDATE_API_URL);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, update_write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    CURLcode status = CURLE_OK;
    long http_status = 0;
    int success = 0;
    for (unsigned int attempt = 0; attempt < UPDATE_RETRY_ATTEMPTS; attempt++)
    {
        free(response.data);
        response.data = NULL;
        response.size = 0;
        latest[0] = '\0';
        http_status = 0;

        status = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_status);
        success = status == CURLE_OK && http_status == 200 && response.data &&
                  update_parse_release(response.data, latest, latest_size);
        if (success || !update_error_is_temporary(status) ||
            attempt + 1 == UPDATE_RETRY_ATTEMPTS)
            break;
        update_retry_delay();
    }
    if (!success)
    {
        if (status != CURLE_OK)
            fprintf(stderr, "CoolerDash update check failed: %s\n",
                    curl_easy_strerror(status));
        else
            fprintf(stderr,
                    "CoolerDash update check failed: GitHub returned HTTP %ld\n",
                    http_status);
    }

    free(response.data);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    curl_global_cleanup();
    return success;
}

static const char *distribution_name(const char *id)
{
    if (strcmp(id, "arch") == 0)
        return "Arch Linux";
    if (strcmp(id, "gentoo") == 0)
        return "Gentoo";
    if (strcmp(id, "ubuntu") == 0)
        return "Ubuntu";
    if (strcmp(id, "debian") == 0)
        return "Debian";
    if (strcmp(id, "fedora") == 0)
        return "Fedora";
    if (strcmp(id, "centos") == 0)
        return "CentOS";
    if (strcmp(id, "rhel") == 0)
        return "RHEL";
    if (strncmp(id, "opensuse", 8) == 0)
        return "openSUSE";
    return id[0] != '\0' ? id : "Linux";
}

static void detect_platform(char *platform, size_t platform_size)
{
    char id[64] = {0};
    FILE *os_release = fopen("/etc/os-release", "r");
    if (os_release)
    {
        char line[256];
        while (fgets(line, sizeof(line), os_release))
        {
            if (strncmp(line, "ID=", 3) != 0)
                continue;

            char *value = line + 3;
            value[strcspn(value, "\r\n")] = '\0';
            size_t length = strlen(value);
            if (length >= 2 &&
                ((value[0] == '"' && value[length - 1] == '"') ||
                 (value[0] == '\'' && value[length - 1] == '\'')))
            {
                value[length - 1] = '\0';
                value++;
            }
            size_t valid_length = strspn(
                value,
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-");
            if (value[0] != '\0' && value[valid_length] == '\0' &&
                strlen(value) < sizeof(id))
                memcpy(id, value, strlen(value) + 1);
            break;
        }
        fclose(os_release);
    }

    const char *init = NULL;
    if (access("/run/systemd/system", F_OK) == 0)
        init = "systemd";
    else if (access("/run/openrc", F_OK) == 0)
        init = "OpenRC";

    const char *distribution = distribution_name(id);
    if (init)
        snprintf(platform, platform_size, "%s (%s)", distribution, init);
    else
        snprintf(platform, platform_size, "%s", distribution);
}

static void write_update_status(const char *installed, const char *latest)
{
    char platform[128];
    detect_platform(platform, sizeof(platform));

    char payload[384];
    int payload_length = snprintf(
        payload, sizeof(payload),
        "{\"installed\":\"%s\",\"latest\":\"%s\",\"platform\":\"%s\"}\n",
        installed, latest, platform);
    if (payload_length < 0 || (size_t)payload_length >= sizeof(payload))
        return;

    char temporary[UPDATE_PATH_SIZE];
    if (snprintf(temporary, sizeof(temporary), "%s.tmp.%ld",
                 UPDATE_STATUS_PATH, (long)getpid()) >= (int)sizeof(temporary))
        return;

    int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return;

    int saved = write_all(fd, payload, (size_t)payload_length) && fsync(fd) == 0;
    if (close(fd) != 0)
        saved = 0;
    if (!saved || rename(temporary, UPDATE_STATUS_PATH) != 0)
        unlink(temporary);
}

void reset_update_status(const char *installed)
{
    write_update_status(installed, "");
}

void refresh_update_status_async(const char *installed)
{
    pid_t parent = getpid();
    update_worker = fork();
    if (update_worker < 0)
    {
        log_message(LOG_INFO, "Could not start background update check: %s",
                    strerror(errno));
        return;
    }
    if (update_worker == 0)
    {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL, 0L, 0L, 0L) != 0 || getppid() != parent)
            _exit(EXIT_FAILURE);

        char latest[UPDATE_VERSION_SIZE] = {0};
        (void)fetch_latest_version(installed, latest, sizeof(latest));
        write_update_status(installed, latest);
        _exit(EXIT_SUCCESS);
    }
}

void reap_update_worker(void)
{
    if (update_worker > 0)
    {
        pid_t result = waitpid(update_worker, NULL, WNOHANG);
        if (result > 0 || (result < 0 && errno == ECHILD))
            update_worker = 0;
    }
}

void stop_update_worker(void)
{
    reap_update_worker();
    if (update_worker <= 0)
        return;

    kill(update_worker, SIGKILL);
    while (waitpid(update_worker, NULL, 0) < 0 && errno == EINTR)
    {
    }

    char temporary[UPDATE_PATH_SIZE];
    int written = snprintf(temporary, sizeof(temporary), "%s.tmp.%ld",
                           UPDATE_STATUS_PATH, (long)update_worker);
    if (written > 0 && (size_t)written < sizeof(temporary))
        unlink(temporary);
    update_worker = 0;
}
