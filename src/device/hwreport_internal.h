/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#ifndef HWREPORT_INTERNAL_H
#define HWREPORT_INTERNAL_H

#include <jansson.h>

#include "hwreport.h"

#define REPORT_SCHEMA_VERSION 2
#define REPORT_MAX_DEVICES 32
#define REPORT_MAX_USB_IDS 64
#define REPORT_MAX_SECRETS 96

typedef struct ReportBuffer
{
    char *data;
    size_t size;
    size_t capacity;
} ReportBuffer;

typedef struct ReportDevice
{
    char uid[128];
    char report_id[32];
    char name[256];
    char channel[128];
    int width;
    int height;
} ReportDevice;

typedef struct UsbId
{
    unsigned vendor_id;
    unsigned product_id;
} UsbId;

typedef struct ReportContext
{
    const Config *config;
    const HardwareReportOptions *options;
    json_t *warnings;
    ReportDevice devices[REPORT_MAX_DEVICES];
    size_t device_count;
    UsbId usb_ids[REPORT_MAX_USB_IDS];
    size_t usb_id_count;
    char *secrets[REPORT_MAX_SECRETS];
    size_t secret_count;
    char home_dir[HARDWARE_REPORT_PATH_SIZE];
} ReportContext;

int report_string_is_uint(const char *value);
void report_add_warning(ReportContext *context, const char *message);

int report_buffer_init(ReportBuffer *buffer, size_t capacity);
void report_buffer_free(ReportBuffer *buffer);
int report_buffer_append(ReportBuffer *buffer, const char *text, size_t length);
int report_http_request(const Config *config, const char *method,
                        const char *path, const char *body,
                        const char *content_type_header, ReportBuffer *response,
                        long *http_code);
json_t *report_get_json_endpoint(ReportContext *context, const char *path,
                                 const char *warning);
int report_run_command(char *const argv[], ReportBuffer *output,
                       int *exit_status);
void report_trim_line(char *value);
int report_read_small_file(const char *path, char *buffer, size_t buffer_size);

void report_add_secret(ReportContext *context, const char *value);
void report_free_secrets(ReportContext *context);
char *report_redact_text(const ReportContext *context, const char *input);
int report_redact_json_strings(const ReportContext *context, json_t *value);
json_t *report_collect_filtered_logs(ReportContext *context);

const char *report_json_string_or_null(const json_t *object, const char *key);
void report_copy_string_field(json_t *destination, const char *destination_key,
                              const json_t *source, const char *source_key);
void report_copy_integer_field(json_t *destination, const char *destination_key,
                               const json_t *source, const char *source_key);
json_t *report_sanitize_health(const json_t *health);
json_t *report_collect_devices(ReportContext *context, const json_t *root);

json_t *report_collect_system_info(ReportContext *context);
json_t *report_collect_liquidctl(ReportContext *context);
json_t *report_collect_usb_devices(ReportContext *context);

json_t *report_run_optional_lcd_test(
    ReportContext *context, const HardwareReportOptions *options);
void report_set_test_status(json_t *test, const char *status,
                            const char *reason);

char *report_render_markdown(const json_t *root);
int report_write_atomic_file(const char *path, const char *contents,
                             size_t length);
int report_validate_output_directory(const char *path);

#endif
