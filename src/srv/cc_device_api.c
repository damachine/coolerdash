/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/* CoolerControl device and saved LCD settings requests. */

#define _POSIX_C_SOURCE 200112L

#include <stdio.h>
#include <string.h>
#include "cc_device_internal.h"
#include "cc_main.h"

/**
 * @brief Configure CURL options for device cache request.
 */
static int configure_device_cache_curl(CURL *curl, const Config *config,
                                        const char *url,
                                        http_response *chunk,
                                        struct curl_slist **headers)
{
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, cc_write_response);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, chunk);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, CC_CONNECT_TIMEOUT_SECONDS);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, CC_REQUEST_TIMEOUT_SECONDS);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    if (!config->access_token[0])
        return 0;

    char bearer[CC_BEARER_HEADER_SIZE];
    const int length = snprintf(bearer, sizeof(bearer), "Authorization: Bearer %s",
                                config->access_token);
    if (length < 0 || (size_t)length >= sizeof(bearer))
        return 0;

    return cc_append_header(headers, bearer) &&
           cc_append_header(headers, "Accept: application/json") &&
           curl_easy_setopt(curl, CURLOPT_HTTPHEADER, *headers) == CURLE_OK;
}

/**
 * @brief Use the candidate configuration for a device API request.
 */
static long request_device_data(const Config *config, const char *path,
                                http_response *chunk, int local_only, int check_write)
{
    if (!config)
        return 0;

    CURL *curl = curl_easy_init();
    if (!curl)
        return 0;

    char url[CC_URL_SIZE];
    int ret = snprintf(url, sizeof(url), "%s%s", config->daemon_address, path);
    if (ret >= (int)sizeof(url) || ret < 0)
    {
        curl_easy_cleanup(curl);
        return 0;
    }

    if (!cc_init_response_buffer(chunk, 4096))
    {
        curl_easy_cleanup(curl);
        return 0;
    }
    struct curl_slist *headers = NULL;
    if (!configure_device_cache_curl(curl, config, url, chunk, &headers))
    {
        curl_slist_free_all(headers);
        cc_cleanup_response_buffer(chunk);
        curl_easy_cleanup(curl);
        return 0;
    }
    if (local_only)
    {
        curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
        /* A local LCD ownership check must not hold up stream teardown. */
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 1L);
    }

    if (check_write)
    {
        if (!cc_append_header(&headers, "Content-Type: application/json"))
        {
            curl_slist_free_all(headers);
            cc_cleanup_response_buffer(chunk);
            curl_easy_cleanup(curl);
            return 0;
        }
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
        /* LcdSettings requires an object. The extractor rejects null before
         * the handler can change the LCD, after write authorization. */
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "null");
    }

    CURLcode result = cc_perform_request(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    char *peer = NULL;
    if (local_only)
        curl_easy_getinfo(curl, CURLINFO_PRIMARY_IP, &peer);
    const int peer_allowed = !local_only ||
        (peer && (strncmp(peer, "127.", 4) == 0 || strcmp(peer, "::1") == 0));
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return result == CURLE_OK && peer_allowed ? status : 0;
}

json_t *cc_fetch_device_settings(const Config *config, const char *uid, int local_only)
{
    char path[CC_URL_SIZE];
    int length = snprintf(path, sizeof(path), "/devices/%s/settings", uid);
    if (length < 0 || (size_t)length >= sizeof(path))
        return NULL;

    http_response response = {0};
    const long status = request_device_data(config, path, &response, local_only, 0);
    json_t *root = status == 200 ? json_loadb(response.data, response.size, 0, NULL) : NULL;
    cc_cleanup_response_buffer(&response);
    json_t *settings = json_object_get(root, "settings");
    json_incref(settings);
    json_decref(root);
    return settings;
}

json_t *cc_fetch_lcd_setting(const Config *config, const char *uid, const char *channel)
{
    json_t *settings = cc_fetch_device_settings(config, uid, 0);
    if (!json_is_array(settings))
    {
        if (!cc_is_stopping())
            log_message(LOG_WARNING, "Cannot read saved CoolerControl LCD settings for the preview");
        json_decref(settings);
        return NULL;
    }
    json_t *lcd = NULL;
    size_t index;
    json_t *setting;
    json_array_foreach(settings, index, setting)
    {
        const char *name = json_string_value(json_object_get(setting, "channel_name"));
        if (name && strcmp(name, channel) == 0)
        {
            lcd = json_incref(json_object_get(setting, "lcd"));
            break;
        }
    }
    json_decref(settings);
    return lcd;
}

int cc_verify_lcd_write_access(const Config *config, const json_t *lcd)
{
    char uid[CC_UID_SIZE] = {0};
    cc_safe_strcpy(uid, sizeof(uid), json_string_value(json_object_get(lcd, "uid")));
    const char *channel;
    cc_lcd_info(lcd, &channel);
    if (!uid[0] || !channel)
        return 0;

    char path[CC_URL_SIZE];
    int length = snprintf(path, sizeof(path), "/devices/%s/settings/%s/lcd?log=false", uid, channel);
    if (length < 0 || (size_t)length >= sizeof(path))
        return 0;

    http_response chunk = {0};
    long status = request_device_data(config, path, &chunk, 0, 1);
    cc_cleanup_response_buffer(&chunk);
    if (status == 400 || status == 422)
        return 1;
    if (!cc_is_stopping())
        log_message(LOG_WARNING, "Pending token: LCD write access could not be verified (HTTP %ld)", status);
    return 0;
}

json_t *cc_fetch_devices(const Config *config, int local_only)
{
    http_response chunk = {0};
    if (request_device_data(config, "/devices", &chunk, local_only, 0) != 200)
    {
        cc_cleanup_response_buffer(&chunk);
        return NULL;
    }

    json_t *root = json_loadb(chunk.data, chunk.size, JSON_REJECT_DUPLICATES, NULL);
    cc_cleanup_response_buffer(&chunk);
    json_t *devices = json_object_get(root, "devices");
    if (json_is_array(devices))
        json_incref(devices);
    else
        devices = NULL;
    json_decref(root);
    return devices;
}

int cc_supports_temporary_lcd(const Config *config)
{
    http_response response = {0};
    const long status = request_device_data(config, "/health", &response, 1, 0);
    json_t *root = status == 200 ? json_loadb(response.data, response.size, 0, NULL) : NULL;
    cc_cleanup_response_buffer(&response);
    const char *version = json_string_value(json_object_get(json_object_get(root, "details"),
                                                           "version"));
    /* Only these stable series have been verified to preserve saved LCD settings. */
    const int supported = version &&
        (strncmp(version, "5.1.", 4) == 0 || strncmp(version, "5.2.", 4) == 0) &&
        version[4] && version[4 + strspn(version + 4, "0123456789")] == '\0';
    json_decref(root);
    return supported;
}
