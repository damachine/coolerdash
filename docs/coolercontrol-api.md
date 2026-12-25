# CoolerControl API Integration

## Modules

| Module | File | Purpose |
|--------|------|---------|
| cc_main | `src/srv/cc_main.c/h` | Session management, auth, LCD upload |
| cc_conf | `src/srv/cc_conf.c/h` | Device cache and geometry |
| cc_device_api and cc_discovery | `src/srv/cc_device_api.c` and `src/srv/cc_discovery.c` | Device requests and LCD selection |
| cc_http | `src/srv/cc_http.c/h` | Response buffers and request cancellation |
| cc_sensor | `src/srv/cc_sensor.c/h` | Temperature retrieval |

## API Endpoints

| Endpoint | Method | Description |
|----------|--------|-------------|
| `/devices` | GET | Device enumeration on startup, reload, and recovery |
| `/status` | POST | Temperature sensor data |
| `/devices/{uid}/settings/{channel}/lcd` | PUT | Apply generated LCD image path |
| `/devices/{uid}/settings/{channel}/lcd/images` | POST | Process a GIF for native playback |
| `/devices/{uid}/settings/{channel}/lcd/shutdown-image` | PUT | Register shutdown image |

Base URL: `http://localhost:11987` (configurable)
Auth: `Authorization: Bearer cc_<uuid>`

The JSON LCD update passes a filesystem path, so CoolerControl must be able to
read the generated image at the same path. The default setup therefore expects
CoolerDash and CoolerControl to run on the same host.

---

## Session Lifecycle

```
1. init_coolercontrol_session()
   - Create a libcurl handle after main initializes libcurl
   - Build "Authorization: Bearer cc_<uuid>" header

2. Main loop (reuse session)
   - get_sensor_monitor_data()  → POST /status
   - send_image_to_lcd()     → PUT /devices/{uid}/settings/{channel}/lcd

3. reset_coolercontrol_session()
   - Release the libcurl handle before main cleans up libcurl
```

---

## cc_main — Session & Upload

### Session State

```c
typedef struct {
    CURL *curl_handle;
    char access_token[CC_BEARER_HEADER_SIZE];
} CoolerControlSession;
```

### Public API

| Function | Purpose |
|----------|---------|
| `init_coolercontrol_session(config)` | Init CURL + Bearer header |
| `is_session_initialized()` | Check session state |
| `reset_coolercontrol_session()` | Release the LCD session handle |
| `send_image_to_lcd(config, image_path, device_uid)` | Apply generated PNG path via JSON PUT |

### LCD Upload

```
PUT {address}/devices/{uid}/settings/{channel}/lcd?log=false
Content-Type: application/json

{
  "mode": "image",
  "image_file_processed": "/var/lib/coolercontrol/plugins/coolerdash/coolerdash.png",
  "brightness": 80,
  "orientation": 0,
  "colors": []
}
```

CoolerDash rotates the generated image before this request. It always sends
`orientation: 0` to CoolerControl.

With all sensor slots disabled, CoolerDash can upload a complete GIF as
multipart form data with `mode=image` and `images[]`. Native playback uses
CoolerControl's cover fit and 90° rotation steps. On supported setups,
CoolerDash composes GIF frames with live data from `/status` and sends
individual PNGs using the LCD settings endpoint with `log=false`. When frame
streaming is unavailable, the standard upload uses a still background with
live sensor values. See [Animated GIF Backgrounds](plugin-integration.md#animated-gif-backgrounds).

### Shutdown Image (CC4)

Called once at startup. CC4 stores it server-side and displays it when CoolerControl stops.
CoolerDash detects PNG, GIF, JPEG, BMP, and TIFF content. At 0° it sends the
source image with the matching MIME type. At other angles it sends a rotated PNG
copy; an animated source uses its first frame.

```
PUT {address}/devices/{uid}/settings/{channel}/lcd/shutdown-image
```

### HTTP Response Buffer

```c
typedef struct http_response {
    char *data;
    size_t size;
    size_t capacity;
} http_response;
```

Growth strategy: `new_capacity = max(required_size, capacity * 3/2)`

---

## cc_conf — Device Cache

### Cache Structure

```c
static struct {
    int initialized;
    char device_uid[128];
    char device_name[CC_NAME_SIZE];
    char lcd_channel[CC_CHANNEL_SIZE];
    int screen_width;
    int screen_height;
} device_cache = {0};
```

The daemon publishes the cache after device selection. It refreshes the cache after request errors and keeps a working selection if discovery fails.

### Public API

| Function | Purpose |
|----------|---------|
| `cc_refresh_device_cache(config)` | Refresh the device cache |
| `get_cached_lcd_device_data(...)` | Read cached UID, name, dimensions |
| `get_cached_lcd_channel(config)` | Read detected `lcd`, `display`, or `screen` channel |
| `update_config_from_device(config)` | Apply the reported LCD width and height |
| `is_circular_display_device(name, w, h)` | Detect display shape |

### Device JSON Structure

```json
{
  "devices": [{
    "uid": "1234-5678-abcd",
    "name": "NZXT Kraken Elite",
    "d_type": "Liquidctl",
    "info": {
      "channels": {
        "lcd": {
          "lcd_info": { "screen_width": 640, "screen_height": 640 }
        }
      }
    }
  }]
}
```

### Circular Display Detection

- NZXT Kraken ≤240×240 → rectangular
- NZXT Kraken >240×240 → circular
- Other devices: check database, default rectangular

Override via `config.json`: `"shape": "rectangular"` or `"circular"`

### cc_safe_strcpy

Bounds-checked string copy with guaranteed null-termination. Use instead of `strcpy`/`strncpy`.

---

## cc_sensor — Temperature

### Data Structure

```c
typedef struct {
    float temp_cpu;
    float temp_gpu;
} monitor_sensor_data_t;
```

### API Request

```
POST {address}/status
Content-Type: application/json

{"all": false, "since": "1970-01-01T00:00:00.000Z"}
```

### Response

```json
{
  "devices": [{
    "d_type": "CPU",
    "status_history": [{
      "temps": [{ "name": "temp1", "temp": 45.0 }]
    }]
  }]
}
```

Sensor matching: CPU = `temp1`, GPU = name contains "GPU"/"gpu".
Validation: -50°C to 150°C range.

---

## Testing API Manually

```bash
# Devices
curl http://127.0.0.1:11987/devices \
    -H "Authorization: Bearer cc_<uuid>" | jq

# Temperature
curl -X POST http://127.0.0.1:11987/status \
    -H "Content-Type: application/json" \
    -H "Authorization: Bearer cc_<uuid>" \
    -d '{"all":false,"since":"1970-01-01T00:00:00.000Z"}' | jq

# Apply generated LCD image
curl -X PUT "http://127.0.0.1:11987/devices/{UID}/settings/{CHANNEL}/lcd?log=false" \
    -H "Authorization: Bearer cc_<uuid>" \
    -H "Content-Type: application/json" \
    -d '{"mode":"image","image_file_processed":"/var/lib/coolercontrol/plugins/coolerdash/coolerdash.png","brightness":80,"orientation":0,"colors":[]}'
```

---

## Troubleshooting

| Problem | Check |
|---------|-------|
| Session init fails | `systemctl status coolercontrold`, verify `access_token` |
| No LCD device found | `curl .../devices \| jq`, check for `"type": "Liquidctl"` |
| Temperature 0.0 | Check sensor names in `/status` response |
| Upload fails (401) | Token invalid or missing |
