/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/**
 * @brief Session management, authentication, LCD image upload.
 * @details HTTP client for CoolerControl REST API.
 */

#define _GNU_SOURCE

// Include necessary headers
// cppcheck-suppress-begin missingIncludeSystem
#include <curl/curl.h>
#include <jansson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
// cppcheck-suppress-end missingIncludeSystem

// Include project headers
#include "../device/config.h"
#include "../file_io.h"
#include "../mods/display.h"
#include "cc_conf.h"
#include "cc_main.h"

#define CC_GIF_UPLOAD_TIMEOUT_SECONDS 15L

static int (*running_check)(void);
static int cache_refresh_pending;
static int lcd_settings_applied;

void cc_note_device_request_result(CURLcode result, long status)
{
    if (!cc_is_stopping() && result != CURLE_ABORTED_BY_CALLBACK &&
        (result != CURLE_OK || status == 404 || status >= 500))
        __atomic_store_n(&cache_refresh_pending, 1, __ATOMIC_RELAXED);
}

int cc_cache_refresh_pending(void)
{
    return __atomic_load_n(&cache_refresh_pending, __ATOMIC_RELAXED);
}

void cc_clear_cache_refresh(void)
{
    /* A recovered device may have lost its LCD settings. */
    lcd_settings_applied = 0;
    __atomic_store_n(&cache_refresh_pending, 0, __ATOMIC_RELAXED);
}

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

/**
 * @brief Initialize HTTP response buffer with specified capacity.
 * @details Allocates memory for HTTP response data with proper initialization.
 */
int cc_init_response_buffer(http_response *response, size_t initial_capacity)
{
    if (!response || initial_capacity == 0 ||
        initial_capacity > CC_MAX_SAFE_ALLOC_SIZE)
    {
        return 0;
    }

    response->data = malloc(initial_capacity);
    if (!response->data)
    {
        response->size = 0;
        response->capacity = 0;
        return 0;
    }

    response->size = 0;
    response->capacity = initial_capacity;
    response->data[0] = '\0';
    return 1;
}

/**
 * @brief Cleanup HTTP response buffer and free memory.
 * @details Properly frees allocated memory and resets buffer state.
 */
void cc_cleanup_response_buffer(http_response *response)
{
    if (!response)
    {
        return;
    }

    if (response->data)
    {
        free(response->data);
        response->data = NULL;
    }
    response->size = 0;
    response->capacity = 0;
}

/**
 * @brief Structure to hold CoolerControl session state.
 * @details Contains the CURL handle, cookie jar path, and session
 * initialization status.
 */
typedef struct
{
    CURL *curl_handle;
    char access_token[CC_BEARER_HEADER_SIZE];
    int session_initialized;
} CoolerControlSession;

/**
 * @brief Global CoolerControl session state.
 * @details Holds the state of the CoolerControl session, including the CURL
 * handle and session initialization status.
 */
static CoolerControlSession cc_session = {
    .curl_handle = NULL, .access_token = {0}, .session_initialized = 0};

/**
 * @brief Reallocate response buffer if needed.
 * @details Grows buffer capacity using exponential growth strategy.
 */
static int reallocate_response_buffer(http_response *response,
                                      size_t required_size)
{
    const size_t new_capacity = (required_size > response->capacity * 3 / 2)
                                    ? required_size
                                    : response->capacity * 3 / 2;

    char *ptr = realloc(response->data, new_capacity);
    if (!ptr)
    {
        log_message(LOG_ERROR,
                    "Memory allocation failed for response data: %zu bytes",
                    new_capacity);
        free(response->data);
        response->data = NULL;
        response->size = 0;
        response->capacity = 0;
        return 0;
    }

    response->data = ptr;
    response->capacity = new_capacity;
    return 1;
}

/**
 * @brief Callback for libcurl to write received data into a buffer.
 * @details This function is called by libcurl to write the response data into a
 * dynamically allocated buffer with automatic reallocation when needed.
 */
