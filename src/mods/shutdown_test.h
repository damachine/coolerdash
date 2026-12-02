/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_SHUTDOWN_TEST_H
#define COOLERDASH_SHUTDOWN_TEST_H

#include <signal.h>
#include <time.h>

struct Config;

typedef enum
{
    SHUTDOWN_TEST_UNAVAILABLE,
    SHUTDOWN_TEST_BUSY,
    SHUTDOWN_TEST_STREAMING,
    SHUTDOWN_TEST_FAILED,
    SHUTDOWN_TEST_SHOWN,
} ShutdownTestResult;

int shutdown_test_init(void);
void shutdown_test_wake(void);
void shutdown_test_destroy(void);

/* Submit a validated image from the HTTP worker and wait for the renderer. */
ShutdownTestResult shutdown_test_submit(const char *path, int rotation,
                                        const struct timespec *deadline);

/* The render thread owns the CoolerControl session. */
void shutdown_test_process(const struct Config *config);
void shutdown_test_wait_for_render(const struct timespec *deadline,
                                   const volatile sig_atomic_t *reload_pending);

#endif
