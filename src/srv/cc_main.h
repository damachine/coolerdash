/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/**
 * @brief Session management, authentication, LCD image upload.
 */

#ifndef CC_MAIN_H
#define CC_MAIN_H

// Include necessary headers
// cppcheck-suppress-begin missingIncludeSystem
#include <stddef.h>
#include <stdint.h>
#include <curl/curl.h>
// cppcheck-suppress-end missingIncludeSystem

// Include project headers
#include "../device/config.h"

// Basic constants
#define CC_UID_SIZE 128
#define CC_URL_SIZE 512
#define CC_BEARER_HEADER_SIZE (CONFIG_MAX_TOKEN_LEN + 32)
#define CC_CONNECT_TIMEOUT_SECONDS 3L
#define CC_REQUEST_TIMEOUT_SECONDS 10L

// Maximum safe allocation size to prevent overflow
#define CC_MAX_SAFE_ALLOC_SIZE (SIZE_MAX / 2)

// Forward declarations to reduce compilation dependencies
struct Config;
struct curl_slist;

/** @brief Dynamic buffer for libcurl HTTP response data. */
typedef struct http_response
{
    char *data;
    size_t size;
    size_t capacity;
} http_response;

/** @brief Install the daemon's running check before starting any request threads. */
void cc_set_running_check(int (*check)(void));

int cc_is_stopping(void);
CURLcode cc_perform_request(CURL *curl);
void cc_note_device_request_result(CURLcode result, long status);
int cc_cache_refresh_pending(void);
void cc_clear_cache_refresh(void);

/** @brief Init HTTP response buffer. */
int cc_init_response_buffer(http_response *response, size_t initial_capacity);

/** @brief Free HTTP response buffer. */
void cc_cleanup_response_buffer(http_response *response);

/** @brief libcurl write callback — appends received data to response buffer. */
size_t write_callback(const void *contents, size_t size, size_t nmemb,
                      http_response *response);

/** @brief Create or update the session with libcurl already initialized by main. */
int init_coolercontrol_session(const struct Config *config);

/** @brief Returns 1 if session is ready for API calls. */
int is_session_initialized(void);

/** @brief Destroy the session's Easy handle at shutdown. */
void reset_coolercontrol_session(void);

/** @brief Returns active Bearer token (empty if not set). */
const char *get_session_access_token(void);

/** @brief Update LCD settings with a generated image path via JSON. */
int send_image_to_lcd(const struct Config *config, const char *image_path,
                      const char *device_uid);

/** @brief Send a complete GIF for native playback on the LCD. */
int send_gif_to_lcd(const struct Config *config, const char *path,
                    const char *device_uid);

/** @brief Register shutdown image with CC's native LCD shutdown image API (startup). */
int register_lcd_shutdown_image_with_cc(const struct Config *config,
                                        const char *image_path,
                                        const char *device_uid);

/** @brief Save an image for CoolerControl's LCD page when the channel uses Image mode. */
int save_lcd_preview_image(const struct Config *config, const char *image_path, const char *device_uid);

#endif // CC_MAIN_H