size_t write_callback(const void *contents, size_t size, size_t nmemb,
                      http_response *response)
{
    const size_t realsize = size * nmemb;
    const size_t new_size = response->size + realsize + 1;

    if (new_size > response->capacity)
    {
        if (!reallocate_response_buffer(response, new_size))
            return 0;
    }

    if (realsize > 0)
    {
        memmove(response->data + response->size, contents, realsize);
        response->size += realsize;
        response->data[response->size] = '\0';
    }

    return realsize;
}

/**
 * @brief Validate snprintf result for buffer overflow.
 * @details Checks if snprintf truncated output.
 */
static int validate_snprintf(int written, size_t buffer_size, char *buffer)
{
    if (written < 0 || (size_t)written >= buffer_size)
    {
        buffer[buffer_size - 1] = '\0';
        return 0;
    }
    return 1;
}

/**
 * @brief Creates the CoolerControl Easy handle and stores its Bearer header.
 */
int init_coolercontrol_session(const Config *config)
{
    if (!config || config->access_token[0] == '\0')
    {
        log_message(LOG_ERROR,
                    "CoolerControl access token missing; token-only authentication is required");
        return 0;
    }

    char bearer[CC_BEARER_HEADER_SIZE];
    int written = snprintf(bearer, sizeof(bearer), "Authorization: Bearer %s",
                           config->access_token);
    if (!validate_snprintf(written, sizeof(bearer), bearer))
    {
        log_message(LOG_ERROR, "Access token header exceeds maximum size");
        return 0;
    }

    if (!cc_session.curl_handle)
        cc_session.curl_handle = curl_easy_init();
    if (!cc_session.curl_handle)
        return 0;

    SAFE_STRCPY(cc_session.access_token, bearer);
    cc_session.session_initialized = 1;
    log_message(LOG_STATUS, "Session initialized using Bearer token");
    return 1;
}

/**
 * @brief Checks if the CoolerControl session is initialized.
 * @details This function returns whether the session has been successfully
 * initialized and is ready for use.
 */
int is_session_initialized(void) { return cc_session.session_initialized; }

/**
 * @brief Clears the CoolerControl session for reload or shutdown.
 */
void reset_coolercontrol_session(void)
{
    if (cc_session.curl_handle)
    {
        curl_easy_cleanup(cc_session.curl_handle);
        cc_session.curl_handle = NULL;
    }

    cc_session.session_initialized = 0;
    cc_session.access_token[0] = '\0';
}

/**
 * @brief Returns the active Bearer auth header string (or empty string).
 */
const char *get_session_access_token(void)
{
    return cc_session.access_token;
}

/**
 * @brief Reset CURL options after a request to prepare for the next one.
 * @details Clears all request-specific CURL options (URL, body, headers, etc.).
 */
static void reset_curl_request_options(void)
{
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_POSTFIELDS, NULL);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_MIMEPOST, NULL);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_CUSTOMREQUEST, NULL);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_WRITEFUNCTION, NULL);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_WRITEDATA, NULL);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_HTTPHEADER, NULL);
}

/**
 * @brief Validate upload request parameters.
 * @details Checks all required parameters for LCD upload.
 */
static int validate_upload_params(const char *image_path,
                                  const char *device_uid)
{
    if (!cc_session.curl_handle || !image_path || !device_uid ||
        !cc_session.session_initialized)
    {
        log_message(LOG_ERROR, "Invalid parameters or session not initialized");
        return 0;
    }
    return 1;
}

/**
 * @brief Check LCD upload response.
 * @details Validates CURL result and HTTP response code for LCD upload.
 */
static int check_upload_response(CURLcode res, long http_response_code,
                                 const http_response *response, int refresh_device)
{
    if (res == CURLE_OK && (http_response_code == 200 || http_response_code == 204))
        return 1;
    if (res == CURLE_ABORTED_BY_CALLBACK)
        return 0;

    if (refresh_device)
        cc_note_device_request_result(res, http_response_code);
    log_message(LOG_ERROR, "LCD upload failed: CURL code %d, HTTP code %ld", res,
                http_response_code);
    if (response->data && response->size > 0)
    {
        response->data[response->size] = '\0';
        log_message(LOG_ERROR, "Server response: %s", response->data);
    }
    return 0;
}

