/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include "plugin_api.h"

#include <curl/curl.h>
#include <fcntl.h>
#include <fontconfig/fontconfig.h>
#include <jansson.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../device/config.h"
#include "../device/images.h"
#include "../file_io.h"
#include "../mods/display.h"
#include "../mods/elements.h"
#include "../mods/preview.h"
#include "../mods/shutdown_test.h"
#include "cc_conf.h"
#include "device_info.h"
#include "update.h"

#define PREVIEW_REQUEST_LIMIT (64U * 1024U)

static struct
{
    char image_action_key[IMAGE_NONCE_SIZE];
    int image_actions_enabled;
    char background[CONFIG_MAX_PATH_LEN];
    char shutdown[CONFIG_MAX_PATH_LEN];
} s_plugin_config;
static pthread_mutex_t s_plugin_config_mutex = PTHREAD_MUTEX_INITIALIZER;

void plugin_api_refresh_image_action_key(const char *config_path, Config *config)
{
    char key[IMAGE_NONCE_SIZE] = {0};
    const char *completed = config->lcd_update_status > 0 ? config->lcd_update_id : NULL;
    if (!generate_image_nonce(key) || !save_image_action_key(config_path, key, completed))
    {
        key[0] = '\0';
        log_message(LOG_WARNING, "Image actions unavailable: could not publish authorization in config.json");
        if (completed && completed[0])
            config->lcd_update_status = -1;
    }
    (void)pthread_mutex_lock(&s_plugin_config_mutex);
    SAFE_STRCPY(s_plugin_config.image_action_key, key);
    (void)pthread_mutex_unlock(&s_plugin_config_mutex);
}

void plugin_api_publish_config(const Config *config, int authorize_image_actions)
{
    (void)pthread_mutex_lock(&s_plugin_config_mutex);
    s_plugin_config.image_actions_enabled = authorize_image_actions;
    SAFE_STRCPY(s_plugin_config.background, config->paths_image_background);
    SAFE_STRCPY(s_plugin_config.shutdown, config->paths_image_shutdown);
    (void)pthread_mutex_unlock(&s_plugin_config_mutex);
}

static int plugin_image_allowed(const char *path, int background)
{
    if (!path || path[0] != '/')
        return 0;
    const char *imported = background ? USER_BACKGROUND_IMAGE_PATH : USER_SHUTDOWN_IMAGE_PATH;
    if (strcmp(path, imported) == 0 || (!background && strcmp(path, DEFAULT_SHUTDOWN_IMAGE_PATH) == 0))
        return 1;

    (void)pthread_mutex_lock(&s_plugin_config_mutex);
    int allowed = strcmp(path, background ? s_plugin_config.background : s_plugin_config.shutdown) == 0;
    (void)pthread_mutex_unlock(&s_plugin_config_mutex);
    return allowed;
}

static char *get_font_families_json(void)
{
    FcPattern *pattern = NULL;
    FcObjectSet *objects = NULL;
    FcFontSet *fonts = NULL;
    FcStrSet *families = NULL;
    FcStrList *family_list = NULL;
    json_t *array = NULL;
    json_t *root = NULL;
    char *payload = NULL;

    pattern = FcPatternCreate();
    objects = FcObjectSetBuild(FC_FAMILY, NULL);
    if (!pattern || !objects)
        goto cleanup;

    fonts = FcFontList(NULL, pattern, objects);
    families = FcStrSetCreate();
    if (!fonts || !families)
        goto cleanup;

    for (int i = 0; i < fonts->nfont; i++)
    {
        for (int index = 0;; index++)
        {
            FcChar8 *family = NULL;
            if (FcPatternGetString(fonts->fonts[i], FC_FAMILY, index, &family) !=
                FcResultMatch)
                break;
            if (family[0] != '\0' && !FcStrSetAdd(families, family))
                goto cleanup;
        }
    }

    family_list = FcStrListCreate(families);
    array = json_array();
    if (!family_list || !array)
        goto cleanup;

    const FcChar8 *family;
    while ((family = FcStrListNext(family_list)) != NULL)
    {
        json_t *name = json_string((const char *)family);
        if (!name)
            goto cleanup;
        int append_result = json_array_append(array, name);
        json_decref(name);
        if (append_result != 0)
            goto cleanup;
    }

    root = json_object();
    if (!root || json_object_set(root, "fonts", array) != 0)
        goto cleanup;
    payload = json_dumps(root, JSON_COMPACT);

cleanup:
    json_decref(root);
    json_decref(array);
    if (family_list)
        FcStrListDone(family_list);
    if (families)
        FcStrSetDestroy(families);
    if (fonts)
        FcFontSetDestroy(fonts);
    if (objects)
        FcObjectSetDestroy(objects);
    if (pattern)
        FcPatternDestroy(pattern);
    return payload;
}

