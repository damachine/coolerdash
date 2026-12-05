# CoolerDash Developer Guide

**C99** | **Linux x86-64** | **MIT License**
Author: Christian Kühn (damachin3@proton.me)
Repository: https://github.com/damachine/coolerdash

---

## Architecture

CoolerControl starts the daemon. The daemon loads the configuration, prepares the selected display, and starts the local HTTP endpoint for the plugin UI. The render loop polls sensors and sends PNG frames through CoolerControl or streams directly to a released USB LCD.

The daemon thread owns live configuration and the LCD session. The USB sensor worker receives a configuration snapshot. The HTTP thread reads published state and queues LCD test requests for the daemon thread.

| Area | Source and responsibility |
|------|---------------------------|
| Daemon | `main.c` schedules rendering. `daemon_config.c` prepares and applies configuration changes. `daemon_process.c` owns signals and the instance lock. |
| Configuration | `device/config.c` loads display settings. `config_style.c` handles layout, color, and font options. `config_sensors.c` handles sensor settings and legacy keys. `config_storage.c` handles files and credentials. |
| CoolerControl client | `srv/cc_device_api.c` fetches devices and LCD settings. `cc_discovery.c` selects an LCD and checks USB ownership. `cc_conf.c` owns the device cache. |
| Requests | `srv/cc_http.c` handles response buffers and request cancellation. `cc_main.c` owns the active LCD session. `cc_sensor.c` polls readings, and `cc_sensor_slots.c` resolves sensor selections. |
| HTTP plugin endpoint | `srv/plugin_http.c` handles connections. `plugin_api.c` routes requests. `device_info.c` publishes display details. |
| Rendering and output | `mods/display.c` dispatches display modes. The renderer shares widgets and drawing helpers. `mods/stream.c` and `device/lcd.c` handle direct USB output. |
| Hardware report | `device/hwreport.c` assembles the report. The other `hwreport_*.c` files collect data, redact it, write the report, and run the optional LCD test. |

## Plugin UI

The source template is [ui/index.html](../etc/coolercontrol/plugins/coolerdash/ui/index.html). It includes HTML panels, CSS by purpose, and JavaScript for settings, discovery, images, and the layout editor.

Run `make ui` to build `build/index.html`. The build embeds the factory configuration from `config.json`. The installed page uses the CoolerControl SDK and assembles into one HTML file with no browser bundler. Keep the script order in the template when adding a fragment.

## Build System

```bash
make                # C99 daemon and assembled plugin UI
make ui             # Assemble only the plugin UI
make clean          # Remove build artifacts
make debug          # Debug build with AddressSanitizer
make install-deps   # Install dependencies only
sudo make install   # Install dependencies, build, and install
sudo make uninstall # Remove program files and preserve user data
```

Compiler flags:
```makefile
CFLAGS ?= -Wall -Wextra -O2
CFLAGS += -std=c99 -pthread
PKG_DEPS = cairo fontconfig gdk-pixbuf-2.0 jansson libcurl libusb-1.0 hidapi-hidraw
CPPFLAGS += $(shell pkg-config --cflags $(PKG_DEPS))
LDLIBS = $(shell pkg-config --libs $(PKG_DEPS)) -lm -pthread
```

Dependencies: `cairo`, `coolercontrold`, `fontconfig`, `gdk-pixbuf`, `jansson`, `libcurl`, `libusb`, `hidapi`, `glibc`, `ttf-roboto`

---

## Configuration System

The loader combines saved values with defaults. During startup and reload, CoolerDash checks the configuration against CoolerControl before applying it. When a managed LCD is available, its reported dimensions take precedence.

Add the field to `Config` and parse it in the module that owns the setting. Update the shipped `config.json` and the [configuration guide](config-guide.md). Keep legacy keys readable when the new field replaces an existing setting.

## Rendering Pipeline

```
draw_display_image(config)
 ├─ get_cached_lcd_device_data()
 ├─ get_sensor_monitor_data()
 └─ dispatch → draw_dual_image() or draw_circle_image()
      ├─ cairo_image_surface_create(ARGB32, w, h)
      ├─ cairo_create(surface)
      ├─ draw background + bars + labels + temperatures
      ├─ cairo_surface_write_to_png(surface, path)
      ├─ cairo_destroy(cr) + cairo_surface_destroy(surface)
      └─ send_image_to_lcd(config, path, uid)
```

### Display Shape

- Known devices resolve through `device/profile.c`.
- VID:PID is canonical; model tokens plus exact resolution are the current API fallback.
- Unknown devices retain the legacy resolution heuristic for compatibility.

### Scaling

Base resolution: 240×240. Content scales dynamically.
Circular bars use `2 × sqrt(radius² - distance²)` at their actual vertical
position. Text lanes and extra information use the same circle geometry.

---

## Code Style

- C99 + POSIX.1-2001
- 4 spaces, no tabs, 120 char max line
- Functions: `snake_case`, Structs: `PascalCase`, Constants: `UPPER_SNAKE_CASE`
- Use `cc_safe_strcpy()` instead of `strcpy`/`strncpy`
- Check every `malloc`, `fopen`, `curl_easy_perform`
- Return 1 on success, 0 on failure

### Logging

```c
log_message(LOG_INFO, "...");     // --verbose only
log_message(LOG_STATUS, "...");   // always shown
log_message(LOG_WARNING, "...");  // always shown
log_message(LOG_ERROR, "...");    // always shown
```

---

## Testing

```bash
# Isolated build and staged installation
make -j4 OBJDIR=/tmp/coolerdash-build BINDIR=/tmp/coolerdash-bin
make install DESTDIR=/tmp/coolerdash-stage REALOS=no \
    OBJDIR=/tmp/coolerdash-build BINDIR=/tmp/coolerdash-bin

# Service logs on systemd
journalctl -u coolercontrold.service -f
```

---

## References

- CoolerControl API: https://gitlab.com/coolercontrol/coolercontrol
- Cairo: https://www.cairographics.org/manual/
- libcurl: https://curl.se/libcurl/c/
- Jansson: https://jansson.readthedocs.io/
