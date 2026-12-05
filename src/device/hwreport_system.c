/**
 * @author Christian Kühn (damachin3 at proton dot me)
 * @Maintainer: Christian Kühn (damachin3 at proton dot me)
 * @website https://github.com/damachine/coolerdash
 * @license MIT
 *    This software is provided "as is", without warranty of any kind...
 */

#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "hwreport_internal.h"

#define REPORT_NZXT_VENDOR_ID 0x1e71U

json_t *report_collect_system_info(ReportContext *context)
{
    json_t *system = json_object();
    if (!system)
        return NULL;

    struct utsname data;
    if (uname(&data) == 0)
    {
        json_object_set_new(system, "kernel", json_string(data.release));
        json_object_set_new(system, "architecture", json_string(data.machine));
        report_add_secret(context, data.nodename);
    }
    else
    {
        report_add_warning(context, "Unable to read kernel information");
    }

    FILE *os_release = fopen("/etc/os-release", "r");
    if (!os_release)
    {
        report_add_warning(context, "Unable to read /etc/os-release");
        return system;
    }

    char line[1024];
    while (fgets(line, sizeof(line), os_release))
    {
        char *separator = strchr(line, '=');
        if (!separator)
            continue;
        *separator = '\0';
        char *value = separator + 1;
        report_trim_line(value);
        size_t length = strlen(value);
        if (length >= 2 &&
            ((value[0] == '"' && value[length - 1] == '"') ||
             (value[0] == '\'' && value[length - 1] == '\'')))
        {
            value[length - 1] = '\0';
            value++;
        }

        if (strcmp(line, "ID") == 0)
            json_object_set_new(system, "distribution_id", json_string(value));
        else if (strcmp(line, "VERSION_ID") == 0)
            json_object_set_new(system, "distribution_version",
                                json_string(value));
        else if (strcmp(line, "PRETTY_NAME") == 0)
            json_object_set_new(system, "distribution", json_string(value));
    }
    fclose(os_release);
    return system;
}

static void remember_usb_id(ReportContext *context, unsigned vendor,
                            unsigned product)
{
    if (!context || context->usb_id_count >= REPORT_MAX_USB_IDS)
        return;
    for (size_t i = 0; i < context->usb_id_count; i++)
    {
        if (context->usb_ids[i].vendor_id == vendor &&
            context->usb_ids[i].product_id == product)
            return;
    }
    context->usb_ids[context->usb_id_count].vendor_id = vendor;
    context->usb_ids[context->usb_id_count].product_id = product;
    context->usb_id_count++;
}

json_t *report_collect_liquidctl(ReportContext *context)
{
    json_t *result = json_object();

    ReportBuffer version;
    int status = 0;
    if (report_buffer_init(&version, 256))
    {
        char *const argv[] = {"liquidctl", "--version", NULL};
        if (report_run_command(argv, &version, &status) && status == 0)
        {
            report_trim_line(version.data);
            char *clean = report_redact_text(context, version.data);
            if (clean)
            {
                json_object_set_new(result, "version", json_string(clean));
                free(clean);
            }
        }
        else
        {
            report_add_warning(context, "liquidctl command is unavailable");
        }
        report_buffer_free(&version);
    }

    ReportBuffer listing;
    if (!report_buffer_init(&listing, 4096))
        return result;

    char *const argv[] = {"liquidctl", "list", "--json", NULL};
    if (!report_run_command(argv, &listing, &status) || status != 0)
    {
        report_add_warning(context, "Unable to collect liquidctl list --json");
        report_buffer_free(&listing);
        return result;
    }

    json_error_t error;
    json_t *raw = json_loadb(listing.data, listing.size, 0, &error);
    report_buffer_free(&listing);
    if (!json_is_array(raw))
    {
        if (raw)
            json_decref(raw);
        report_add_warning(context, "liquidctl list returned an unsupported JSON shape");
        return result;
    }

    json_t *devices = json_array();
    size_t index;
    json_t *device;
    json_array_foreach(raw, index, device)
    {
        if (!json_is_object(device))
            continue;

        const char *serial = report_json_string_or_null(device, "serial_number");
        if (serial)
            report_add_secret(context, serial);

        json_t *clean = json_object();
        report_copy_string_field(clean, "description", device, "description");
        report_copy_string_field(clean, "bus", device, "bus");
        report_copy_string_field(clean, "driver", device, "driver");
        report_copy_integer_field(clean, "vendor_id", device, "vendor_id");
        report_copy_integer_field(clean, "product_id", device, "product_id");
        report_copy_integer_field(clean, "release_number", device, "release_number");

        const json_t *vendor = json_object_get(device, "vendor_id");
        const json_t *product = json_object_get(device, "product_id");
        if (json_is_integer(vendor) && json_is_integer(product))
        {
            remember_usb_id(context,
                            (unsigned)json_integer_value(vendor),
                            (unsigned)json_integer_value(product));
        }
        json_array_append_new(devices, clean);
    }
    json_object_set_new(result, "devices", devices);
    json_decref(raw);
    return result;
}