static int send_lcd_frame(const char *upload_url, const char *image_path,
                          const char *setting, int value)
{
    json_t *body = json_pack("{s:s,s:[]}", "mode", "image", "colors");
    if (!body ||
        (image_path && json_object_set_new(body, "image_file_processed", json_string(image_path)) != 0) ||
        (setting && json_object_set_new(body, setting, json_integer(value)) != 0))
    {
        log_message(LOG_ERROR, "Failed to create JSON object for LCD settings");
        json_decref(body);
        return 0;
    }

    char *json_str = json_dumps(body, JSON_COMPACT);
    json_decref(body);
    if (!json_str)
    {
        log_message(LOG_ERROR, "Failed to serialize LCD settings JSON");
        return 0;
    }

    http_response response = {0};
    if (!cc_init_response_buffer(&response, 4096))
    {
        log_message(LOG_ERROR, "Failed to initialize response buffer");
        free(json_str);
        return 0;
    }

    // Configure CURL for JSON PUT request
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_URL, upload_url);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_POSTFIELDS, json_str);
    curl_easy_setopt(
        cc_session.curl_handle, CURLOPT_WRITEFUNCTION,
        (size_t (*)(const void *, size_t, size_t, void *))write_callback);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_CONNECTTIMEOUT,
                     CC_CONNECT_TIMEOUT_SECONDS);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_TIMEOUT,
                     CC_REQUEST_TIMEOUT_SECONDS);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_NOSIGNAL, 1L);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "User-Agent: CoolerDash/1.0");
    headers = curl_slist_append(headers, "Accept: application/json");
    headers = curl_slist_append(headers, cc_session.access_token);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_HTTPHEADER, headers);

    CURLcode res = cc_perform_request(cc_session.curl_handle);
    long http_response_code = -1;
    curl_easy_getinfo(cc_session.curl_handle, CURLINFO_RESPONSE_CODE,
                      &http_response_code);

    int success = check_upload_response(res, http_response_code, &response, 1);

    // Cleanup
    cc_cleanup_response_buffer(&response);
    if (headers)
        curl_slist_free_all(headers);
    free(json_str);
    reset_curl_request_options();

    return success;
}

static int live_lcd_url(const Config *config, const char *device_uid, char url[CC_URL_SIZE])
{
    const char *lcd_channel = get_cached_lcd_channel(config);
    if (!lcd_channel)
    {
        log_message(LOG_ERROR, "No LCD channel available for image update");
        return 0;
    }

    int written = snprintf(url, CC_URL_SIZE,
                           "%s/devices/%s/settings/%s/lcd?log=false",
                           config->daemon_address, device_uid, lcd_channel);
    if (!validate_snprintf(written, CC_URL_SIZE, url))
    {
        log_message(LOG_ERROR, "LCD settings URL truncated");
        return 0;
    }
    return 1;
}

/** @brief Send the live image path through CoolerControl's transient LCD settings endpoint. */
int send_image_to_lcd(const Config *config, const char *image_path,
                      const char *device_uid)
{
    char upload_url[CC_URL_SIZE];
    if (!validate_upload_params(image_path, device_uid) ||
        !live_lcd_url(config, device_uid, upload_url))
        return 0;

    if (lcd_settings_applied)
        lcd_settings_applied = send_lcd_frame(upload_url, image_path, NULL, 0);
    else
    {
        /* Kraken orientation writes include brightness, so set brightness last. */
        lcd_settings_applied = send_lcd_frame(upload_url, image_path, "orientation", 0) &&
                               send_lcd_frame(upload_url, image_path, "brightness", config->lcd_brightness);
    }

    return lcd_settings_applied;
}

static int add_lcd_form_field(curl_mime *mime, const char *name,
                              const char *value)
{
    curl_mimepart *part = curl_mime_addpart(mime);
    return part && curl_mime_name(part, name) == CURLE_OK &&
           curl_mime_data(part, value, CURL_ZERO_TERMINATED) == CURLE_OK;
}

