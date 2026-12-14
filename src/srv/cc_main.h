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

#include "../device/config.h"
#include "cc_http.h"

// Basic constants
#define CC_UID_SIZE 128
#define CC_URL_SIZE 512
#define CC_BEARER_HEADER_SIZE (CONFIG_MAX_TOKEN_LEN + 32)
#define CC_CONNECT_TIMEOUT_SECONDS 3L
#define CC_REQUEST_TIMEOUT_SECONDS 10L

void cc_note_device_request_result(CURLcode result, long status);
void cc_request_cache_refresh(void);
int cc_cache_refresh_pending(void);
void cc_clear_cache_refresh(void);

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
