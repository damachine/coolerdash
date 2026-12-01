/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

/**
 * @brief Daemon entry point: signal handling, version, main loop.
 */

// Define POSIX constants
#define _POSIX_C_SOURCE 200112L
#define _XOPEN_SOURCE 700

// Include necessary headers
// cppcheck-suppress-begin missingIncludeSystem
#include <errno.h>
#include <fcntl.h>
#include <fontconfig/fontconfig.h>
#include <jansson.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <curl/curl.h>
#include <time.h>
#include <unistd.h>
// cppcheck-suppress-end missingIncludeSystem

// Include project headers
#include "device/config.h"
#include "device/hwreport.h"
#include "device/profile.h"
#include "device/images.h"
#include "mods/display.h"
#include "mods/layout.h"
#include "mods/stream.h"
#include "srv/cc_conf.h"
#include "srv/cc_main.h"
#include "srv/cc_sensor.h"

// Security and performance constants
#define COOLERDASH_LOCK_NAME ".coolerdash.lock"
#define UPDATE_API_URL \
    "https://api.github.com/repos/damachine/coolerdash/releases/latest"
#define UPDATE_RESPONSE_LIMIT (64U * 1024U)
#define UPDATE_VERSION_SIZE 64
#define UPDATE_PATH_SIZE 4096
#define UPDATE_RETRY_ATTEMPTS 4
#define UPDATE_RETRY_DELAY_SECONDS 5
#define UPDATE_PROXY_PORT 11989
#define PLUGIN_REQUEST_TIMEOUT_SECONDS 5
#define PREVIEW_REQUEST_LIMIT (64U * 1024U)
#define IMPORT_REQUEST_LIMIT (512U * 1024U)
#ifndef UPDATE_STATUS_PATH
#define UPDATE_STATUS_PATH \
    DEFAULT_COOLERDASH_PLUGIN_DIR "/update-status.json"
#endif

#ifndef COOLERDASH_VERSION
#define COOLERDASH_VERSION "unknown"
#endif

static volatile sig_atomic_t running = 1;
static volatile sig_atomic_t reload_config = 0;

static int daemon_running(void)
{
    return __atomic_load_n(&running, __ATOMIC_RELAXED);
}

static const char *s_config_path = NULL;
static char s_display_mode_override[16] = {0};
static int s_instance_fd = -1;
static char s_instance_lock_path[CONFIG_MAX_PATH_LEN] = {0};
static pthread_t s_status_server_thread;
static int s_status_server_started = 0;

typedef struct CliOptions
{
    const char *config_path;
    char display_mode_override[16];
    int hardware_report;
    HardwareReportOptions report;
} CliOptions;

typedef struct
{
    char *data;
    size_t size;
} UpdateResponse;

typedef struct
{
    char device_uid[128];
    char device_name[CONFIG_MAX_STRING_LEN];
    char firmware_version[CC_FIRMWARE_SIZE];
    char lcd_channel[CONFIG_MAX_STRING_LEN];
    char display_shape[32];
    char display_profile[CONFIG_MAX_STRING_LEN];
    int screen_width;
    int screen_height;
} DeviceInfoSnapshot;

static pthread_mutex_t s_device_info_mutex = PTHREAD_MUTEX_INITIALIZER;
static DeviceInfoSnapshot s_device_info = {0};

static struct
{
    char image_action_key[IMAGE_NONCE_SIZE];
    int image_actions_enabled;
    char background[CONFIG_MAX_PATH_LEN];
    char shutdown[CONFIG_MAX_PATH_LEN];
} s_plugin_config;
static pthread_mutex_t s_plugin_config_mutex = PTHREAD_MUTEX_INITIALIZER;

static void refresh_image_action_key(void)
{
    char key[IMAGE_NONCE_SIZE] = {0};
    if (!generate_image_nonce(key) || !save_image_action_key(s_config_path, key))
    {
        key[0] = '\0';
        log_message(LOG_WARNING, "Image actions unavailable: could not publish authorization in config.json");
    }
    (void)pthread_mutex_lock(&s_plugin_config_mutex);
    SAFE_STRCPY(s_plugin_config.image_action_key, key);
    (void)pthread_mutex_unlock(&s_plugin_config_mutex);
}

static void publish_plugin_config(const Config *config, int authorize_image_actions)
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

/* Only the render thread talks to the shared CoolerControl CURL session. */
typedef struct
{
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    char path[CONFIG_MAX_PATH_LEN];
    struct timespec deadline;
    int rotation;
    int state; /* 0 idle, 1 pending, 2 showing */
    int result; /* -1 pending, -2 unavailable during direct LCD streaming */
} ShutdownTest;

static ShutdownTest s_shutdown_test = {
    .mutex = PTHREAD_MUTEX_INITIALIZER,
    .result = -1,
};

int verbose_logging = 0;

const Config *g_config_ptr = NULL;

static int parse_version(const char *version, unsigned long parts[],
                         size_t *part_count)
{
    if (!version || !parts || !part_count)
        return 0;

    if (*version == 'v' || *version == 'V')
        version++;
    if (*version == '\0')
        return 0;

    size_t count = 0;
    while (*version != '\0')
    {
        if (count >= 8 || *version < '0' || *version > '9')
            return 0;

        errno = 0;
        char *end = NULL;
        unsigned long value = strtoul(version, &end, 10);
        if (errno == ERANGE || end == version)
            return 0;

        parts[count++] = value;
        if (*end == '\0')
            break;
        if (*end != '.' || end[1] == '\0')
            return 0;
        version = end + 1;
    }

    *part_count = count;
    return count > 0;
}

static int update_compare_versions(const char *left, const char *right,
                                   int *result)
{
    unsigned long left_parts[8] = {0};
    unsigned long right_parts[8] = {0};
    size_t left_count = 0;
    size_t right_count = 0;

    if (!result || !parse_version(left, left_parts, &left_count) ||
        !parse_version(right, right_parts, &right_count))
        return 0;

    size_t count = left_count > right_count ? left_count : right_count;
    *result = 0;
    for (size_t i = 0; i < count; i++)
    {
        if (left_parts[i] == right_parts[i])
            continue;
        *result = left_parts[i] < right_parts[i] ? -1 : 1;
        break;
    }
    return 1;
}

static int update_parse_release(const char *json, char *version,
                                size_t version_size)
{
    if (!json || !version || version_size == 0)
        return 0;

    json_error_t error;
    json_t *root = json_loads(json, JSON_REJECT_DUPLICATES, &error);
    if (!root)
        return 0;

    const json_t *tag = json_object_get(root, "tag_name");
    const char *tag_value = json_string_value(tag);
    int comparison = 0;
    int valid = tag_value && strlen(tag_value) < version_size &&
                update_compare_versions(tag_value, tag_value, &comparison);
    if (valid)
        memcpy(version, tag_value, strlen(tag_value) + 1);

    json_decref(root);
    return valid;
}

static size_t update_write_callback(char *contents, size_t size, size_t nmemb,
                                    void *userdata)
{
    UpdateResponse *response = userdata;
    if (!response || (size != 0 && nmemb > SIZE_MAX / size))
        return 0;

    size_t bytes = size * nmemb;
    if (bytes > UPDATE_RESPONSE_LIMIT - response->size - 1)
        return 0;

    char *new_data = realloc(response->data, response->size + bytes + 1);
    if (!new_data)
        return 0;

    response->data = new_data;
    memcpy(response->data + response->size, contents, bytes);
    response->size += bytes;
    response->data[response->size] = '\0';
    return bytes;
}

static int update_error_is_temporary(CURLcode status)
{
    return status == CURLE_COULDNT_RESOLVE_PROXY ||
           status == CURLE_COULDNT_RESOLVE_HOST ||
           status == CURLE_COULDNT_CONNECT ||
           status == CURLE_OPERATION_TIMEDOUT || status == CURLE_SEND_ERROR ||
           status == CURLE_RECV_ERROR || status == CURLE_GOT_NOTHING;
}

