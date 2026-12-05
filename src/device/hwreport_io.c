/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../srv/cc_http.h"
#include "hwreport_internal.h"

#define REPORT_COMMAND_LIMIT (1024U * 1024U)

#define REPORT_HTTP_TIMEOUT 10L
#define REPORT_COMMAND_TIMEOUT_MS 5000

int report_buffer_init(ReportBuffer *buffer, size_t capacity)
{
    if (!buffer || capacity == 0)
        return 0;

    buffer->data = malloc(capacity);
    if (!buffer->data)
        return 0;

    buffer->size = 0;
    buffer->capacity = capacity;
    buffer->data[0] = '\0';
    return 1;
}

void report_buffer_free(ReportBuffer *buffer)
{
    if (!buffer)
        return;
    free(buffer->data);
    buffer->data = NULL;
    buffer->size = 0;
    buffer->capacity = 0;
}

static int buffer_reserve(ReportBuffer *buffer, size_t required)
{
    if (!buffer || required > REPORT_COMMAND_LIMIT + 1)
        return 0;
    if (required <= buffer->capacity)
        return 1;

    size_t capacity = buffer->capacity;
    while (capacity < required)
    {
        if (capacity >= REPORT_COMMAND_LIMIT / 2)
        {
            capacity = REPORT_COMMAND_LIMIT + 1;
            break;
        }
        capacity *= 2;
    }

    char *resized = realloc(buffer->data, capacity);
    if (!resized)
        return 0;
    buffer->data = resized;
    buffer->capacity = capacity;
    return 1;
}

int report_buffer_append(ReportBuffer *buffer, const char *text, size_t length)
{
    if (!buffer || !text || length == 0)
        return 1;
    if (length > REPORT_COMMAND_LIMIT - buffer->size ||
        !buffer_reserve(buffer, buffer->size + length + 1))
        return 0;

    memcpy(buffer->data + buffer->size, text, length);
    buffer->size += length;
    buffer->data[buffer->size] = '\0';
    return 1;
}

// cppcheck-suppress constParameterCallback
static size_t curl_write_report(void *contents, size_t size, size_t nmemb,
                                void *userdata)
{
    ReportBuffer *buffer = userdata;
    if (size != 0 && nmemb > SIZE_MAX / size)
        return 0;
    size_t total = size * nmemb;
    return report_buffer_append(buffer, contents, total) ? total : 0;
}

int report_http_request(const Config *config, const char *method,
                        const char *path, const char *body,
                        const char *content_type_header, ReportBuffer *response,
                        long *http_code)
{
    if (!config || !method || !path || !response || !http_code ||
        config->access_token[0] == '\0')
        return 0;

    CURL *curl = curl_easy_init();
    if (!curl)
        return 0;

    char url[1024];
    int written = snprintf(url, sizeof(url), "%s%s",
                           config->daemon_address, path);
    if (written < 0 || (size_t)written >= sizeof(url))
    {
        curl_easy_cleanup(curl);
        return 0;
    }

    char authorization[CONFIG_MAX_TOKEN_LEN + 32];
    written = snprintf(authorization, sizeof(authorization),
                       "Authorization: Bearer %s", config->access_token);
    if (written < 0 || (size_t)written >= sizeof(authorization))
    {
        curl_easy_cleanup(curl);
        return 0;
    }

    struct curl_slist *headers = NULL;
    if (!cc_append_header(&headers, authorization) ||
        !cc_append_header(&headers, "Accept: application/json") ||
        (content_type_header && !cc_append_header(&headers, content_type_header)))
    {
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        return 0;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_report);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, REPORT_HTTP_TIMEOUT);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (body)
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);

    CURLcode result = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, http_code);

    curl_slist_free_all(headers);
    memset(authorization, 0, sizeof(authorization));
    curl_easy_cleanup(curl);
    return result == CURLE_OK;
}

json_t *report_get_json_endpoint(ReportContext *context, const char *path,
                                 const char *warning)
{
    ReportBuffer response;
    if (!report_buffer_init(&response, 4096))
        return NULL;

    long code = 0;
    int ok = report_http_request(context->config, "GET", path, NULL, NULL,
                          &response, &code);
    if (!ok || code != 200)
    {
        report_add_warning(context, warning);
        report_buffer_free(&response);
        return NULL;
    }

    json_error_t error;
    json_t *root = json_loadb(response.data, response.size, 0, &error);
    report_buffer_free(&response);
    if (!root)
    {
        report_add_warning(context, warning);
        return NULL;
    }
    return root;
}

int report_run_command(char *const argv[], ReportBuffer *output,
                       int *exit_status)
{
    int pipefd[2];
    if (pipe(pipefd) != 0)
        return 0;

    pid_t pid = fork();
    if (pid < 0)
    {
        close(pipefd[0]);
        close(pipefd[1]);
        return 0;
    }

    if (pid == 0)
    {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        setenv("LANG", "C", 1);
        execvp(argv[0], argv);
        _exit(127);
    }

    close(pipefd[1]);
    struct pollfd descriptor = {.fd = pipefd[0], .events = POLLIN};
    struct timespec start, now;
    int child_done = 0;
    int status = 0;
    if (fcntl(pipefd[0], F_SETFL, O_NONBLOCK) == 0 &&
        clock_gettime(CLOCK_MONOTONIC, &start) == 0)
    {
        while ((!child_done || descriptor.fd >= 0) &&
               clock_gettime(CLOCK_MONOTONIC, &now) == 0)
        {
            long remaining = REPORT_COMMAND_TIMEOUT_MS -
                ((now.tv_sec - start.tv_sec) * 1000 +
                 (now.tv_nsec - start.tv_nsec) / 1000000);
            if (remaining <= 0)
                break;

            int ready = poll(&descriptor, 1, remaining < 100 ? (int)remaining : 100);
            if (ready > 0)
            {
                char chunk[4096];
                ssize_t count = read(pipefd[0], chunk, sizeof(chunk));
                if (count > 0 && !report_buffer_append(output, chunk, (size_t)count))
                    break;
                if (count == 0)
                    descriptor.fd = -1;
                if (count < 0 && errno != EINTR && errno != EAGAIN)
                    break;
            }
            else if ((ready < 0 && errno != EINTR) || child_done)
                break;

            if (!child_done)
            {
                pid_t waited = waitpid(pid, &status, WNOHANG);
                if (waited < 0 && errno != EINTR)
                {
                    close(pipefd[0]);
                    return 0;
                }
                child_done = waited == pid;
            }
        }
    }

    close(pipefd[0]);
    if (!child_done)
    {
        kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        {
        }
    }

    if (exit_status)
        *exit_status = child_done && descriptor.fd < 0 && WIFEXITED(status)
            ? WEXITSTATUS(status) : 124;
    return 1;
}

void report_trim_line(char *value)
{
    if (!value)
        return;
    value[strcspn(value, "\r\n")] = '\0';
    size_t length = strlen(value);
    while (length > 0 && isspace((unsigned char)value[length - 1]))
        value[--length] = '\0';
}

int report_read_small_file(const char *path, char *buffer, size_t buffer_size)
{
    if (!path || !buffer || buffer_size == 0)
        return 0;
    FILE *file = fopen(path, "r");
    if (!file)
        return 0;
    int ok = fgets(buffer, (int)buffer_size, file) != NULL;
    fclose(file);
    if (ok)
        report_trim_line(buffer);
    return ok;
}
