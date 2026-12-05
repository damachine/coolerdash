/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../srv/cc_conf.h"
#include "config_internal.h"

/**
 * @brief Try to locate config.json.
 */
const char *find_plugin_config_path(const char *custom_path)
{
    if (custom_path)
    {
        FILE *fp = fopen(custom_path, "r");
        if (fp)
        {
            fclose(fp);
            return custom_path;
        }
    }

    static const char *possible_paths[] = {
        DEFAULT_COOLERDASH_PLUGIN_DIR "/config.json",
        "/etc/coolercontrol/plugins/coolerdash/config.json", /* symlink fallback */
        NULL};

    for (int i = 0; possible_paths[i] != NULL; i++)
    {
        FILE *fp = fopen(possible_paths[i], "r");
        if (fp)
        {
            fclose(fp);
            return possible_paths[i];
        }
    }

    return NULL;
}

/**
 * @brief Derive credentials.json path from config.json path.
 * @param config_json_path Path to config.json
 * @param cred_path Output buffer for credentials.json path
 * @param cred_path_size Size of output buffer
 * @return 1 on success, 0 on failure
 */
static int get_credentials_path(const char *config_json_path,
                                char *cred_path, size_t cred_path_size)
{
    if (!config_json_path || !cred_path)
        return 0;

    const char *last_slash = strrchr(config_json_path, '/');
    size_t dir_len = last_slash ? (size_t)(last_slash - config_json_path + 1) : 0;
    if (dir_len + 17 > cred_path_size) /* 17 = strlen("credentials.json") + 1 */
        return 0;

    memcpy(cred_path, config_json_path, dir_len);
    memcpy(cred_path + dir_len, "credentials.json", 17);
    return 1;
}

/**
 * @brief Load access_token from separate credentials.json file.
 * @details Credentials are stored separately so package updates never
 *          overwrite the user's access_token. The credentials file is
 *          expected in the same directory as config.json.
 * @param config_json_path Path to config.json (used to derive credentials path)
 * @param config Config struct to populate
 */
void config_load_credentials(const char *config_json_path, Config *config)
{
    if (!config_json_path || !config)
        return;

    /* config.json can carry a pending token. Prefer the persisted token when present. */

    char cred_path[CONFIG_MAX_PATH_LEN];
    if (!get_credentials_path(config_json_path, cred_path, sizeof(cred_path)))
        return;

    json_error_t error;
    json_t *root = json_load_file(cred_path, 0, &error);
    if (!root)
    {
        log_message(LOG_INFO, "No credentials.json at %s", cred_path);
        return;
    }

    const char *token = json_string_value(json_object_get(root, "access_token"));
    if (token && token[0] && strcmp(token, "***") != 0 &&
        strlen(token) < sizeof(config->access_token) && !strpbrk(token, "\r\n"))
    {
        SAFE_STRCPY(config->access_token, token);
        log_message(LOG_INFO, "Loaded access_token from credentials.json");
    }

    json_decref(root);
}

static int open_parent_directory(const char *path)
{
    char directory[CONFIG_MAX_PATH_LEN] = ".";
    const char *slash = strrchr(path, '/');
    if (slash)
    {
        size_t length = (size_t)(slash - path) + 1;
        if (length >= sizeof(directory))
        {
            errno = ENAMETOOLONG;
            return -1;
        }
        memcpy(directory, path, length);
        directory[length] = '\0';
    }
    return open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
}