static void update_retry_delay(void)
{
    struct timespec delay = {.tv_sec = UPDATE_RETRY_DELAY_SECONDS,
                             .tv_nsec = 0};
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR)
    {
    }
}

static int fetch_latest_version(const char *current_version, char *latest,
                                size_t latest_size)
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return 0;

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        curl_global_cleanup();
        return 0;
    }

    UpdateResponse response = {0};
    char user_agent[96];
    snprintf(user_agent, sizeof(user_agent), "CoolerDash/%s", current_version);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    if (!headers)
    {
        curl_easy_cleanup(curl);
        curl_global_cleanup();
        return 0;
    }
    struct curl_slist *new_headers =
        curl_slist_append(headers, "X-GitHub-Api-Version: 2022-11-28");
    if (!new_headers)
    {
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        curl_global_cleanup();
        return 0;
    }
    headers = new_headers;

    curl_easy_setopt(curl, CURLOPT_URL, UPDATE_API_URL);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, update_write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    CURLcode status = CURLE_OK;
    long http_status = 0;
    int success = 0;
    for (unsigned int attempt = 0; attempt < UPDATE_RETRY_ATTEMPTS; attempt++)
    {
        free(response.data);
        response.data = NULL;
        response.size = 0;
        latest[0] = '\0';
        http_status = 0;

        status = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_status);
        success = status == CURLE_OK && http_status == 200 && response.data &&
                  update_parse_release(response.data, latest, latest_size);
        if (success || !update_error_is_temporary(status) ||
            attempt + 1 == UPDATE_RETRY_ATTEMPTS)
            break;
        update_retry_delay();
    }
    if (!success)
    {
        if (status != CURLE_OK)
            fprintf(stderr, "CoolerDash update check failed: %s\n",
                    curl_easy_strerror(status));
        else
            fprintf(stderr,
                    "CoolerDash update check failed: GitHub returned HTTP %ld\n",
                    http_status);
    }

    free(response.data);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    curl_global_cleanup();
    return success;
}

