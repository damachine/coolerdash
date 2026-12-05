/* SPDX-License-Identifier: MIT */

#ifndef CC_HTTP_H
#define CC_HTTP_H

#include <curl/curl.h>
#include <stddef.h>

typedef struct http_response
{
    char *data;
    size_t size;
    size_t capacity;
} http_response;

/* Install the running check before starting any request threads. */
void cc_set_running_check(int (*check)(void));
int cc_is_stopping(void);
CURLcode cc_perform_request(CURL *curl);
int cc_append_header(struct curl_slist **headers, const char *value);
int cc_init_response_buffer(http_response *response, size_t initial_capacity);
void cc_cleanup_response_buffer(http_response *response);
size_t cc_write_response(char *contents, size_t size, size_t count, void *userdata);

#endif