static int liquidctl_usb_id_matches(const ReportContext *context,
                                    unsigned vendor, unsigned product)
{
    for (size_t i = 0; i < context->usb_id_count; i++)
    {
        if (context->usb_ids[i].vendor_id == vendor &&
            context->usb_ids[i].product_id == product)
            return 1;
    }
    return 0;
}

static int read_hex_file(const char *path, unsigned *value)
{
    char buffer[32];
    if (!report_read_small_file(path, buffer, sizeof(buffer)))
        return 0;
    char *end = NULL;
    errno = 0;
    unsigned long parsed = strtoul(buffer, &end, 16);
    if (errno != 0 || end == buffer || *end != '\0' || parsed > UINT32_MAX)
        return 0;
    *value = (unsigned)parsed;
    return 1;
}

static const char *usb_sysfs_root(void)
{
#ifdef HARDWARE_REPORT_TESTING
    const char *override = getenv("COOLERDASH_REPORT_USB_SYSFS");
    if (override && override[0] == '/')
        return override;
#endif
    return "/sys/bus/usb/devices";
}

static void copy_sysfs_attribute(json_t *destination,
                                 const char *destination_key,
                                 const char *directory,
                                 const char *filename)
{
    char path[1024];
    int written = snprintf(path, sizeof(path), "%s/%s", directory, filename);
    if (written < 0 || (size_t)written >= sizeof(path))
        return;

    char value[512];
    if (report_read_small_file(path, value, sizeof(value)))
        json_object_set_new(destination, destination_key, json_string(value));
}

static void copy_sysfs_driver(json_t *destination, const char *directory)
{
    char path[1024];
    int written = snprintf(path, sizeof(path), "%s/driver", directory);
    if (written < 0 || (size_t)written >= sizeof(path))
        return;

    char target[1024];
    ssize_t length = readlink(path, target, sizeof(target) - 1);
    if (length <= 0)
        return;
    target[length] = '\0';
    const char *name = strrchr(target, '/');
    json_object_set_new(destination, "driver",
                        json_string(name ? name + 1 : target));
}

static json_t *collect_usb_endpoints(const char *interface_path)
{
    json_t *endpoints = json_array();
    DIR *directory = opendir(interface_path);
    if (!directory)
        return endpoints;

    const struct dirent *entry;
    while ((entry = readdir(directory)) != NULL)
    {
        if (strncmp(entry->d_name, "ep_", 3) != 0)
            continue;

        char endpoint_path[1024];
        int written = snprintf(endpoint_path, sizeof(endpoint_path), "%s/%s",
                               interface_path, entry->d_name);
        if (written < 0 || (size_t)written >= sizeof(endpoint_path))
            continue;

        json_t *endpoint = json_object();
        copy_sysfs_attribute(endpoint, "address", endpoint_path,
                             "bEndpointAddress");
        copy_sysfs_attribute(endpoint, "attributes", endpoint_path,
                             "bmAttributes");
        copy_sysfs_attribute(endpoint, "max_packet_size", endpoint_path,
                             "wMaxPacketSize");
        copy_sysfs_attribute(endpoint, "interval", endpoint_path, "interval");
        copy_sysfs_attribute(endpoint, "type", endpoint_path, "type");
        copy_sysfs_attribute(endpoint, "direction", endpoint_path,
                             "direction");
        json_array_append_new(endpoints, endpoint);
    }
    closedir(directory);
    return endpoints;
}