static int write_all(int fd, const char *data, size_t length)
{
    size_t offset = 0;
    while (offset < length)
    {
        ssize_t written = write(fd, data + offset, length - offset);
        if (written < 0)
        {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (written == 0)
            return 0;
        offset += (size_t)written;
    }
    return 1;
}

static const char *distribution_name(const char *id)
{
    if (strcmp(id, "arch") == 0)
        return "Arch Linux";
    if (strcmp(id, "gentoo") == 0)
        return "Gentoo";
    if (strcmp(id, "ubuntu") == 0)
        return "Ubuntu";
    if (strcmp(id, "debian") == 0)
        return "Debian";
    if (strcmp(id, "fedora") == 0)
        return "Fedora";
    if (strcmp(id, "centos") == 0)
        return "CentOS";
    if (strcmp(id, "rhel") == 0)
        return "RHEL";
    if (strncmp(id, "opensuse", 8) == 0)
        return "openSUSE";
    return id[0] != '\0' ? id : "Linux";
}

static void detect_platform(char *platform, size_t platform_size)
{
    char id[64] = {0};
    FILE *os_release = fopen("/etc/os-release", "r");
    if (os_release)
    {
        char line[256];
        while (fgets(line, sizeof(line), os_release))
        {
            if (strncmp(line, "ID=", 3) != 0)
                continue;

            char *value = line + 3;
            value[strcspn(value, "\r\n")] = '\0';
            size_t length = strlen(value);
            if (length >= 2 &&
                ((value[0] == '"' && value[length - 1] == '"') ||
                 (value[0] == '\'' && value[length - 1] == '\'')))
            {
                value[length - 1] = '\0';
                value++;
            }
            size_t valid_length = strspn(
                value,
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-");
            if (value[0] != '\0' && value[valid_length] == '\0' &&
                strlen(value) < sizeof(id))
                memcpy(id, value, strlen(value) + 1);
            break;
        }
        fclose(os_release);
    }

    const char *init = NULL;
    if (access("/run/systemd/system", F_OK) == 0)
        init = "systemd";
    else if (access("/run/openrc", F_OK) == 0)
        init = "OpenRC";

    const char *distribution = distribution_name(id);
    if (init)
        snprintf(platform, platform_size, "%s (%s)", distribution, init);
    else
        snprintf(platform, platform_size, "%s", distribution);
}

static void write_update_status(const char *latest)
{
    char platform[128];
    detect_platform(platform, sizeof(platform));

    char payload[384];
    int payload_length = snprintf(
        payload, sizeof(payload),
        "{\"installed\":\"%s\",\"latest\":\"%s\",\"platform\":\"%s\"}\n",
        COOLERDASH_VERSION, latest, platform);
    if (payload_length < 0 || (size_t)payload_length >= sizeof(payload))
        return;

    char temporary[UPDATE_PATH_SIZE];
    if (snprintf(temporary, sizeof(temporary), "%s.tmp.%ld",
                 UPDATE_STATUS_PATH, (long)getpid()) >= (int)sizeof(temporary))
        return;

    int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return;

    int saved = write_all(fd, payload, (size_t)payload_length) && fsync(fd) == 0;
    if (close(fd) != 0)
        saved = 0;
    if (!saved || rename(temporary, UPDATE_STATUS_PATH) != 0)
        unlink(temporary);
}

static int request_time_left_ms(const struct timespec *deadline)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;

    const int64_t nanoseconds =
        ((int64_t)deadline->tv_sec - now.tv_sec) * 1000000000 + deadline->tv_nsec - now.tv_nsec;
    return nanoseconds > 0 ? (int)((nanoseconds + 999999) / 1000000) : 0;
}

static int wait_for_client(int fd, short events, const struct timespec *deadline)
{
    struct pollfd client = {.fd = fd, .events = events};
    while (daemon_running())
    {
        int remaining = request_time_left_ms(deadline);
        if (remaining == 0)
            break;
        /* Recheck shutdown even if the signal reached a different thread. */
        int ready = poll(&client, 1, remaining < 1000 ? remaining : 1000);
        if (ready == 0 || (ready < 0 && errno == EINTR))
            continue;
        return ready > 0 && (client.revents & events) &&
               daemon_running() && request_time_left_ms(deadline) > 0;
    }
    return 0;
}

static int send_all(int fd, const char *data, size_t length,
                    const struct timespec *deadline)
{
    size_t offset = 0;
    while (offset < length)
    {
        if (!wait_for_client(fd, POLLOUT, deadline))
            return 0;
        ssize_t sent = send(fd, data + offset, length - offset,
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

static void update_device_info_snapshot(const Config *config)
{
    DeviceInfoSnapshot next = {0};
    const DisplayProfile *stream_profile = stream_active_profile();
    if (stream_profile)
    {
        next.screen_width = stream_profile->native_width;
        next.screen_height = stream_profile->native_height;
        cc_safe_strcpy(next.device_name, sizeof(next.device_name),
                       stream_profile->name);
        cc_safe_strcpy(next.display_profile, sizeof(next.display_profile),
                       stream_profile->name);
        cc_safe_strcpy(next.display_shape, sizeof(next.display_shape),
                       display_shape_name(stream_profile->shape));
    }
    else if (!stream_selected() &&
             get_cached_lcd_device_data(config, next.device_uid,
                                   sizeof(next.device_uid), next.device_name,
                                   sizeof(next.device_name),
                                   &next.screen_width, &next.screen_height))
    {
        cc_safe_strcpy(next.firmware_version, sizeof(next.firmware_version),
                       get_cached_lcd_firmware_version(config));
        const char *channel = get_cached_lcd_channel(config);
        cc_safe_strcpy(next.lcd_channel, sizeof(next.lcd_channel),
                       channel ? channel : "lcd");
        const DisplayProfile *profile = resolve_display_profile(
            0, 0, next.device_name, next.screen_width, next.screen_height);
        cc_safe_strcpy(next.display_profile, sizeof(next.display_profile),
                       profile ? profile->name : "legacy fallback");
        cc_safe_strcpy(next.display_shape, sizeof(next.display_shape),
                       profile ? display_shape_name(profile->shape)
                               : is_circular_display_device(
                                     next.device_name, next.screen_width,
                                     next.screen_height)
                                     ? "circular"
                                     : "rectangular");
    }

    (void)pthread_mutex_lock(&s_device_info_mutex);
    s_device_info = next;
    (void)pthread_mutex_unlock(&s_device_info_mutex);
}

static size_t write_device_info_json(char *body, size_t body_size)
{
    DeviceInfoSnapshot snapshot;
    (void)pthread_mutex_lock(&s_device_info_mutex);
    snapshot = s_device_info;
    (void)pthread_mutex_unlock(&s_device_info_mutex);

    json_t *root = json_pack(
        "{s:s,s:s,s:s,s:s,s:s,s:s,s:i,s:i}",
        "device_uid", snapshot.device_uid,
        "device_name", snapshot.device_name,
        "firmware_version", snapshot.firmware_version,
        "lcd_channel", snapshot.lcd_channel,
        "display_shape", snapshot.display_shape,
        "display_profile", snapshot.display_profile,
        "screen_width", snapshot.screen_width,
        "screen_height", snapshot.screen_height);
    if (!root)
        return 0;

    char *payload = json_dumps(root, JSON_COMPACT);
    json_decref(root);
    if (!payload)
        return 0;

    int length = snprintf(body, body_size, "%s\n", payload);
    free(payload);
    if (length < 0 || (size_t)length >= body_size)
        return 0;
    return (size_t)length;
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

static json_t *preview_layout_boxes(const Config *config, const ScalingParams *params,
                                   const CustomScreen *screen)
{
    LayoutBox boxes[CUSTOM_LAYOUT_MAX_ELEMENTS];
    if (!layout_arrange_screen(config, params, screen, boxes))
        return NULL;

    json_t *result = json_array();
    if (!result)
        return NULL;
    const double sx = (double)CUSTOM_LAYOUT_GRID / config->display_width;
    const double sy = (double)CUSTOM_LAYOUT_GRID / config->display_height;
    for (int i = 0; i < screen->count; i++)
    {
        const LayoutBox *box = &boxes[i];
        if (json_array_append_new(result, json_pack("[f,f,f,f]", box->x * sx, box->y * sy,
                                                    box->width * sx, box->height * sy)) != 0)
        {
            json_decref(result);
            return NULL;
        }
    }
    return result;
}

static char *render_preview_json(const char *json, size_t json_length)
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

    char image_path[] = "/tmp/coolerdash-preview-image-XXXXXX";
    int image_fd = mkstemp(image_path);
    if (image_fd < 0)
        return NULL;
    close(image_fd);
    cc_safe_strcpy(preview.paths_image_coolerdash,
                   sizeof(preview.paths_image_coolerdash), image_path);

    DeviceInfoSnapshot snapshot;
    (void)pthread_mutex_lock(&s_device_info_mutex);
    snapshot = s_device_info;
    (void)pthread_mutex_unlock(&s_device_info_mutex);
    const int custom_mode = strcmp(preview.display_mode, "custom") == 0;
    const CustomScreen *screen = &preview.custom_layout.screens[0];
    const int use_device_size = snapshot.screen_width > 0 && snapshot.screen_height > 0 &&
                                (strcmp(preview.display_mode, "circle-rings") == 0 ||
                                 (custom_mode && screen->arrangement == CUSTOM_SQUARE));
    if (snapshot.screen_width > 0 && (use_device_size || preview.display_width == 0))
        preview.display_width = (uint16_t)snapshot.screen_width;
    if (snapshot.screen_height > 0 && (use_device_size || preview.display_height == 0))
        preview.display_height = (uint16_t)snapshot.screen_height;
    preview.preview_render = 1;
    const int native_preview = !display_uses_sensor_slots(&preview);
    if (native_preview)
    {
        if (!preview.display_width)
            preview.display_width = 240;
        if (!preview.display_height)
            preview.display_height = 240;
    }

    char *image = NULL;
    if (render_display_preview(&preview, snapshot.device_name))
        image = native_preview ? rendered_png_data_uri(image_path) : image_file_preview_data_uri(image_path);
    unlink(image_path);
    if (!image)
        return NULL;

    json_t *root;
    if (native_preview)
    {
        ScalingParams params = {0};
        calculate_scaling_params(&preview, &params, snapshot.device_name);
        root = json_pack("{s:s,s:i,s:i,s:s}", "image", image,
                         "width", (int)preview.display_width, "height", (int)preview.display_height,
                         "shape", display_shape_name(params.shape));
        if (root && custom_mode && screen->arrangement == CUSTOM_COLUMNS)
        {
            if (json_object_set_new(root, "boxes", preview_layout_boxes(&preview, &params, screen)) != 0)
            {
                json_decref(root);
                root = NULL;
            }
        }
    }
    else
        root = json_pack("{s:s}", "image", image);
    free(image);
    if (!root)
        return NULL;
    char *payload = json_dumps(root, JSON_COMPACT);
    json_decref(root);
    return payload;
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
                                      int *http_status, const struct timespec *deadline)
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
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    if (!daemon_running() || request_time_left_ms(deadline) == 0)
    {
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        json_decref(root);
        return NULL;
    }
    if (s_shutdown_test.state != 0)
    {
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        json_decref(root);
        *http_status = 409;
        return strdup("{\"error\":\"LCD test already running\"}");
    }
    cc_safe_strcpy(s_shutdown_test.path, sizeof(s_shutdown_test.path), path);
    s_shutdown_test.deadline = *deadline;
    s_shutdown_test.rotation = (int)json_integer_value(rotation_value);
    s_shutdown_test.result = -1;
    s_shutdown_test.state = 1;
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    int wait_result = 0;
    while (daemon_running() && s_shutdown_test.result == -1 && wait_result == 0)
        wait_result = pthread_cond_timedwait(&s_shutdown_test.changed,
                                              &s_shutdown_test.mutex, deadline);
    int result = s_shutdown_test.result;
    if (result == -1 && s_shutdown_test.state == 1)
        s_shutdown_test.state = 0;
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
    json_decref(root);
    if (!daemon_running() || wait_result != 0)
        return NULL;
    if (result == -2)
    {
        *http_status = 409;
        return strdup("{\"error\":\"The shutdown image test is unavailable during direct LCD streaming\"}");
    }
    int success = result == 1;
    *http_status = success ? 200 : 502;
    return strdup(success ? "{\"shown\":true}" :
                  "{\"error\":\"LCD rejected the image\"}");
}

static void serve_plugin_data(int client_fd)
{
    struct timespec deadline;
    if (clock_gettime(CLOCK_MONOTONIC, &deadline) != 0)
        return;
    deadline.tv_sec += PLUGIN_REQUEST_TIMEOUT_SECONDS;

    char *request = calloc(1, IMPORT_REQUEST_LIMIT + 4096);
    if (!request)
        return;
    const size_t request_capacity = IMPORT_REQUEST_LIMIT + 4096;
    size_t request_length = 0;
    size_t expected_length = 0;
    size_t content_length = 0;
    const char *request_body = NULL;
    while (request_length < request_capacity - 1 &&
           wait_for_client(client_fd, POLLIN, &deadline))
    {
        ssize_t received = recv(client_fd, request + request_length,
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
                                                  IMPORT_REQUEST_LIMIT);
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
        !daemon_running() || request_time_left_ms(&deadline) == 0)
    {
        free(request);
        return;
    }

    const char *status = "200 OK";
    const char *content_type = "application/json";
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
                                                            content_length, &code, &deadline);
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
    else if (strncmp(request, "GET /device-info HTTP/", 22) == 0)
    {
        size_t json_length = write_device_info_json(body, sizeof(body));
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
            dynamic_body = render_preview_json(request_body, content_length);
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

    char header[256];
    int header_length = snprintf(
        header, sizeof(header),
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        status, content_type, body_length);
    if (header_length <= 0 || (size_t)header_length >= sizeof(header))
    {
        free(dynamic_body);
        free(request);
        return;
    }
    if (send_all(client_fd, header, (size_t)header_length, &deadline))
        (void)send_all(client_fd, dynamic_body ? dynamic_body : response_body, body_length, &deadline);
    free(dynamic_body);
    free(request);
}

static void *run_plugin_data_server(void *unused)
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
    address.sin_port = htons(UPDATE_PROXY_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(server_fd, 4) != 0)
    {
        log_message(LOG_WARNING,
                    "Could not listen for plugin data on 127.0.0.1:%d: %s",
                    UPDATE_PROXY_PORT, strerror(errno));
        close(server_fd);
        return NULL;
    }

    log_message(LOG_INFO, "Plugin data available on 127.0.0.1:%d",
                UPDATE_PROXY_PORT);
    struct pollfd listener = {.fd = server_fd, .events = POLLIN};
    while (daemon_running())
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
        serve_plugin_data(client_fd);
        close(client_fd);
    }

    close(server_fd);
    return NULL;
}

static int init_shutdown_test_condition(void)
{
    pthread_condattr_t attributes;
    int result = pthread_condattr_init(&attributes);
    if (result == 0)
    {
        result = pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC);
        if (result == 0)
            result = pthread_cond_init(&s_shutdown_test.changed, &attributes);
        pthread_condattr_destroy(&attributes);
    }
    if (result != 0)
        log_message(LOG_ERROR, "Could not initialize LCD test condition: %s", strerror(result));
    return result == 0;
}

