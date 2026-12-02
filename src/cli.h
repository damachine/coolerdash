/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_CLI_H
#define COOLERDASH_CLI_H

#include "device/hwreport.h"

typedef struct
{
    const char *config_path;
    char display_mode_override[16];
    int verbose;
    int hardware_report;
    HardwareReportOptions report;
} CliOptions;

/* Exits after printing help or an argument error. */
void cli_parse_arguments(int argc, char **argv, const char *version, CliOptions *options);

#endif