static json_t *collect_usb_interfaces(const char *root,
                                      const char *device_name)
{
    json_t *interfaces = json_array();
    DIR *directory = opendir(root);
    if (!directory)
        return interfaces;

    const size_t device_name_length = strlen(device_name);
    const struct dirent *entry;
    while ((entry = readdir(directory)) != NULL)
    {
        if (strncmp(entry->d_name, device_name, device_name_length) != 0 ||
            entry->d_name[device_name_length] != ':')
            continue;

        char interface_path[1024];
        int written = snprintf(interface_path, sizeof(interface_path), "%s/%s",
                               root, entry->d_name);
        if (written < 0 || (size_t)written >= sizeof(interface_path))
            continue;

        json_t *interface = json_object();
        copy_sysfs_attribute(interface, "number", interface_path,
                             "bInterfaceNumber");
        copy_sysfs_attribute(interface, "alternate_setting", interface_path,
                             "bAlternateSetting");
        copy_sysfs_attribute(interface, "endpoint_count", interface_path,
                             "bNumEndpoints");
        copy_sysfs_attribute(interface, "class", interface_path,
                             "bInterfaceClass");
        copy_sysfs_attribute(interface, "subclass", interface_path,
                             "bInterfaceSubClass");
        copy_sysfs_attribute(interface, "protocol", interface_path,
                             "bInterfaceProtocol");
        copy_sysfs_attribute(interface, "description", interface_path,
                             "interface");
        copy_sysfs_driver(interface, interface_path);
        json_object_set_new(interface, "endpoints",
                            collect_usb_endpoints(interface_path));
        json_array_append_new(interfaces, interface);
    }
    closedir(directory);
    return interfaces;
}

json_t *report_collect_usb_devices(ReportContext *context)
{
    json_t *devices = json_array();

    const char *root = usb_sysfs_root();
    DIR *directory = opendir(root);
    if (!directory)
    {
        report_add_warning(context, "Unable to inspect USB devices through sysfs");
        return devices;
    }

    const struct dirent *entry;
    while ((entry = readdir(directory)) != NULL)
    {
        if (entry->d_name[0] == '.')
            continue;

        char path[1024];
        char device_path[1024];
        unsigned vendor = 0;
        unsigned product = 0;
        int written = snprintf(device_path, sizeof(device_path), "%s/%s",
                               root, entry->d_name);
        if (written < 0 || (size_t)written >= sizeof(device_path))
            continue;
        written = snprintf(path, sizeof(path), "%s/idVendor", device_path);
        if (written < 0 || (size_t)written >= sizeof(path) ||
            !read_hex_file(path, &vendor))
            continue;
        written = snprintf(path, sizeof(path), "%s/idProduct", device_path);
        if (written < 0 || (size_t)written >= sizeof(path) ||
            !read_hex_file(path, &product) ||
            (vendor != REPORT_NZXT_VENDOR_ID &&
             !liquidctl_usb_id_matches(context, vendor, product)))
            continue;

        json_t *clean = json_object();
        char id[16];
        snprintf(id, sizeof(id), "%04x:%04x", vendor, product);
        json_object_set_new(clean, "vid_pid", json_string(id));
        json_object_set_new(
            clean, "matched_by",
            json_string(liquidctl_usb_id_matches(context, vendor, product)
                            ? "liquidctl"
                            : "nzxt_vendor"));

        copy_sysfs_attribute(clean, "manufacturer", device_path,
                             "manufacturer");
        copy_sysfs_attribute(clean, "product", device_path, "product");
        copy_sysfs_attribute(clean, "release", device_path, "bcdDevice");
        copy_sysfs_attribute(clean, "usb_version", device_path, "version");
        copy_sysfs_attribute(clean, "speed_mbps", device_path, "speed");
        copy_sysfs_attribute(clean, "device_class", device_path,
                             "bDeviceClass");
        copy_sysfs_attribute(clean, "device_subclass", device_path,
                             "bDeviceSubClass");
        copy_sysfs_attribute(clean, "device_protocol", device_path,
                             "bDeviceProtocol");
        copy_sysfs_attribute(clean, "max_packet_size_0", device_path,
                             "bMaxPacketSize0");
        copy_sysfs_attribute(clean, "configuration_count", device_path,
                             "bNumConfigurations");
        copy_sysfs_attribute(clean, "configuration_value", device_path,
                             "bConfigurationValue");
        copy_sysfs_attribute(clean, "interface_count", device_path,
                             "bNumInterfaces");
        copy_sysfs_attribute(clean, "configuration", device_path,
                             "configuration");
        copy_sysfs_attribute(clean, "attributes", device_path,
                             "bmAttributes");
        copy_sysfs_attribute(clean, "max_power", device_path, "bMaxPower");
        json_object_set_new(clean, "interfaces",
                            collect_usb_interfaces(root, entry->d_name));

        json_array_append_new(devices, clean);
    }
    closedir(directory);
    if (json_array_size(devices) == 0)
        report_add_warning(context,
                    "No matching liquidctl or NZXT USB device was found");
    return devices;
}