static void start_status_server(void)
{
    int result = pthread_create(&s_status_server_thread, NULL,
                                run_plugin_data_server, NULL);
    if (result != 0)
    {
        log_message(LOG_WARNING, "Could not start plugin data server: %s",
                    strerror(result));
        return;
    }
    s_status_server_started = 1;
}

static void stop_status_server(void)
{
    if (!s_status_server_started)
        return;
    (void)pthread_join(s_status_server_thread, NULL);
    s_status_server_started = 0;
}

static void refresh_update_status_async(void)
{
    pid_t launcher = fork();
    if (launcher < 0)
    {
        log_message(LOG_INFO, "Could not start background update check: %s",
                    strerror(errno));
        return;
    }
    if (launcher == 0)
    {
        pid_t worker = fork();
        if (worker == 0)
        {
            char latest[UPDATE_VERSION_SIZE] = {0};
            (void)fetch_latest_version(COOLERDASH_VERSION, latest,
                                       sizeof(latest));
            write_update_status(latest);
            _exit(EXIT_SUCCESS);
        }
        _exit(worker < 0 ? EXIT_FAILURE : EXIT_SUCCESS);
    }

    int status = 0;
    while (waitpid(launcher, &status, 0) < 0 && errno == EINTR)
    {
    }
}

/** @brief Resolve configured shutdown image path with silent fallback to shutdown.png. */
static const char *resolve_shutdown_image_path(const Config *config)
{
    if (!config)
        return NULL;

    if (config->paths_image_shutdown[0] != '\0')
    {
        if (access(config->paths_image_shutdown, R_OK) == 0)
            return config->paths_image_shutdown;
        log_message(LOG_WARNING,
                    "Configured shutdown image is not readable: %s (%s); using default",
                    config->paths_image_shutdown, strerror(errno));
    }

    if (access(DEFAULT_SHUTDOWN_IMAGE_PATH, R_OK) == 0)
        return DEFAULT_SHUTDOWN_IMAGE_PATH;

    log_message(LOG_WARNING,
                "No readable shutdown image available. Checked configured path and default shutdown image: %s",
                DEFAULT_SHUTDOWN_IMAGE_PATH);
    return NULL;
}

/** Register the shutdown image with the same software rotation as live frames. */
static int register_oriented_shutdown_image(const Config *config,
                                             const char *source_path,
                                            const char *device_uid,
                                            int device_width, int device_height)
{
    if (config->display_rotation == 0)
        return register_lcd_shutdown_image_with_cc(config, source_path,
                                                    device_uid);

    const int width = device_width > 0 ? device_width : config->display_width;
    const int height = device_height > 0 ? device_height : config->display_height;
    if (width <= 0 || height <= 0)
    {
        log_message(LOG_WARNING,
                    "Cannot rotate shutdown image without LCD dimensions");
        return 0;
    }

    char rotated_path[] = "/tmp/coolerdash-shutdown-XXXXXX";
    int fd = mkstemp(rotated_path);
    if (fd < 0)
    {
        log_message(LOG_ERROR, "Cannot create rotated shutdown image: %s",
                    strerror(errno));
        return 0;
    }
    close(fd);

    /* Paths from the local config may point to a symlink. */
    char *resolved = realpath(source_path, NULL);
    int success = resolved && render_rotated_image_to_png(resolved, config, width,
                                                           height, rotated_path);
    free(resolved);
    if (success)
        success = register_lcd_shutdown_image_with_cc(config, rotated_path,
                                                       device_uid);
    else
        log_message(LOG_ERROR, "Cannot rotate shutdown image: %s", source_path);
    unlink(rotated_path);
    return success;
}

static void register_shutdown_image(const Config *config)
{
    if (!daemon_running())
        return;
    const char *path = resolve_shutdown_image_path(config);
    if (!path)
        return;

    char uid[CC_UID_SIZE] = {0};
    int width = 0, height = 0;
    if (get_cached_lcd_device_data(config, uid, sizeof(uid), NULL, 0, &width, &height) && uid[0])
    {
        if (strcmp(path, DEFAULT_SHUTDOWN_IMAGE_PATH) != 0)
            log_message(LOG_INFO, "Registering custom shutdown image with CoolerControl: %s", path);
        register_oriented_shutdown_image(config, path, uid, width, height);
    }
    else if (daemon_running())
        log_message(LOG_WARNING, "Skipping shutdown image registration because no LCD device UID was cached");
}

/* A manual test uses the live LCD API; native shutdown registration stays intact. */
static int show_shutdown_image_for_test(const Config *config, const char *path,
                                        int rotation, char *temporary,
                                        size_t temporary_size)
{
    char uid[CC_UID_SIZE] = {0};
    char name[CONFIG_MAX_STRING_LEN] = {0};
    int width = 0, height = 0;
    if (!get_cached_lcd_device_data(config, uid, sizeof(uid), name,
                                    sizeof(name), &width, &height) || !uid[0])
        return 0;
    if (!image_file_is_supported(path))
        return 0;
    if (width <= 0)
        width = config->display_width;
    if (height <= 0)
        height = config->display_height;

    const char *display_path = path;
    if (rotation != 0)
    {
        if (width <= 0 || height <= 0 ||
            temporary_size < sizeof("/tmp/coolerdash-shutdown-test-XXXXXX"))
            return 0;
        memcpy(temporary, "/tmp/coolerdash-shutdown-test-XXXXXX",
               sizeof("/tmp/coolerdash-shutdown-test-XXXXXX"));
        int fd = mkstemp(temporary);
        if (fd < 0)
            return 0;
        close(fd);
        Config rotated = *config;
        rotated.display_rotation = rotation;
        if (!render_rotated_image_to_png(path, &rotated, width, height,
                                         temporary) || chmod(temporary, 0644) != 0)
        {
            unlink(temporary);
            temporary[0] = '\0';
            return 0;
        }
        display_path = temporary;
    }
    if (!send_image_to_lcd(config, display_path, uid))
    {
        if (temporary[0])
            unlink(temporary);
        temporary[0] = '\0';
        return 0;
    }
    return 1;
}

