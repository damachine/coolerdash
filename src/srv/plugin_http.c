/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../device/config.h"
#include "plugin_http.h"

#define PLUGIN_HTTP_TIMEOUT_SECONDS 5
#define PLUGIN_HTTP_BODY_LIMIT (512U * 1024U)

static struct
{
    pthread_t thread;
    int started;
    uint16_t port;
    int (*is_running)(void);
    void (*handle_request)(const PluginHttpConnection *);
} s_server;

static int begin_request(PluginHttpConnection *connection, int fd, int (*is_running)(void))
{
    if (clock_gettime(CLOCK_MONOTONIC, &connection->deadline) != 0)
        return 0;
    connection->deadline.tv_sec += PLUGIN_HTTP_TIMEOUT_SECONDS;
    connection->fd = fd;
    connection->is_running = is_running;
    return 1;
}

int plugin_http_time_left_ms(const struct timespec *deadline)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;

    const int64_t nanoseconds =
        ((int64_t)deadline->tv_sec - now.tv_sec) * 1000000000 + deadline->tv_nsec - now.tv_nsec;
    return nanoseconds > 0 ? (int)((nanoseconds + 999999) / 1000000) : 0;
}

static int wait_for_client(const PluginHttpConnection *connection, short events)
{
    struct pollfd client = {.fd = connection->fd, .events = events};
    while (connection->is_running())
    {
        int remaining = plugin_http_time_left_ms(&connection->deadline);
        if (remaining == 0)
            break;
        /* Recheck shutdown even if the signal reached a different thread. */
        int ready = poll(&client, 1, remaining < 1000 ? remaining : 1000);
        if (ready == 0 || (ready < 0 && errno == EINTR))
            continue;
        return ready > 0 && (client.revents & events) &&
               connection->is_running() && plugin_http_time_left_ms(&connection->deadline) > 0;
    }
    return 0;
}

static int send_all(const PluginHttpConnection *connection, const char *data, size_t length)
{
    size_t offset = 0;
    while (offset < length)
    {
        if (!wait_for_client(connection, POLLOUT))
            return 0;
        ssize_t sent = send(connection->fd, data + offset, length - offset,
                            MSG_DONTWAIT | MSG_NOSIGNAL);
        if (sent < 0)
        {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            return 0;
        }
        if (sent == 0)
            return 0;
        offset += (size_t)sent;
    }
    return 1;
}

static size_t parse_content_length(const char *request, const char *header_end,
                                   size_t limit)
{
    size_t length = 0;
    int has_length = 0;
    for (const char *line = request; line < header_end;)
    {
        const char *next = strstr(line, "\r\n");
        if (!next || next > header_end)
            return SIZE_MAX;
        if (strncasecmp(line, "Transfer-Encoding:", 18) == 0)
            return SIZE_MAX;

        if (strncasecmp(line, "Content-Length:", 15) == 0)
        {
            if (has_length)
                return SIZE_MAX;
            const char *value = line + 15;
            while (value < next && (*value == ' ' || *value == '\t'))
                value++;
            if (value == next || *value < '0' || *value > '9')
                return SIZE_MAX;
            errno = 0;
            char *end = NULL;
            unsigned long parsed = strtoul(value, &end, 10);
            while (end < next && (*end == ' ' || *end == '\t'))
                end++;
            if (errno != 0 || end != next || parsed > limit)
                return SIZE_MAX;
            length = (size_t)parsed;
            has_length = 1;
        }
        line = next + 2;
    }
    return length;
}

char *plugin_http_read_request(const PluginHttpConnection *connection,
                               const char **body, size_t *body_length)
{
    const size_t request_capacity = PLUGIN_HTTP_BODY_LIMIT + 4096;
    char *request = calloc(1, request_capacity);
    if (!request)
        return NULL;
    size_t request_length = 0;
    size_t expected_length = 0;
    size_t content_length = 0;
    const char *request_body = NULL;
    while (request_length < request_capacity - 1 &&
           wait_for_client(connection, POLLIN))
    {
        ssize_t received = recv(connection->fd, request + request_length,
                                request_capacity - 1 - request_length, MSG_DONTWAIT);
        if (received < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
            continue;
        if (received <= 0)
            break;
        request_length += (size_t)received;
        request[request_length] = '\0';
        if (!request_body)
        {
            const char *header_end = strstr(request, "\r\n\r\n");
            if (!header_end)
                continue;
            content_length = parse_content_length(request, header_end,
                                                  PLUGIN_HTTP_BODY_LIMIT);
            if (content_length == SIZE_MAX)
                break;
            request_body = header_end + 4;
            expected_length = (size_t)(request_body - request) + content_length;
            if (expected_length >= request_capacity)
                break;
        }
        if (request_length >= expected_length)
            break;
    }
    if (expected_length == 0 || request_length < expected_length ||
        !connection->is_running() || plugin_http_time_left_ms(&connection->deadline) == 0)
    {
        free(request);
        return NULL;
    }

    *body = request_body;
    *body_length = content_length;
    return request;
}

void plugin_http_send_response(const PluginHttpConnection *connection,
                               const char *status, const char *body, size_t body_length)
{
    char header[256];
    int header_length = snprintf(
        header, sizeof(header),
        "HTTP/1.1 %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        status, body_length);
    if (header_length <= 0 || (size_t)header_length >= sizeof(header))
        return;
    if (send_all(connection, header, (size_t)header_length))
        (void)send_all(connection, body, body_length);
}

static void *run_server(void *unused)
{
    (void)unused;
    int server_fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (server_fd < 0)
    {
        log_message(LOG_WARNING, "Could not create plugin data server: %s",
                    strerror(errno));
        return NULL;
    }

    int reuse = 1;
    (void)setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(s_server.port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(server_fd, 4) != 0)
    {
        log_message(LOG_WARNING,
                    "Could not listen for plugin data on 127.0.0.1:%d: %s",
                    s_server.port, strerror(errno));
        close(server_fd);
        return NULL;
    }

    log_message(LOG_INFO, "Plugin data available on 127.0.0.1:%d",
                s_server.port);
    struct pollfd listener = {.fd = server_fd, .events = POLLIN};
    while (s_server.is_running())
    {
        int ready = poll(&listener, 1, 1000);
        if (ready < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        if (ready == 0)
            continue;
        if (!(listener.revents & POLLIN))
            break;

        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd < 0)
        {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            break;
        }
        PluginHttpConnection connection;
        if (begin_request(&connection, client_fd, s_server.is_running))
            s_server.handle_request(&connection);
        close(client_fd);
    }

    close(server_fd);
    return NULL;
}

void plugin_http_server_start(uint16_t port, int (*is_running)(void),
                              void (*handle_request)(const PluginHttpConnection *))
{
    s_server.port = port;
    s_server.is_running = is_running;
    s_server.handle_request = handle_request;
    int result = pthread_create(&s_server.thread, NULL,
                                run_server, NULL);
    if (result != 0)
    {
        log_message(LOG_WARNING, "Could not start plugin data server: %s",
                    strerror(result));
        return;
    }
    s_server.started = 1;
}

void plugin_http_server_join(void)
{
    if (!s_server.started)
        return;
    (void)pthread_join(s_server.thread, NULL);
    s_server.started = 0;
}