static size_t write_lcd_image_response(char *contents, size_t size,
                                       size_t count, void *userdata)
{
    http_response *response = userdata;
    if (size && count > (DISPLAY_IMAGE_MAX_BYTES - response->size) / size)
        return 0;
    return write_callback(contents, size, count, response);
}

typedef enum
{
    LCD_IMAGE_PROCESS,
    LCD_IMAGE_SHUTDOWN,
    LCD_IMAGE_PREVIEW,
} LcdImageUpload;

static int upload_lcd_image(const Config *config, const char *image_path,
                            const char *device_uid, const char *mime_type,
                            LcdImageUpload upload, http_response *processed)
{
    if (!validate_upload_params(image_path, device_uid))
        return 0;
    const char *lcd_channel = get_cached_lcd_channel(config);
    if (!lcd_channel)
    {
        log_message(LOG_WARNING, "No LCD channel available for image upload");
        return 0;
    }

    const int shutdown = upload == LCD_IMAGE_SHUTDOWN;
    const int save = upload != LCD_IMAGE_PROCESS;
    char brightness[24] = {0}, orientation[24] = {0};
    if (shutdown)
    {
        snprintf(brightness, sizeof(brightness), "%u", (unsigned)config->lcd_brightness);
        snprintf(orientation, sizeof(orientation), "0");
    }
    else if (upload == LCD_IMAGE_PREVIEW)
    {
        /* The native preview is part of the saved Image setting. Keep its controls. */
        json_t *lcd = cc_fetch_lcd_setting(config, device_uid, lcd_channel);
        const char *mode = json_string_value(json_object_get(lcd, "mode"));
        if (!mode || strcmp(mode, "image") != 0)
        {
            json_decref(lcd);
            return 0;
        }
        json_t *value = json_object_get(lcd, "brightness");
        if (json_is_integer(value))
            snprintf(brightness, sizeof(brightness), "%" JSON_INTEGER_FORMAT, json_integer_value(value));
        value = json_object_get(lcd, "orientation");
        if (json_is_integer(value))
            snprintf(orientation, sizeof(orientation), "%" JSON_INTEGER_FORMAT, json_integer_value(value));
        json_decref(lcd);
    }
    char url[CC_URL_SIZE];
    int written = snprintf(url, sizeof(url),
                           "%s/devices/%s/settings/%s/lcd/%s",
                           config->daemon_address, device_uid, lcd_channel,
                           shutdown ? "shutdown-image" : "images");
    if (!validate_snprintf(written, sizeof(url), url))
    {
        log_message(LOG_ERROR, "LCD image upload URL truncated");
        return 0;
    }

    curl_mime *mime = curl_mime_init(cc_session.curl_handle);
    if (!mime)
    {
        log_message(LOG_ERROR, "Failed to initialize LCD image upload");
        return 0;
    }

    curl_mimepart *file = curl_mime_addpart(mime);
    if (!file || curl_mime_name(file, "images[]") != CURLE_OK ||
        curl_mime_filedata(file, image_path) != CURLE_OK ||
        curl_mime_type(file, mime_type) != CURLE_OK ||
        (save && (!add_lcd_form_field(mime, "mode", "image") ||
                  (brightness[0] && !add_lcd_form_field(mime, "brightness", brightness)) ||
                  (orientation[0] && !add_lcd_form_field(mime, "orientation", orientation)))))
    {
        log_message(LOG_ERROR, "Failed to prepare LCD image upload: %s", image_path);
        curl_mime_free(mime);
        return 0;
    }

    http_response response = {0};
    http_response *output = processed ? processed : &response;
    if (!cc_init_response_buffer(output, 4096))
    {
        curl_mime_free(mime);
        return 0;
    }

    struct curl_slist *headers = curl_slist_append(NULL, cc_session.access_token);
    if (!headers)
    {
        cc_cleanup_response_buffer(output);
        curl_mime_free(mime);
        return 0;
    }

    curl_easy_setopt(cc_session.curl_handle, CURLOPT_URL, url);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_CUSTOMREQUEST, save ? "PUT" : "POST");
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_MIMEPOST, mime);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_WRITEFUNCTION, write_lcd_image_response);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_WRITEDATA, output);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_CONNECTTIMEOUT,
                     CC_CONNECT_TIMEOUT_SECONDS);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_TIMEOUT,
                     shutdown ? CC_REQUEST_TIMEOUT_SECONDS : CC_GIF_UPLOAD_TIMEOUT_SECONDS);
    curl_easy_setopt(cc_session.curl_handle, CURLOPT_NOSIGNAL, 1L);

    CURLcode res = cc_perform_request(cc_session.curl_handle);
    long http_code = 0;
    curl_easy_getinfo(cc_session.curl_handle, CURLINFO_RESPONSE_CODE, &http_code);

    int success;
    if (processed)
    {
        success = res == CURLE_OK && http_code == 200;
        if (!success && res != CURLE_ABORTED_BY_CALLBACK)
            log_message(LOG_WARNING, "LCD image processing failed: CURL code %d, HTTP code %ld",
                        res, http_code);
    }
    else if (shutdown && res == CURLE_OK && http_code == 404)
    {
        log_message(LOG_INFO,
                    "CC shutdown image API not available (requires CC >= 4.3)");
        success = 1;
    }
    else
    {
        success = check_upload_response(res, http_code, &response, shutdown);
        if (success)
            log_message(LOG_STATUS, "%s", shutdown ? "Shutdown image registered with CoolerControl" :
                        "LCD image saved in CoolerControl");
    }

    reset_curl_request_options();
    cc_cleanup_response_buffer(&response);
    curl_slist_free_all(headers);
    curl_mime_free(mime);

    return success;
}