static int process_shutdown_test(const Config *config)
{
    char path[CONFIG_MAX_PATH_LEN];
    int rotation;
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    if (s_shutdown_test.state != 1)
    {
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        return 0;
    }
    if (!daemon_running() || request_time_left_ms(&s_shutdown_test.deadline) == 0)
    {
        s_shutdown_test.state = 0;
        (void)pthread_cond_broadcast(&s_shutdown_test.changed);
        (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
        return 0;
    }
    cc_safe_strcpy(path, sizeof(path), s_shutdown_test.path);
    rotation = s_shutdown_test.rotation;
    s_shutdown_test.state = 2;
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);

    char temporary[64] = {0};
    const int streaming = stream_selected();
    int success = !streaming &&
                  show_shutdown_image_for_test(config, path, rotation,
                                               temporary, sizeof(temporary));
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    s_shutdown_test.result = streaming ? -2 : success;
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);

    if (success)
    {
        struct timespec end;
        if (clock_gettime(CLOCK_MONOTONIC, &end) == 0)
        {
            end.tv_sec += 5;
            while (daemon_running() && clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
                                               &end, NULL) == EINTR)
            {
            }
        }
    }
    if (temporary[0])
        unlink(temporary);
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    s_shutdown_test.state = 0;
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
    return 1;
}

/**
 * @brief Detect if started by CoolerControl plugin system.
 */
static int is_started_as_plugin(void)
{
    const char *invocation_id = getenv("INVOCATION_ID");
    return (invocation_id && invocation_id[0]) ? 1 : 0;
}

/** @brief Print usage information and exit hints. */
static void show_help(const char *program_name)
{
    if (!program_name)
        program_name = "coolerdash";

    const char *version = COOLERDASH_VERSION;

    printf("====================================================================="
           "===========\n");
    printf("CoolerDash v%s - LCD Dashboard for CoolerControl\n", version);
    printf("====================================================================="
           "===========\n\n");
    printf("DESCRIPTION:\n");
    printf("  A high-performance daemon that displays CPU and GPU temperatures "
           "on LCD screens\n");
    printf("  connected via CoolerControl.\n\n");
    printf("USAGE:\n");
    printf("  %s [OPTIONS] [CONFIG_PATH]\n\n", program_name);
    printf("OPTIONS:\n");
    printf("  -h, --help        Show this help message and exit\n");
    printf("  -v, --verbose     Enable verbose logging (shows detailed INFO "
           "messages)\n");
    printf(
        "  --dual            Force dual display mode (CPU+GPU simultaneously)\n");
    printf("  --split           Force split mode (CPU/GPU columns without bars)\n");
    printf("  --circle          Force Circle (Bars) mode\n");
    printf("  --terminal        Force TTY (Terminal) display mode\n");
    printf("  --circle-rings    Force Circle (Rings) mode (also --activity-rings)\n");
    printf("  --hardware-report Collect a sanitized hardware report and exit\n");
    printf("  --test-lcd        With --hardware-report: confirm and run an LCD test\n\n");
    printf("ADVANCED REPORT OPTIONS:\n");
    printf("  --output-dir DIR  Report destination (default: invoking user's home)\n");
    printf("  --device UID      Limit report/test to one LCD (default: report all)\n\n");
    printf("DISPLAY MODES:\n");
    printf(
        "  dual              Shows two sensor values with temperature bars\n");
    printf("  split             Shows CPU and GPU in two bar-free columns\n");
    printf("  circle            Circle (Bars) cycles through sensor readings with optional bars\n");
    printf("  terminal          TTY (Terminal) dashboard with temperature and load\n");
    printf("  circle-rings      Circle (Rings) cycles through liquid, CPU and GPU screens\n");
    printf("  custom            Use the selected layout from the layout bank\n");
    printf("                    Configure via config.json [display] "
           "mode=dual|split|circle|terminal|circle-rings|custom or CLI flags\n\n");
    printf("EXAMPLES:\n");
    printf("  sudo systemctl restart coolercontrold     # Restart CoolerControl "
           "(reloads plugin)\n");
    printf("  %s                                # Standalone start with configured "
           "display mode\n",
           program_name);
    printf("  %s --circle                       # Standalone with Circle (Bars)\n",
           program_name);
    printf("  %s --dual --verbose               # Force dual mode with detailed "
           "logging\n",
           program_name);
    printf("  %s --split                        # Two-column CPU/GPU display\n",
           program_name);
    printf("  %s /custom/config.json            # Start with custom "
           "configuration\n\n",
           program_name);
    printf("  %s --hardware-report              # Write JSON + Markdown report to home\n",
           program_name);
    printf("  %s --hardware-report --test-lcd   # Report plus confirmed LCD test\n\n",
           program_name);
    printf("FILES:\n");
    printf("  /usr/libexec/coolerdash/coolerdash            # Main executable\n");
    printf("  /var/lib/coolercontrol/plugins/coolerdash/         # Plugin data directory\n");
    printf("  /var/lib/coolercontrol/plugins/coolerdash/config.json # Configuration "
           "file\n");
    printf("  /var/lib/coolercontrol/plugins/coolerdash/ui/index.html # Web UI settings\n");
    printf("  /var/lib/coolercontrol/plugins/coolerdash/manifest.toml # Plugin manifest\n");
    printf("  /var/lib/coolercontrol/plugins/coolerdash/.coolerdash.lock # Instance lock\n");
    printf("  journalctl -u coolercontrold.service      # View plugin logs\n\n");
    printf("PLUGIN MODE:\n");
    printf("  - Managed by CoolerControl (coolercontrold.service)\n");
    printf("  - Runs as CoolerControl plugin user (isolated environment)\n");
    printf("  - Communicates via CoolerControl's HTTP API (no direct device "
           "access)\n");
    printf("  - Automatically started/stopped with CoolerControl\n");
    printf("Project repository: https://github.com/damachine/coolerdash\n");
    printf("====================================================================="
           "===========\n");
}

/** @brief Log display dimensions and refresh interval. */
static void show_system_diagnostics(const Config *config, int api_width,
                                    int api_height)
{
    if (!config)
        return;
    if (api_width > 0 && api_height > 0)
    {
        if (api_width != config->display_width ||
            api_height != config->display_height)
        {
            log_message(LOG_STATUS, "Display configuration: (%dx%d pixels)",
                        config->display_width, config->display_height);
            log_message(LOG_WARNING,
                        "API reports different dimensions: (%dx%d pixels)", api_width,
                        api_height);
        }
        else
        {
            log_message(LOG_STATUS,
                        "Display configuration: (%dx%d pixels) (Device confirmed)",
                        config->display_width, config->display_height);
        }
    }
    else
    {
        log_message(LOG_STATUS,
                    "Display configuration: (%dx%d pixels) (Device confirmed)",
                    config->display_width, config->display_height);
    }

    log_message(LOG_STATUS, "Refresh interval: %.2f seconds",
                config->display_refresh_interval);
}

static int acquire_single_instance(const char *runtime_dir)
{
    if (!runtime_dir || runtime_dir[0] == '\0')
        return 0;

    int written = snprintf(s_instance_lock_path, sizeof(s_instance_lock_path),
                           "%s/%s", runtime_dir, COOLERDASH_LOCK_NAME);
    if (written < 0 || (size_t)written >= sizeof(s_instance_lock_path))
    {
        log_message(LOG_ERROR, "Instance lock path is too long");
        return 0;
    }

    int fd = open(s_instance_lock_path, O_RDWR | O_CREAT, 0600);
    if (fd == -1)
    {
        log_message(LOG_ERROR, "Failed to open %s: %s",
                    s_instance_lock_path, strerror(errno));
        return 0;
    }

    if (fcntl(fd, F_SETFD, FD_CLOEXEC) == -1)
    {
        log_message(LOG_ERROR, "Failed to protect %s: %s",
                    s_instance_lock_path, strerror(errno));
        close(fd);
        return 0;
    }

    struct flock lock = {
        .l_type = F_WRLCK,
        .l_whence = SEEK_SET,
        .l_start = 0,
        .l_len = 0,
    };
    if (fcntl(fd, F_SETLK, &lock) != 0)
    {
        if (fcntl(fd, F_GETLK, &lock) == 0 && lock.l_pid > 1)
            log_message(LOG_ERROR,
                        "CoolerDash is already running (PID %ld)",
                        (long)lock.l_pid);
        else
            log_message(LOG_ERROR, "CoolerDash is already running");
        close(fd);
        return 0;
    }

    s_instance_fd = fd;
    return 1;
}

