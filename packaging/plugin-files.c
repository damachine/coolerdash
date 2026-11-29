#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <unistd.h>

#define DIRECTORY_FLAGS (O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)

static const char *const plugin_files[] = {
    "README.md", "CHANGELOG.md", "VERSION", "shutdown.png", "manifest.toml", NULL,
};

static int open_directory(int parent, const char *name, int create)
{
    int fd = openat(parent, name, DIRECTORY_FLAGS);
    if (fd < 0 && create && errno == ENOENT &&
        (mkdirat(parent, name, 0755) == 0 || errno == EEXIST))
        fd = openat(parent, name, DIRECTORY_FLAGS);
    return fd;
}

/* Hold each directory open before resolving the next component. */
static int open_plugin_directory(const char *path, int create)
{
    char *parts = strdup(path);
    if (!parts)
        return -1;

    int fd = open(path[0] == '/' ? "/" : ".", DIRECTORY_FLAGS);
    char *cursor = NULL;
    char *part = strtok_r(parts, "/", &cursor);
    while (fd >= 0 && part)
    {
        int next = open_directory(fd, part, create);
        int error = errno;
        close(fd);
        fd = next;
        errno = error;
        part = strtok_r(NULL, "/", &cursor);
    }
    free(parts);
    return fd;
}

static int stage_file(int source, int stage, const char *name, mode_t mode)
{
    int input = openat(source, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (input < 0)
        return -1;

    int output = openat(stage, name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    ssize_t count = -1;
    if (output >= 0)
    {
        do
            count = sendfile(output, input, NULL, 65536);
        while (count > 0 || (count < 0 && errno == EINTR));
        if (count == 0)
            count = fchmod(output, mode);
    }
    int error = errno;
    if (output >= 0 && close(output) != 0 && count == 0)
    {
        count = -1;
        error = errno;
    }
    close(input);
    errno = error;
    return count == 0 ? 0 : -1;
}

static int remove_file(int dir, const char *name)
{
    return unlinkat(dir, name, 0) == 0 || errno == ENOENT ? 0 : -1;
}

static int install_files(int source, int stage, int plugin, int ui)
{
    if (stage_file(source, stage, "config.json", 0600) != 0 ||
        stage_file(source, stage, "index.html", 0644) != 0)
        return -1;
    for (const char *const *name = plugin_files; *name; name++)
        if (stage_file(source, stage, *name, 0644) != 0)
            return -1;

    /* Replace entries by name. Never open an existing plugin file as root. */
    for (const char *const *name = plugin_files; *name; name++)
        if (renameat(stage, *name, plugin, *name) != 0)
            return -1;
    if (renameat(stage, "index.html", ui, "index.html") != 0 ||
        remove_file(ui, "update-status.js") != 0)
        return -1;

    if (renameat2(stage, "config.json", plugin, "config.json", RENAME_NOREPLACE) == 0)
        return 0;
    if (errno != EEXIST || renameat(stage, "config.json", plugin, "config.json.new") != 0)
        return -1;
    puts("Existing config.json preserved. New defaults saved as config.json.new.");
    return 0;
}

static int install_plugin(int source, int plugin, int ui)
{
    /* Stage on the destination filesystem in a directory only we can write. */
    char name[64];
    snprintf(name, sizeof(name), ".coolerdash-install-%ld", (long)getpid());
    if (mkdirat(plugin, name, 0700) != 0)
        return -1;

    int stage = open_directory(plugin, name, 0);
    struct stat st;
    int result = -1;
    if (stage >= 0 && fstat(stage, &st) == 0)
    {
        if (st.st_uid == geteuid() && (st.st_mode & (S_IRWXG | S_IRWXO)) == 0)
        {
            result = install_files(source, stage, plugin, ui);
            int error = errno;
            for (const char *const *file = plugin_files; *file; file++)
                (void)remove_file(stage, *file);
            (void)remove_file(stage, "config.json");
            (void)remove_file(stage, "index.html");
            errno = error;
        }
        else
            errno = EPERM;
    }
    int error = errno;
    if (stage >= 0)
        close(stage);
    if (unlinkat(plugin, name, AT_REMOVEDIR) != 0 && result == 0)
        return -1;
    errno = error;
    return result;
}

static int save_config(int plugin)
{
    char backup[256] = "config.json.manual-save";
    while (renameat2(plugin, "config.json", plugin, backup, RENAME_NOREPLACE) != 0)
    {
        if (errno == ENOENT)
            return 0;
        if (errno != EEXIST)
            return -1;
        if (strlen(backup) + sizeof(".old") > sizeof(backup))
        {
            errno = ENAMETOOLONG;
            return -1;
        }
        strcat(backup, ".old");
    }
    printf("Configuration preserved as %s\n", backup);
    return 0;
}

static int uninstall_plugin(int plugin, int ui)
{
    if (save_config(plugin) != 0)
        return -1;
    for (const char *const *name = plugin_files; *name; name++)
        if (remove_file(plugin, *name) != 0)
            return -1;
    if (remove_file(plugin, "update-status.json") != 0)
        return -1;
    if (ui >= 0)
    {
        if (remove_file(ui, "index.html") != 0 ||
            remove_file(ui, "update-status.js") != 0)
            return -1;
        if (unlinkat(plugin, "ui", AT_REMOVEDIR) != 0 &&
            errno != ENOTEMPTY && errno != EEXIST && errno != ENOENT)
            return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    int install = argc == 4 && strcmp(argv[1], "install") == 0;
    if (!install && (argc != 3 || strcmp(argv[1], "uninstall") != 0))
    {
        fprintf(stderr, "Usage: %s install DIRECTORY SOURCE | uninstall DIRECTORY\n", argv[0]);
        return EXIT_FAILURE;
    }

    int plugin = open_plugin_directory(argv[2], install);
    if (plugin < 0 && !install && errno == ENOENT)
        return EXIT_SUCCESS;
    if (plugin >= 0)
    {
        int ui = open_directory(plugin, "ui", install);
        int result = -1;
        if (ui >= 0 || (!install && errno == ENOENT))
        {
            if (install)
            {
                int source = open(argv[3], DIRECTORY_FLAGS);
                if (source >= 0)
                    result = install_plugin(source, plugin, ui);
            }
            else
                result = uninstall_plugin(plugin, ui);
        }
        /* Process exit closes the directory descriptors. */
        if (result == 0)
            return EXIT_SUCCESS;
    }
    perror(argv[2]);
    return EXIT_FAILURE;
}
