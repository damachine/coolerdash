/* SPDX-License-Identifier: MIT */

#ifndef CC_DEVICE_INTERNAL_H
#define CC_DEVICE_INTERNAL_H

#include "cc_conf.h"

void cc_lcd_firmware(const json_t *device, char *firmware, size_t size);
json_t *cc_fetch_device_settings(const Config *config, const char *uid, int local_only);

#endif