static void release_single_instance(void)
{
    if (s_instance_fd >= 0)
    {
        close(s_instance_fd);
        s_instance_fd = -1;
    }
}

/** @brief Async-signal-safe shutdown handler. */
static void handle_shutdown_signal(int signum)
{
    int saved_errno = errno;
    __atomic_store_n(&running, 0, __ATOMIC_RELAXED);

    static const char term_msg[] =
        "Received SIGTERM - initiating graceful shutdown\n";
    static const char int_msg[] =
        "Received SIGINT - initiating graceful shutdown\n";
    static const char quit_msg[] =
        "Received SIGQUIT - initiating graceful shutdown\n";
    static const char unknown_msg[] = "Received signal - initiating shutdown\n";

    const char *msg;
    size_t msg_len;

    switch (signum)
    {
    case SIGTERM:
        msg = term_msg;
        msg_len = sizeof(term_msg) - 1;
        break;
    case SIGINT:
        msg = int_msg;
        msg_len = sizeof(int_msg) - 1;
        break;
    case SIGQUIT:
        msg = quit_msg;
        msg_len = sizeof(quit_msg) - 1;
        break;
    default:
        msg = unknown_msg;
        msg_len = sizeof(unknown_msg) - 1;
        break;
    }

    ssize_t written = write(STDERR_FILENO, msg, msg_len);
    (void)written;
    errno = saved_errno;
}

/** @brief SIGHUP handler — sets reload flag. */
static void handle_reload_signal(int signum)
{
    (void)signum;
    static const char msg[] = "Received SIGHUP - scheduling config reload\n";
    ssize_t written = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)written;
    reload_config = 1;
}

/** @brief Install signal handlers for SIGTERM/SIGINT/SIGQUIT/SIGHUP. */
static void setup_enhanced_signal_handlers(void)
{
    struct sigaction sa;
    sigset_t signal_mask;

    // Initialize signal action structure with enhanced settings
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_shutdown_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART; // Restart interrupted system calls

    // Install handlers for graceful shutdown signals
    if (sigaction(SIGTERM, &sa, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGTERM handler: %s",
                    strerror(errno));
    }

    if (sigaction(SIGINT, &sa, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGINT handler: %s",
                    strerror(errno));
    }

    if (sigaction(SIGQUIT, &sa, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGQUIT handler: %s",
                    strerror(errno));
    }

    // Install SIGHUP handler for config reload
    struct sigaction sa_reload;
    memset(&sa_reload, 0, sizeof(sa_reload));
    sa_reload.sa_handler = handle_reload_signal;
    sigemptyset(&sa_reload.sa_mask);
    sa_reload.sa_flags = SA_RESTART;

    if (sigaction(SIGHUP, &sa_reload, NULL) == -1)
    {
        log_message(LOG_WARNING, "Failed to install SIGHUP handler: %s",
                    strerror(errno));
    }

    sigemptyset(&signal_mask);
    sigaddset(&signal_mask, SIGTERM);
    sigaddset(&signal_mask, SIGINT);
    sigaddset(&signal_mask, SIGQUIT);
    sigaddset(&signal_mask, SIGHUP);

    int rc = pthread_sigmask(SIG_UNBLOCK, &signal_mask, NULL);
    if (rc != 0)
        log_message(LOG_ERROR, "Failed to unblock daemon signals: %s",
                    strerror(rc));

    /* A nonblocking CoolerControl open can request a token-redaction lease break. */
    sa.sa_handler = SIG_IGN;
    if (sigaction(SIGIO, &sa, NULL) != 0)
        log_message(LOG_ERROR, "Failed to ignore file lease notifications: %s", strerror(errno));

    sigemptyset(&signal_mask);
    sigaddset(&signal_mask, SIGPIPE);
    rc = pthread_sigmask(SIG_BLOCK, &signal_mask, NULL);
    if (rc != 0)
        log_message(LOG_ERROR, "Failed to block SIGPIPE: %s", strerror(rc));
}

static void apply_display_mode_override(Config *config)
{
    const char *mode = s_display_mode_override;
    if (!mode[0])
        return;

    if (strcmp(config->sensor_slot_1, "cpu") == 0)
    {
        if ((strcmp(mode, "split") == 0 || strcmp(mode, "circle") == 0) &&
            strcmp(config->display_mode, "dual") == 0 &&
            strcmp(config->sensor_slot_2, "none") == 0 && strcmp(config->sensor_slot_3, "gpu") == 0)
        {
            cc_safe_strcpy(config->sensor_slot_2, sizeof(config->sensor_slot_2), "gpu");
            cc_safe_strcpy(config->sensor_slot_3, sizeof(config->sensor_slot_3), "none");
        }
        else if (strcmp(mode, "dual") == 0 && strcmp(config->display_mode, "split") == 0 &&
                 strcmp(config->sensor_slot_2, "gpu") == 0 && strcmp(config->sensor_slot_3, "none") == 0)
        {
            cc_safe_strcpy(config->sensor_slot_2, sizeof(config->sensor_slot_2), "none");
            cc_safe_strcpy(config->sensor_slot_3, sizeof(config->sensor_slot_3), "gpu");
        }
    }
    cc_safe_strcpy(config->display_mode, sizeof(config->display_mode), mode);
    config_set_builtin_elements(config);
    log_message(LOG_INFO, "Display mode overridden by CLI: %s", config->display_mode);
}

typedef struct
{
    json_t *devices;
    const json_t *lcd;
    StreamSource stream;
} PreparedDisplay;

static int prepare_display(const Config *config, PreparedDisplay *display)
{
    if (!daemon_running() || !config->access_token[0])
        return 0;

    display->devices = cc_fetch_devices(config, 0);
    if (!display->devices || !daemon_running())
        return 0;

    display->stream = stream_prepare(config);
    if (!daemon_running())
        return 0;
    display->lcd = cc_find_lcd_device(config, display->devices);

    return display->stream.profile || display->lcd;
}

static void cleanup_prepared_display(PreparedDisplay *display)
{
    stream_source_cleanup(&display->stream);
    json_decref(display->devices);
    *display = (PreparedDisplay){0};
}

static int prepare_activation(const Config *config, PreparedDisplay *display, int pending_token)
{
    if (pending_token < 0 || !prepare_display(config, display))
        return 0;
    /* Direct USB output only reads from CoolerControl. */
    return !pending_token ||
           ((display->stream.profile || cc_verify_lcd_write_access(config, display->lcd)) &&
            daemon_running() && commit_plugin_token(config, s_config_path));
}

static int activate_display(Config *config, PreparedDisplay *display)
{
    cc_set_device_cache(display->devices, display->lcd);
    cc_clear_cache_refresh();
    stream_start(config, &display->stream);
    if (!stream_selected())
    {
        if (!display->lcd)
            return 0;
        update_config_from_device(config);
    }
    return 1;
}