static int dump_json_atomically(const char *path, const json_t *root,
                               const struct stat *original, int lease_fd, mode_t mode)
{
    char temp_path[CONFIG_MAX_PATH_LEN];
    int written = snprintf(temp_path, sizeof(temp_path), "%s.tmp.XXXXXX", path);
    if (written < 0 || (size_t)written >= sizeof(temp_path))
    {
        log_message(LOG_WARNING, "Temporary path for %s is too long", path);
        return 0;
    }

    int dir_fd = open_parent_directory(path);
    if (dir_fd < 0)
    {
        log_message(LOG_WARNING, "Failed to open directory for %s: %s", path, strerror(errno));
        return 0;
    }

    int fd = mkstemp(temp_path);
    if (fd == -1)
    {
        log_message(LOG_WARNING, "Failed to create temporary file for %s: %s", path, strerror(errno));
        close(dir_fd);
        return 0;
    }

    int success = 0;
    int replaced = 0;
    FILE *fp = NULL;
    struct stat temp;
    if ((original &&
         (fstat(fd, &temp) != 0 ||
          ((temp.st_uid != original->st_uid || temp.st_gid != original->st_gid) &&
           fchown(fd, original->st_uid, original->st_gid) != 0))) ||
        fchmod(fd, mode) != 0)
    {
        log_message(LOG_WARNING, "Failed to set permissions for %s: %s", path, strerror(errno));
        goto cleanup;
    }

    fp = fdopen(fd, "w");
    if (!fp)
    {
        log_message(LOG_WARNING, "Failed to open temporary file for %s: %s", path, strerror(errno));
        goto cleanup;
    }
    fd = -1;

    if (json_dumpf(root, fp, JSON_INDENT(2) | JSON_PRESERVE_ORDER) != 0 || fputc('\n', fp) == EOF ||
        fflush(fp) != 0 || fsync(fileno(fp)) != 0)
    {
        log_message(LOG_WARNING, "Failed to write %s: %s", path, strerror(errno));
        goto cleanup;
    }

    if (fclose(fp) != 0)
    {
        fp = NULL;
        log_message(LOG_WARNING, "Failed to close temporary file for %s: %s", path, strerror(errno));
        goto cleanup;
    }
    fp = NULL;

    /* Detect a replaced file or an interrupted lease before publishing. */
    struct stat current;
    if (original &&
        (fcntl(lease_fd, F_GETLEASE) != F_WRLCK ||
         stat(path, &current) != 0 || current.st_dev != original->st_dev ||
         current.st_ino != original->st_ino || current.st_size != original->st_size ||
         current.st_mtim.tv_sec != original->st_mtim.tv_sec ||
         current.st_mtim.tv_nsec != original->st_mtim.tv_nsec ||
         current.st_ctim.tv_sec != original->st_ctim.tv_sec ||
         current.st_ctim.tv_nsec != original->st_ctim.tv_nsec))
    {
        log_message(LOG_WARNING, "%s changed while being loaded; leaving it in place", path);
        goto cleanup;
    }

    if (rename(temp_path, path) != 0)
    {
        log_message(LOG_WARNING, "Failed to replace %s: %s", path, strerror(errno));
        goto cleanup;
    }
    replaced = 1;
    if (fsync(dir_fd) != 0)
    {
        log_message(LOG_WARNING, "Failed to sync directory for %s: %s", path, strerror(errno));
        goto cleanup;
    }
    success = 1;

cleanup:
    if (fp)
        fclose(fp);
    else if (fd != -1)
        close(fd);
    if (!replaced)
        unlink(temp_path);
    close(dir_fd);
    return success;
}

static int save_credentials_file(const char *config_json_path, const char *token)
{
    char cred_path[CONFIG_MAX_PATH_LEN];
    if (!get_credentials_path(config_json_path, cred_path, sizeof(cred_path)))
    {
        log_message(LOG_WARNING, "Could not derive credentials.json path from %s", config_json_path);
        return 0;
    }

    json_t *root = json_pack("{s:s}", "access_token", token);
    if (!root)
        return 0;

    int saved = dump_json_atomically(cred_path, root, NULL, -1, 0600);
    json_decref(root);
    if (saved)
        log_message(LOG_STATUS, "Access token persisted to credentials.json");
    return saved;
}

void load_saved_plugin_token(Config *config, const char *config_path)
{
    memset(config->access_token, 0, sizeof(config->access_token));
    config_load_credentials(config_path, config);
}

static int lock_plugin_config(const char *target, struct stat *original)
{
    /* CoolerControl writes through an O_NONBLOCK descriptor. A write lease
     * rejects new opens and cannot be acquired while another writer has it open. */
    const int fd = open(target, O_RDWR | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0 && fstat(fd, original) == 0 && S_ISREG(original->st_mode) &&
        fcntl(fd, F_SETLEASE, F_WRLCK) == 0 && fstat(fd, original) == 0)
        return fd;
    if (fd >= 0)
        close(fd);
    return -1;
}

int commit_plugin_token(const Config *config, const char *config_path)
{
    char *target = realpath(config_path, NULL);
    if (!target)
        return 0;

    struct stat original;
    const int fd = lock_plugin_config(target, &original);
    if (fd < 0)
    {
        log_message(LOG_WARNING, "Could not exclusively open config.json for token update");
        free(target);
        return 0;
    }

    int saved = 0;
    json_t *root = json_loadfd(fd, JSON_REJECT_DUPLICATES, NULL);
    json_t *daemon = json_object_get(root, "daemon");
    const char *pending = json_string_value(json_object_get(daemon, "access_token"));
    const char *address = json_string_value(json_object_get(daemon, "address"));
    if (!address || !*address)
        address = DEFAULT_DAEMON_ADDRESS;
    if (pending && strcmp(pending, config->access_token) == 0 &&
        strcmp(address, config->daemon_address) == 0 &&
        fcntl(fd, F_GETLEASE) == F_WRLCK &&
        save_credentials_file(config_path, config->access_token))
    {
        json_object_del(daemon, "access_token");
        saved = dump_json_atomically(target, root, &original, fd, original.st_mode & 0777);
    }
    if (!saved)
        log_message(LOG_WARNING, "Could not complete token update for %s", config_path);

    json_decref(root);
    close(fd);
    free(target);
    return saved;
}

/* CoolerControl serves this file through its authenticated plugin config API. */
int save_image_action_key(const char *config_path, const char *key)
{
    char *target = config_path ? realpath(config_path, NULL) : NULL;
    if (!target)
        return 0;

    int saved = 0;
    struct stat original;
    int fd = lock_plugin_config(target, &original);
    if (fd >= 0)
    {
        json_t *root = json_loadfd(fd, JSON_REJECT_DUPLICATES, NULL);
        saved = json_object_set_new(root, "image_action_key", json_string(key)) == 0 &&
                dump_json_atomically(target, root, &original, fd, 0600);
        json_decref(root);
        close(fd);
    }
    free(target);
    return saved;
}
