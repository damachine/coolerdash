/* SPDX-License-Identifier: MIT */

#include "cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "device/config.h"
#include "srv/cc_conf.h"

/** @brief Print usage information and exit hints. */
static void show_help(const char *program_name, const char *version)
{
    if (!program_name)
        program_name = "coolerdash";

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

/** @brief Parse CLI arguments. */
void cli_parse_arguments(int argc, char **argv, const char *version, CliOptions *options)
{
    memset(options, 0, sizeof(*options));
    options->config_path = DEFAULT_COOLERDASH_PLUGIN_DIR "/config.json";

    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            show_help(argv[0], version);
            exit(EXIT_SUCCESS);
        }
        else if (strcmp(argv[i], "-v") == 0 ||
                 strcmp(argv[i], "--verbose") == 0)
        {
            options->verbose = 1;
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