int send_gif_to_lcd(const Config *config, const char *path, const char *device_uid)
{
    char url[CC_URL_SIZE];
    if (!validate_upload_params(path, device_uid) || !live_lcd_url(config, device_uid, url))
        return 0;

    lcd_settings_applied = 0;

    /* PUT /lcd/images saves the setting. Use POST for processing and the live
     * endpoint for playback, just like live PNG frames. */
    http_response processed = {0};
    int success = upload_lcd_image(config, path, device_uid, "image/gif", LCD_IMAGE_PROCESS, &processed);
    if (!success || processed.size < 6 ||
        (memcmp(processed.data, "GIF89a", 6) != 0 && memcmp(processed.data, "GIF87a", 6) != 0))
    {
        cc_cleanup_response_buffer(&processed);
        return 0;
    }

    char gif_path[] = "/tmp/coolerdash-lcd-XXXXXX.gif";
    int fd = mkstemps(gif_path, 4);
    success = fd >= 0 && write_all(fd, processed.data, processed.size);
    cc_cleanup_response_buffer(&processed);
    if (fd < 0)
        return 0;
    if (close(fd) != 0)
        success = 0;
    if (success)
        success = send_lcd_frame(url, NULL, "orientation", config->display_rotation) &&
                  send_lcd_frame(url, gif_path, "brightness", config->lcd_brightness);
    unlink(gif_path);
    return success;
}

int register_lcd_shutdown_image_with_cc(const Config *config,
                                        const char *image_path,
                                        const char *device_uid)
{
    if (!validate_upload_params(image_path, device_uid))
        return 0;

    const char *mime_type = image_file_mime_type(image_path);
    if (!mime_type)
    {
        log_message(LOG_WARNING, "Cannot read supported shutdown image: %s", image_path);
        return 0;
    }

    return upload_lcd_image(config, image_path, device_uid, mime_type, LCD_IMAGE_SHUTDOWN, NULL);
}

int save_lcd_preview_image(const Config *config, const char *image_path, const char *device_uid)
{
    const char *mime_type = image_file_mime_type(image_path);
    if (!mime_type)
    {
        log_message(LOG_WARNING, "Cannot read supported LCD preview image: %s", image_path);
        return 0;
    }
    return upload_lcd_image(config, image_path, device_uid, mime_type, LCD_IMAGE_PREVIEW, NULL);
}
