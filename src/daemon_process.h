/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_DAEMON_PROCESS_H
#define COOLERDASH_DAEMON_PROCESS_H

void daemon_setup_signals(void);
int daemon_running(void);
void daemon_request_stop(void);
int daemon_reload_pending(void);
int daemon_take_reload(void);

int daemon_acquire_instance(const char *runtime_dir);
void daemon_release_instance(void);

#endif