/** @brief Validate a reload before replacing live settings or credentials. */
static void reload_daemon_config(Config *config)
{
    log_message(LOG_STATUS, "SIGHUP received — reloading configuration...");

    Config next;
    int pending_token;
    if (load_plugin_config(&next, s_config_path, &pending_token) != 1 ||
        next.invalid_custom_layout || pending_token < 0)
    {
        log_message(LOG_WARNING, "Config reload: could not load usable settings; keeping the running configuration");
        return;
    }
    apply_display_mode_override(&next);

    PreparedDisplay display = {0};
    if (!prepare_activation(&next, &display, pending_token) || !daemon_running())
    {
        if (daemon_running())
            log_message(LOG_WARNING, "Config reload: could not verify or save the new settings; keeping the running configuration");
        cleanup_prepared_display(&display);
        return;
    }

    publish_plugin_config(config, 0);
    stream_stop();
    cleanup_sensor_curl_handle();
    if (!init_coolercontrol_session(&next))
    {
        publish_plugin_config(config, 1);
        cleanup_prepared_display(&display);
        return;
    }

    reset_display_state();
    *config = next;
    int success = activate_display(config, &display);
    cleanup_prepared_display(&display);
    update_device_info_snapshot(config);
    refresh_image_action_key();
    publish_plugin_config(config, 1);

    if (success)
        log_message(LOG_STATUS, "Configuration reloaded successfully");
    else
        log_message(LOG_ERROR, "Config reload: released LCD could not be opened");
}

/** @brief Convert the configured display refresh interval to a timespec. */
static void set_render_interval(const Config *config, struct timespec *interval)
{
    const double seconds = config->display_refresh_interval;
    interval->tv_sec = (time_t)seconds;
    interval->tv_nsec = (long)((seconds - interval->tv_sec) * 1000000000.0);
}

static void wait_for_render_deadline(const struct timespec *deadline)
{
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    while (daemon_running() && !reload_config && s_shutdown_test.state != 1)
    {
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            break;
        if (deadline->tv_sec < now.tv_sec ||
            (deadline->tv_sec == now.tv_sec && deadline->tv_nsec <= now.tv_nsec))
            break;
        /* Poll signals at most once a second: condvar waits need not return on SIGHUP. */
        struct timespec next = {now.tv_sec + 1, now.tv_nsec};
        if (deadline->tv_sec < next.tv_sec ||
            (deadline->tv_sec == next.tv_sec && deadline->tv_nsec < next.tv_nsec))
            next = *deadline;
        int result = pthread_cond_timedwait(&s_shutdown_test.changed,
                                             &s_shutdown_test.mutex, &next);
        if (result != 0 && result != ETIMEDOUT)
            break;
    }
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
}

static void refresh_device_cache_if_needed(Config *config, time_t *retry_after)
{
    struct timespec now;
    if (!cc_cache_refresh_pending() || clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
        now.tv_sec < *retry_after)
        return;
    *retry_after = now.tv_sec + 5;
    if (!cc_refresh_device_cache(config) || !daemon_running())
        return;

    cc_clear_cache_refresh();
    update_config_from_device(config);
    reset_display_state();
    update_device_info_snapshot(config);
    register_shutdown_image(config);
}

/** @brief Main daemon loop: renders display on interval, handles SIGHUP. */
static int run_daemon(Config *config)
{
    if (!config)
    {
        log_message(LOG_ERROR, "Invalid configuration provided to daemon");
        return -1;
    }

    struct timespec interval;
    set_render_interval(config, &interval);

    struct timespec next_time;
    if (clock_gettime(CLOCK_MONOTONIC, &next_time) != 0)
    {
        log_message(LOG_ERROR, "Failed to get current time: %s", strerror(errno));
        return -1;
    }

    time_t next_cache_refresh = 0;
    while (daemon_running())
    {
        if (reload_config)
        {
            reload_config = 0;
            reload_daemon_config(config);

            set_render_interval(config, &interval);
        }

        if (!stream_selected())
            refresh_device_cache_if_needed(config, &next_cache_refresh);
        if (process_shutdown_test(config))
            restore_native_gif_after_test();
        if (!daemon_running())
            break;
        if (stream_selected())
        {
            const int was_active = stream_active_profile() != NULL;
            const int64_t deadline_us = stream_draw(config);
            if (was_active != (stream_active_profile() != NULL))
                update_device_info_snapshot(config);
            if (deadline_us)
            {
                next_time.tv_sec = deadline_us / 1000000;
                next_time.tv_nsec = (deadline_us % 1000000) * 1000;
                wait_for_render_deadline(&next_time);
                continue;
            }
        }
        else
            draw_display_image(config);

        next_time.tv_sec += interval.tv_sec;
        next_time.tv_nsec += interval.tv_nsec;
        if (next_time.tv_nsec >= 1000000000L)
        {
            next_time.tv_sec++;
            next_time.tv_nsec -= 1000000000L;
        }

        /* Drop missed ticks after a slow render or the five-second LCD test. */
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) == 0 &&
            (next_time.tv_sec < now.tv_sec ||
             (next_time.tv_sec == now.tv_sec && next_time.tv_nsec < now.tv_nsec)))
        {
            next_time = now;
        }

        const int64_t screen_deadline = layout_screen_deadline_us(config);
        if (screen_deadline > 0)
        {
            const struct timespec switch_time = {screen_deadline / 1000000,
                                                 (screen_deadline % 1000000) * 1000};
            if (switch_time.tv_sec < next_time.tv_sec ||
                (switch_time.tv_sec == next_time.tv_sec && switch_time.tv_nsec < next_time.tv_nsec))
                next_time = switch_time;
        }

        wait_for_render_deadline(&next_time);
    }

    return 0;
}

/** @brief Parse CLI arguments. */
static void parse_arguments(int argc, char **argv, CliOptions *options)
{
    memset(options, 0, sizeof(*options));
    options->config_path = DEFAULT_COOLERDASH_PLUGIN_DIR "/config.json";

    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            show_help(argv[0]);
            exit(EXIT_SUCCESS);
        }
        else if (strcmp(argv[i], "-v") == 0 ||
                 strcmp(argv[i], "--verbose") == 0)
        {
            verbose_logging = 1;
        }
        else if (strcmp(argv[i], "--dual") == 0)
        {
            cc_safe_strcpy(options->display_mode_override,
                           sizeof(options->display_mode_override), "dual");
        }
        else if (strcmp(argv[i], "--split") == 0)
        {
            cc_safe_strcpy(options->display_mode_override,
                           sizeof(options->display_mode_override), "split");
        }
        else if (strcmp(argv[i], "--circle") == 0)
        {
            cc_safe_strcpy(options->display_mode_override,
                           sizeof(options->display_mode_override), "circle");
        }
        else if (strcmp(argv[i], "--terminal") == 0)
        {
            cc_safe_strcpy(options->display_mode_override,
                           sizeof(options->display_mode_override), "terminal");
        }
        else if (strcmp(argv[i], "--circle-rings") == 0 ||
                 strcmp(argv[i], "--activity-rings") == 0)
        {
            cc_safe_strcpy(options->display_mode_override,
                           sizeof(options->display_mode_override), "circle-rings");
        }
        else if (strcmp(argv[i], "--hardware-report") == 0)
        {
            options->hardware_report = 1;
        }
        else if (strcmp(argv[i], "--test-lcd") == 0)
        {
            options->report.test_lcd = 1;
        }
        else if (strcmp(argv[i], "--output-dir") == 0)
        {
            if (++i >= argc)
            {
                fprintf(stderr, "Error: --output-dir requires a directory\n");
                exit(EXIT_FAILURE);
            }
            options->report.output_dir = argv[i];
        }
        else if (strcmp(argv[i], "--device") == 0)
        {
            if (++i >= argc)
            {
                fprintf(stderr, "Error: --device requires a UID\n");
                exit(EXIT_FAILURE);
            }
            options->report.device_uid = argv[i];
        }
        else if (argv[i][0] != '-')
        {
            options->config_path = argv[i];
        }
        else
        {
            fprintf(stderr,
                    "Error: Unknown option '%s'. Use --help for usage information.\n",
                    argv[i]);
            exit(EXIT_FAILURE);
        }
    }

    if (!options->hardware_report &&
        (options->report.test_lcd || options->report.output_dir ||
         options->report.device_uid))
    {
        fprintf(stderr,
                "Error: --test-lcd, --output-dir, and --device require "
                "--hardware-report\n");
        exit(EXIT_FAILURE);
    }
}

