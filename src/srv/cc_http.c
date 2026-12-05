/* SPDX-License-Identifier: MIT */

#include "cc_http.h"

#include <stdlib.h>
#include <string.h>

#include "../device/config.h"

#define CC_RESPONSE_MAX_BYTES (16U * 1024U * 1024U)

static int (*running_check)(void);

void cc_set_running_check(int (*check)(void))
{
    running_check = check;
}

int cc_is_stopping(void)
{
    return running_check && !running_check();
}

static int abort_on_shutdown(void *userdata, curl_off_t download_total,
                             curl_off_t downloaded, curl_off_t upload_total,
                             curl_off_t uploaded)
{
    (void)userdata;
    (void)download_total;
    (void)downloaded;
    (void)upload_total;
    (void)uploaded;
    return cc_is_stopping();
}

CURLcode cc_perform_request(CURL *curl)
{
    if (cc_is_stopping())
        return CURLE_ABORTED_BY_CALLBACK;

    CURLcode status = curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, abort_on_shutdown);
    if (status == CURLE_OK)
        status = curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    return status == CURLE_OK ? curl_easy_perform(curl) : status;
}

int cc_append_header(struct curl_slist **headers, const char *value)
{
    struct curl_slist *next = curl_slist_append(*headers, value);
    if (!next)
        return 0;
    *headers = next;
    return 1;
}

int cc_init_response_buffer(http_response *response, size_t initial_capacity)
{
    if (initial_capacity == 0 || initial_capacity > CC_RESPONSE_MAX_BYTES + 1)
        return 0;

    char *data = malloc(initial_capacity);
    if (!data)
        return 0;

    data[0] = '\0';
    *response = (http_response){.data = data, .capacity = initial_capacity};
    return 1;
}

void cc_cleanup_response_buffer(http_response *response)
{
    free(response->data);
    *response = (http_response){0};
}

size_t cc_write_response(char *contents, size_t size, size_t count, void *userdata)
{
    http_response *response = userdata;
    if (size == 0 || count == 0 ||
        count > (CC_RESPONSE_MAX_BYTES - response->size) / size)
        return 0;

    const size_t received = size * count;
    const size_t required = response->size + received + 1;
    if (required > response->capacity)
    {
        size_t capacity = response->capacity + response->capacity / 2;
        if (capacity < required)
            capacity = required;
        if (capacity > CC_RESPONSE_MAX_BYTES + 1)
            capacity = CC_RESPONSE_MAX_BYTES + 1;

        char *data = realloc(response->data, capacity);
        if (!data)
        {
            log_message(LOG_ERROR, "Memory allocation failed for response data: %zu bytes", capacity);
            return 0;
        }
        response->data = data;
        response->capacity = capacity;
    }

    memcpy(response->data + response->size, contents, received);
    response->size += received;
    response->data[response->size] = '\0';
    return received;
}
