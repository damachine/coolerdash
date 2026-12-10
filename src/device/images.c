#define _POSIX_C_SOURCE 200809L
#include "images.h"
#include "config.h"
#include "../mods/display.h"

#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <jansson.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define IMPORT_CHUNK_BYTES (256U * 1024U)
#define SHUTDOWN_IMPORT_TEMP_PATH DEFAULT_COOLERDASH_PLUGIN_DIR "/.user-shutdown-image.upload"
#define BACKGROUND_IMPORT_TEMP_PATH DEFAULT_COOLERDASH_PLUGIN_DIR "/.user-background-image.upload"
#define WIDGET_IMPORT_TEMP_PATH DEFAULT_COOLERDASH_PLUGIN_DIR "/.widget-image.upload"

typedef enum
{
    IMPORT_SHUTDOWN,
    IMPORT_BACKGROUND,
    IMPORT_WIDGET
} ImageImportKind;

static const char *const import_paths[] = {
    [IMPORT_SHUTDOWN] = SHUTDOWN_IMPORT_TEMP_PATH,
    [IMPORT_BACKGROUND] = BACKGROUND_IMPORT_TEMP_PATH,
    [IMPORT_WIDGET] = WIDGET_IMPORT_TEMP_PATH,
};

typedef struct
{
    int fd;
    size_t expected;
    size_t received;
    ImageImportKind kind;
    char id[IMAGE_NONCE_SIZE];
} ImportState;

static ImportState s_import = {.fd = -1};

int generate_image_nonce(char output[IMAGE_NONCE_SIZE])
{
    unsigned char bytes[(IMAGE_NONCE_SIZE - 1) / 2];
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    size_t offset = 0;
    while (offset < sizeof(bytes))
    {
        ssize_t n = read(fd, bytes + offset, sizeof(bytes) - offset);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
        {
            close(fd);
            return 0;
        }
        offset += (size_t)n;
    }
    close(fd);
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(bytes); ++i)
    {
        output[i * 2] = digits[bytes[i] >> 4];
        output[i * 2 + 1] = digits[bytes[i] & 15];
    }
    output[sizeof(bytes) * 2] = '\0';
    return 1;
}

int widget_image_id_valid(const char *id)
{
    return id && strlen(id) == IMAGE_NONCE_SIZE - 1 &&
           strspn(id, "0123456789abcdef") == IMAGE_NONCE_SIZE - 1;
}

void widget_image_path(const char *id, char *path, size_t size)
{
    snprintf(path, size, "%s/widget-image-%s", DEFAULT_COOLERDASH_PLUGIN_DIR, id);
}

void image_import_cleanup(void)
{
    if (s_import.fd >= 0)
        close(s_import.fd);
    for (size_t i = 0; i < sizeof(import_paths) / sizeof(import_paths[0]); i++)
        (void)unlink(import_paths[i]);
    s_import = (ImportState){.fd = -1};
}

static char *response_error(int *status, int code, const char *message)
{
    *status = code;
    json_t *root = json_pack("{s:s}", "error", message);
    if (!root)
        return NULL;
    char *result = json_dumps(root, JSON_COMPACT);
    json_decref(root);
    return result;
}

static int write_chunk(int fd, const unsigned char *data, size_t length)
{
    size_t offset = 0;
    while (offset < length)
    {
        ssize_t n = write(fd, data + offset, length - offset);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return 0;
        offset += (size_t)n;
    }
    return 1;
}

