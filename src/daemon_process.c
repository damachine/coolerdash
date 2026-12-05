/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include "daemon_process.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "device/config.h"

#define COOLERDASH_LOCK_NAME ".coolerdash.lock"

static int s_instance_fd = -1;

static volatile sig_atomic_t running = 1;
static volatile sig_atomic_t reload_config = 0;

int daemon_running(void)
{
    return __atomic_load_n(&running, __ATOMIC_RELAXED);
}

void daemon_request_stop(void)
{
    __atomic_store_n(&running, 0, __ATOMIC_RELAXED);
}

int daemon_reload_pending(void)
{
    return __atomic_load_n(&reload_config, __ATOMIC_RELAXED) != 0;
}

int daemon_take_reload(void)
{
    return __atomic_exchange_n(&reload_config, 0, __ATOMIC_RELAXED) != 0;
}

int daemon_acquire_instance(const char *runtime_dir)
{
    if (!runtime_dir || runtime_dir[0] == '\0')
        return 0;

    char lock_path[CONFIG_MAX_PATH_LEN];
    int written = snprintf(lock_path, sizeof(lock_path),
                           "%s/%s", runtime_dir, COOLERDASH_LOCK_NAME);
    if (written < 0 || (size_t)written >= sizeof(lock_path))
    {
        log_message(LOG_ERROR, "Instance lock path is too long");
        return 0;
    }

    int fd = open(lock_path, O_RDWR | O_CREAT, 0600);
    if (fd == -1)
    {
        log_message(LOG_ERROR, "Failed to open %s: %s",
                    lock_path, strerror(errno));
        return 0;
    }

    if (fcntl(fd, F_SETFD, FD_CLOEXEC) == -1)
    {
        log_message(LOG_ERROR, "Failed to protect %s: %s",
                    lock_path, strerror(errno));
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

void daemon_release_instance(void)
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
    daemon_request_stop();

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
    int saved_errno = errno;
    __atomic_store_n(&reload_config, 1, __ATOMIC_RELAXED);
    static const char msg[] = "Received SIGHUP - scheduling config reload\n";
    ssize_t written = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)written;
    errno = saved_errno;
}

/** @brief Install signal handlers for SIGTERM/SIGINT/SIGQUIT/SIGHUP. */
void daemon_setup_signals(void)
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