static char *render_plugin_preview(const char *json, size_t json_length)
{
    if (!json || json_length == 0 || json_length > PREVIEW_REQUEST_LIMIT)
        return NULL;

    char temp_dir[] = "/tmp/coolerdash-preview-XXXXXX";
    if (!mkdtemp(temp_dir))
        return NULL;
    char config_path[CONFIG_MAX_PATH_LEN];
    int path_length = snprintf(config_path, sizeof(config_path), "%s/config.json",
                               temp_dir);
    if (path_length <= 0 || (size_t)path_length >= sizeof(config_path))
    {
        rmdir(temp_dir);
        return NULL;
    }
    int config_fd = open(config_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (config_fd < 0)
    {
        rmdir(temp_dir);
        return NULL;
    }

    Config preview = {0};
    int written = write_all(config_fd, json, json_length);
    if (close(config_fd) != 0)
        written = 0;
    const int loaded = written && load_plugin_config_read_only(&preview, config_path);
    unlink(config_path);
    rmdir(temp_dir);
    if (!loaded || preview.invalid_custom_layout)
        return NULL;
    if (preview.paths_image_background[0] &&
        !plugin_image_allowed(preview.paths_image_background, 1))
        return NULL;

    int width, height;
    char device_name[CONFIG_MAX_STRING_LEN];
    device_info_get_display(&width, &height, device_name, sizeof(device_name));
    return render_preview_json(&preview, width, height, device_name);
}

static int request_has_image_action_key(const char *request)
{
    const char *end = strstr(request, "\r\n\r\n");
    const char *line = strstr(request, "\r\n");
    const char *token = NULL;
    size_t length = 0;
    while (line && end && line < end)
    {
        line += 2;
        const char *next = strstr(line, "\r\n");
        if (!next || next > end)
            break;
        if (next - line >= 14 && strncasecmp(line, "Authorization:", 14) == 0)
        {
            if (token)
                return 0;
            const char *value = line + 14;
            value += strspn(value, " \t");
            if (next - value <= 7 || strncasecmp(value, "Bearer ", 7) != 0)
                return 0;
            token = value + 7;
            const char *last = next;
            while (last > token && (last[-1] == ' ' || last[-1] == '\t'))
                last--;
            length = (size_t)(last - token);
        }
        line = next;
    }
    if (!length)
        return 0;

    unsigned int diff = 0;
    (void)pthread_mutex_lock(&s_plugin_config_mutex);
    const int same_length = s_plugin_config.image_actions_enabled &&
                            length == strlen(s_plugin_config.image_action_key);
    if (same_length)
        for (size_t i = 0; i < length; i++)
            diff |= (unsigned char)token[i] ^ (unsigned char)s_plugin_config.image_action_key[i];
    (void)pthread_mutex_unlock(&s_plugin_config_mutex);
    return same_length && diff == 0;
}

static char *queue_shutdown_test_json(const char *body, size_t length,
                                      int *http_status,
                                      const PluginHttpConnection *connection)
{
    json_error_t error;
    json_t *root = json_loadb(body, length, JSON_REJECT_DUPLICATES, &error);
    if (!root)
    {
        *http_status = 422;
        return strdup("{\"error\":\"Invalid test request\"}");
    }
    const char *path = json_string_value(json_object_get(root, "path"));
    json_t *rotation_value = json_object_get(root, "rotation");
    if (!plugin_image_allowed(path, 0) ||
        !image_file_is_supported(path) || !json_is_integer(rotation_value) ||
        json_integer_value(rotation_value) < 0 ||
        json_integer_value(rotation_value) > 359)
    {
        *http_status = 422;
        json_decref(root);
        return strdup("{\"error\":\"Image is missing, unreadable, or unsupported\"}");
    }
    const ShutdownTestResult result =
        shutdown_test_submit(path, (int)json_integer_value(rotation_value), &connection->deadline);
    json_decref(root);
    if (result == SHUTDOWN_TEST_BUSY)
    {
        *http_status = 409;
        return strdup("{\"error\":\"LCD test already running\"}");
    }
    if (!connection->is_running() || result == SHUTDOWN_TEST_UNAVAILABLE)
        return NULL;
    if (result == SHUTDOWN_TEST_STREAMING)
    {
        *http_status = 409;
        return strdup("{\"error\":\"The shutdown image test is unavailable during direct LCD streaming\"}");
    }
    int success = result == SHUTDOWN_TEST_SHOWN;
    *http_status = success ? 200 : 502;
    return strdup(success ? "{\"shown\":true}" :
                  "{\"error\":\"LCD rejected the image\"}");
}

void plugin_api_handle_request(const PluginHttpConnection *connection)
{
    size_t content_length;
    const char *request_body;
    char *request = plugin_http_read_request(connection, &request_body, &content_length);
    if (!request)
        return;

    const char *status = "200 OK";
    char body[2048] = "{}\n";
    size_t body_length = strlen(body);
    const char *response_body = body;
    char *dynamic_body = NULL;

    if (strncmp(request, "POST /shutdown-import HTTP/", 27) == 0 ||
             strncmp(request, "POST /background-import HTTP/", 29) == 0 ||
             strncmp(request, "POST /shutdown-test HTTP/", 25) == 0)
    {
        if (!request_has_image_action_key(request))
        {
            status = "403 Forbidden";
            response_body = "{\"error\":\"Image authorization expired. Try again.\"}";
            body_length = strlen(response_body);
        }
        else
        {
            int code = 422;
            if (content_length > 0)
            {
                if (strncmp(request, "POST /shutdown-import HTTP/", 27) == 0)
                    dynamic_body = shutdown_image_import_json(request_body,
                                                              content_length, &code);
                else if (strncmp(request, "POST /background-import HTTP/", 29) == 0)
                    dynamic_body = background_image_import_json(request_body,
                                                                content_length, &code);
                else if (content_length <= PREVIEW_REQUEST_LIMIT)
                    dynamic_body = queue_shutdown_test_json(request_body,
                                                            content_length, &code, connection);
            }
            if (code == 200)
                status = "200 OK";
            else if (code == 409)
                status = "409 Conflict";
            else if (code == 413)
                status = "413 Content Too Large";
            else if (code == 502)
                status = "502 Bad Gateway";
            else
                status = "422 Unprocessable Content";
            if (dynamic_body)
                body_length = strlen(dynamic_body);
        }
    }
    else if (strncmp(request, "GET /status HTTP/", 17) == 0)
    {
        int status_fd = open(UPDATE_STATUS_PATH, O_RDONLY);
        if (status_fd >= 0)
        {
            ssize_t read_length = read(status_fd, body, sizeof(body) - 1);
            close(status_fd);
            if (read_length > 0)
            {
                body[read_length] = '\0';
                body_length = (size_t)read_length;
            }
        }
    }
    else if (strncmp(request, "GET /device-info HTTP/", 22) == 0 ||
             strncmp(request, "GET /device-info?brightness HTTP/", 33) == 0)
    {
        long timeout = 0;
        if (request[sizeof("GET /device-info") - 1] == '?')
        {
            const int remaining = plugin_http_time_left_ms(&connection->deadline);
            timeout = remaining > 1550 ? 1500 : remaining - 50;
        }
        size_t json_length = device_info_write_json(body, sizeof(body), timeout);
        if (json_length > 0)
            body_length = json_length;
    }
    else if (strncmp(request, "GET /background-preview?path=", 29) == 0)
    {
        const char *encoded = request + 29;
        const char *end = strchr(encoded, ' ');
        int decoded_length = 0;
        char *path = end ? curl_easy_unescape(NULL, encoded, (int)(end - encoded),
                                             &decoded_length) : NULL;
        char *image = NULL;
        if (path && decoded_length > 0 && decoded_length < CONFIG_MAX_PATH_LEN &&
            strlen(path) == (size_t)decoded_length &&
            (plugin_image_allowed(path, 1) || plugin_image_allowed(path, 0)))
            image = image_file_preview_data_uri(path);
        curl_free(path);
        if (image)
        {
            json_t *root = json_pack("{s:s}", "image", image);
            if (root)
            {
                dynamic_body = json_dumps(root, JSON_COMPACT);
                json_decref(root);
            }
            free(image);
        }
        if (dynamic_body)
            body_length = strlen(dynamic_body);
        else
            status = "422 Unprocessable Content";
    }
    else if (strncmp(request, "POST /render-preview HTTP/", 26) == 0)
    {
        if (content_length > 0 && content_length <= PREVIEW_REQUEST_LIMIT)
            dynamic_body = render_plugin_preview(request_body, content_length);
        if (dynamic_body)
            body_length = strlen(dynamic_body);
        else
            status = "422 Unprocessable Content";
    }
    else if (strncmp(request, "GET /presets HTTP/", 18) == 0)
    {
        response_body = layout_presets_json;
        body_length = strlen(response_body);
    }
    else if (strncmp(request, "GET /fonts HTTP/", 16) == 0)
    {
        dynamic_body = get_font_families_json();
        if (dynamic_body)
            body_length = strlen(dynamic_body);
        else
            status = "500 Internal Server Error";
    }
    else
    {
        status = "404 Not Found";
    }

    plugin_http_send_response(connection, status,
                              dynamic_body ? dynamic_body : response_body, body_length);
    free(dynamic_body);
    free(request);
}