static char *image_import_json(const char *body, size_t length, int *status,
                               ImageImportKind kind)
{
    const char *temp_path = import_paths[kind];
    *status = 422;
    if (!body || length == 0 || length > 512U * 1024U)
        return response_error(status, 413, "Invalid upload request size");
    json_error_t error;
    json_t *root = json_loadb(body, length, JSON_REJECT_DUPLICATES, &error);
    if (!root)
        return response_error(status, 422, "Invalid upload request");
    const char *op = json_string_value(json_object_get(root, "op"));
    char *result = NULL;
    if (op && strcmp(op, "begin") == 0)
    {
        json_t *size = json_object_get(root, "size");
        if (!json_is_integer(size) || json_integer_value(size) <= 0 ||
            json_integer_value(size) > DISPLAY_IMAGE_MAX_BYTES)
        {
            result = response_error(status, 422, "Image must be at most 16 MiB");
            goto done;
        }
        image_import_cleanup();
        s_import.kind = kind;
        if (!generate_image_nonce(s_import.id))
        {
            result = response_error(status, 500, "Cannot start image import");
            goto done;
        }
        s_import.fd = open(temp_path,
                           O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (s_import.fd < 0)
        {
            s_import.id[0] = '\0';
            result = response_error(status, 500, "Cannot write to the plugin directory");
            goto done;
        }
        s_import.expected = (size_t)json_integer_value(size);
        *status = 200;
        json_t *reply = json_pack("{s:s}", "id", s_import.id);
        result = reply ? json_dumps(reply, JSON_COMPACT) : NULL;
        json_decref(reply);
    }
    else
    {
        const char *id = json_string_value(json_object_get(root, "id"));
        if (!id || !s_import.id[0] || strcmp(id, s_import.id) != 0 ||
            s_import.fd < 0 || s_import.kind != kind)
        {
            result = response_error(status, 409, "No matching image import");
            goto done;
        }
        if (op && strcmp(op, "chunk") == 0)
        {
            const char *encoded = json_string_value(json_object_get(root, "data"));
            if (!encoded || strlen(encoded) > ((IMPORT_CHUNK_BYTES + 2) / 3) * 4 ||
                strlen(encoded) % 4 != 0)
            {
                result = response_error(status, 422, "Invalid image chunk");
                goto done;
            }
            gsize decoded_size = 0;
            guchar *decoded = g_base64_decode(encoded, &decoded_size);
            if (!decoded || decoded_size == 0 || decoded_size > IMPORT_CHUNK_BYTES ||
                decoded_size > s_import.expected - s_import.received ||
                !write_chunk(s_import.fd, decoded, decoded_size))
            {
                g_free(decoded);
                image_import_cleanup();
                result = response_error(status, 422, "Image transfer failed");
                goto done;
            }
            g_free(decoded);
            s_import.received += decoded_size;
            *status = 200;
            result = strdup("{}\n");
        }
        else if (op && strcmp(op, "finish") == 0)
        {
            int complete = s_import.received == s_import.expected;
            if (complete && fchmod(s_import.fd, 0644) != 0)
                complete = 0;
            if (complete && fsync(s_import.fd) != 0)
                complete = 0;
            if (close(s_import.fd) != 0)
                complete = 0;
            s_import.fd = -1;
            if (!complete)
            {
                image_import_cleanup();
                result = response_error(status, 422, "Incomplete image upload");
                goto done;
            }
            char widget_path[CONFIG_MAX_PATH_LEN];
            const char *target = kind == IMPORT_BACKGROUND ? USER_BACKGROUND_IMAGE_PATH :
                                                           USER_SHUTDOWN_IMAGE_PATH;
            if (kind == IMPORT_WIDGET)
            {
                widget_image_path(s_import.id, widget_path, sizeof(widget_path));
                target = widget_path;
            }
            /* Widget files can be shared by multiple saved layouts. Publish each
               import under a fresh ID without overwriting an existing asset. */
            if (!image_file_is_supported(temp_path) ||
                (kind == IMPORT_WIDGET ? link(temp_path, target) : rename(temp_path, target)) != 0)
            {
                image_import_cleanup();
                result = response_error(status, 422, "Unsupported image or cannot save it");
                goto done;
            }
            json_t *reply = kind == IMPORT_WIDGET ? json_pack("{s:s}", "id", s_import.id) :
                                                  json_pack("{s:s}", "path", target);
            image_import_cleanup();
            int dir_fd = open(DEFAULT_COOLERDASH_PLUGIN_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (dir_fd >= 0)
            {
                (void)fsync(dir_fd);
                close(dir_fd);
            }
            *status = 200;
            result = reply ? json_dumps(reply, JSON_COMPACT) : NULL;
            json_decref(reply);
        }
        else if (op && strcmp(op, "cancel") == 0)
        {
            image_import_cleanup();
            *status = 200;
            result = strdup("{}\n");
        }
        else
            result = response_error(status, 422, "Unknown import action");
    }
done:
    json_decref(root);
    return result;
}

char *shutdown_image_import_json(const char *body, size_t length, int *status)
{
    return image_import_json(body, length, status, IMPORT_SHUTDOWN);
}

char *background_image_import_json(const char *body, size_t length, int *status)
{
    return image_import_json(body, length, status, IMPORT_BACKGROUND);
}

char *widget_image_import_json(const char *body, size_t length, int *status)
{
    return image_import_json(body, length, status, IMPORT_WIDGET);
}
