/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_PLUGIN_HTTP_H
#define COOLERDASH_PLUGIN_HTTP_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

typedef struct
{
    int fd;
    struct timespec deadline;
    int (*is_running)(void);
} PluginHttpConnection;

/* The daemon starts the server once and joins it after is_running becomes false. */
void plugin_http_server_start(uint16_t port, int (*is_running)(void),
                              void (*handle_request)(const PluginHttpConnection *));
void plugin_http_server_join(void);

int plugin_http_time_left_ms(const struct timespec *deadline);

/* The caller frees the returned buffer. The body points inside it. */
char *plugin_http_read_request(const PluginHttpConnection *connection,
                               const char **body, size_t *body_length);
void plugin_http_send_response(const PluginHttpConnection *connection,
                               const char *status, const char *body, size_t body_length);

#endif