/** @brief Check plugin dir is writable. */
static int verify_plugin_dir_permissions(const char *plugin_dir)
{
    if (!plugin_dir || !plugin_dir[0])
        return 1;

    if (access(plugin_dir, W_OK) != 0)
    {
        log_message(LOG_WARNING,
                    "Plugin directory not writable: %s (errno: %d) - Generated images may fail",
                    plugin_dir, errno);
        return 0;
    }

    log_message(LOG_INFO, "Plugin directory verified: %s", plugin_dir);
    return 1;
}

/** @brief Load config.json and check dir permissions. */
static int initialize_config_and_instance(const char *config_path, Config *config,
                                          int *pending_token)
{
    if (!load_plugin_config(config, config_path, pending_token))
        log_message(LOG_INFO, "Using hardcoded defaults (no usable config.json found)");

    log_message(LOG_INFO, "Running mode: %s",
                is_started_as_plugin() ? "CoolerControl plugin" : "standalone");

    if (!verify_plugin_dir_permissions(config->paths_images))
    {
        log_message(LOG_ERROR, "Failed to verify plugin directory permissions");
        return 0;
    }

    return 1;
}

/** @brief Verify the selected credential before activating it. */
static int initialize_coolercontrol_services(Config *config, int pending_token)
{
    PreparedDisplay display = {0};
    int ready = prepare_activation(config, &display, pending_token);
    if (!ready && pending_token && daemon_running())
    {
        log_message(LOG_WARNING, "Startup: pending token could not be activated; trying saved credentials");
        cleanup_prepared_display(&display);
        load_saved_plugin_token(config, s_config_path);
        ready = prepare_display(config, &display);
    }

    int success = ready && daemon_running() && init_coolercontrol_session(config) &&
                  activate_display(config, &display);
    cleanup_prepared_display(&display);
    if (!success && daemon_running())
    {
        log_message(LOG_ERROR, "CoolerControl session or LCD initialization failed");
        fprintf(stderr,
                "Check the CoolerControl connection to %s, the access token and LCD availability.\n",
                config->daemon_address);
    }
    return success;
}

/** @brief Fetch device info, validate sensors, log system state. */
static void initialize_device_info(Config *config)
{
    char device_uid[128] = {0};
    monitor_sensor_data_t temp_data = {0};
    char device_name[CONFIG_MAX_STRING_LEN] = {0};
    int api_screen_width = 0, api_screen_height = 0;

    if (!get_cached_lcd_device_data(config, device_uid, sizeof(device_uid),
                                    device_name, sizeof(device_name),
                                    &api_screen_width, &api_screen_height))
    {
        log_message(LOG_ERROR, "Could not retrieve device information");
        return;
    }

    const char *uid_display =
        (device_uid[0] != '\0') ? device_uid : "Unknown device UID";
    const char *name_display =
        (device_name[0] != '\0') ? device_name : "Unknown device";

    log_message(LOG_STATUS, "Device: %s [%s]", name_display, uid_display);

    if (!display_needs_sensor_data(config))
    {
        log_message(LOG_STATUS, "%s", display_uses_sensor_slots(config)
                     ? "Background-only mode: all sensor slots disabled"
                     : "Custom layout does not need sensor data");
    }
    else if (get_sensor_monitor_data(config, &temp_data))
    {
        if (temp_data.sensor_count > 0)
        {
            log_message(LOG_STATUS, "Sensor values successfully detected (%d sensors)",
                        temp_data.sensor_count);
        }
        else
        {
            log_message(LOG_WARNING,
                        "Sensor detection issues - no sensor values available");
        }
    }
    else if (daemon_running())
    {
        log_message(LOG_WARNING,
                    "Sensor detection issues - check CoolerControl connection");
    }

    if (daemon_running())
    {
        show_system_diagnostics(config, api_screen_width, api_screen_height);
        update_device_info_snapshot(config);
    }
}

static void cleanup_daemon_curl(void)
{
    cleanup_sensor_curl_handle();
    reset_coolercontrol_session();
    curl_global_cleanup();
}

/** @brief Release daemon resources and log shutdown. */
static void perform_cleanup(void)
{
    log_message(LOG_INFO, "Daemon shutdown initiated");
    __atomic_store_n(&running, 0, __ATOMIC_RELAXED);
    (void)pthread_mutex_lock(&s_shutdown_test.mutex);
    (void)pthread_cond_broadcast(&s_shutdown_test.changed);
    (void)pthread_mutex_unlock(&s_shutdown_test.mutex);
    stop_status_server();
    pthread_cond_destroy(&s_shutdown_test.changed);
    stream_stop();
    image_import_cleanup();
    cleanup_daemon_curl();
    log_message(LOG_INFO, "CoolerDash shutdown complete");
}

/** @brief Daemon entry point. */
int main(int argc, char **argv)
{
    CliOptions cli;
    parse_arguments(argc, argv, &cli);

    cc_safe_strcpy(s_display_mode_override, sizeof(s_display_mode_override),
                   cli.display_mode_override);

    log_message(LOG_STATUS, "CoolerDash v%s starting up...",
                COOLERDASH_VERSION);

    Config config = {0};
    int pending_token = 0;
    log_message(LOG_STATUS, "Loading configuration...");

    if (!cli.hardware_report)
    {
        setup_enhanced_signal_handlers();
        cc_set_running_check(daemon_running);
        s_config_path = find_plugin_config_path(cli.config_path);
        if (!initialize_config_and_instance(s_config_path, &config, &pending_token))
            return EXIT_FAILURE;
        if (!daemon_running())
            return EXIT_SUCCESS;

        if (!acquire_single_instance(config.paths_images))
            return EXIT_FAILURE;

        write_update_status("");
        /* Start the separate worker before initializing libcurl in this process. */
        if (daemon_running())
            refresh_update_status_async();
    }

    CURLcode curl_status = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (curl_status != CURLE_OK)
    {
        log_message(LOG_ERROR, "Failed to initialize libcurl: %s",
                    curl_easy_strerror(curl_status));
        release_single_instance();
        return EXIT_FAILURE;
    }

    if (cli.hardware_report)
    {
        int loaded =
            load_plugin_config_read_only(&config, cli.config_path);
        if (!loaded)
            log_message(LOG_INFO,
                        "Using hardcoded defaults (no config.json found)");
        int success = run_hardware_report(
            &config, &cli.report, COOLERDASH_VERSION);
        memset(config.access_token, 0, sizeof(config.access_token));
        curl_global_cleanup();
        return success ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    if (!init_shutdown_test_condition())
    {
        cleanup_daemon_curl();
        release_single_instance();
        return EXIT_FAILURE;
    }

    apply_display_mode_override(&config);

    g_config_ptr = &config;

    log_message(LOG_STATUS, "Initializing CoolerControl session...");
    if (!initialize_coolercontrol_services(&config, pending_token))
    {
        pthread_cond_destroy(&s_shutdown_test.changed);
        cleanup_daemon_curl();
        release_single_instance();
        return daemon_running() ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    int result = EXIT_SUCCESS;
    if (!daemon_running())
        goto cleanup;
    refresh_image_action_key();
    publish_plugin_config(&config, 1);
    start_status_server();

    if (stream_selected())
    {
        update_device_info_snapshot(&config);
    }
    else
    {
        log_message(LOG_STATUS, "CoolerDash initializing device cache...\n");
        initialize_device_info(&config);
    }

    if (!daemon_running())
        goto cleanup;
    if (!stream_selected())
        register_shutdown_image(&config);

    if (!daemon_running())
        goto cleanup;
    // Apply the initial display immediately, including generating the PNG
    // before CoolerControl tries to restore a saved image path.
    if (stream_selected())
    {
        stream_draw(&config);
        update_device_info_snapshot(&config);
    }
    else
    {
        log_message(LOG_INFO, "Rendering initial display image...");
        draw_display_image(&config);
    }

    if (daemon_running())
    {
        log_message(LOG_STATUS, "Starting daemon");
        result = run_daemon(&config);
    }

cleanup:
    perform_cleanup();
    release_single_instance();
    return result;
}
