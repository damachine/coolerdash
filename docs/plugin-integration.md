# Plugin Integration

CoolerDash runs as an unprivileged integration plugin. CoolerControl manages its
service lifecycle automatically; no separate service setup is needed.

## Authentication

Create a token with Write Access under CoolerControl's Access Protection, then
save it under Plugins > CoolerDash > Setup. CoolerDash checks the token
with CoolerControl, saves it with restricted permissions in `credentials.json`
and removes it from `config.json`. The stars in the token field are a visual
placeholder.

## Animated GIF Backgrounds

Select an animated GIF as the background and save. Leave the cooler and its LCD
channel enabled. CoolerDash uses native playback when the LCD supports it and
the selected layout only needs the background. On the Kraken 2023
(`1e71:300e`, firmware 2.x), CoolerDash can send composed frames through a local
CoolerControl 5.1.x or 5.2.x. This works with live overlays and custom layouts.
CoolerControl continues to handle sensor reads, pump and fan control, and LCD
transfers. Set **GIF Upload Limit** under **Display → Background Image** to
choose 1–30 FPS (default 1). Limits of 5 FPS and higher are experimental and
can delay other device updates. CoolerDash submits one LCD update at a time and
starts the selected interval after each upload completes, so the actual
frame rate can be lower. If animation is unavailable
or a frame update fails, CoolerDash shows a still background with live sensor
overlays.

The existing direct USB path is available on these displays when the LCD
channel has already been released in CoolerControl:

| Device | Direct stream | Frame rate limit |
|---|---|---|
| Kraken Elite V2 (`1e71:3012`) | Q565 at 640 × 640 | 12 fps |
| Kraken Base (2023, `1e71:300e`) with firmware 2.x | RGB565 at 240 × 240 | 5 fps |

For direct LCD access, connect to the local CoolerControl daemon. Reset the LCD
setting and disable that LCD channel. Keep the cooler enabled so CoolerControl
can read sensors and manage the pump and fans. The unprivileged plugin account
needs access to the LCD's USB and hidraw nodes. Stop the CoolerDash stream before
re-enabling the LCD channel or using another LCD controller. The USB claim covers
the bulk interface, and the HID interface is shared with CoolerControl for
device monitoring and cooling control.

The stream accepts a GIF up to 16 MiB with a canvas up to 2048×2048 and a
64 MiB decoded frame budget. CoolerDash polls sensors at most once per second.
CoolerDash checks the same device's LCD release while streaming and closes
the USB session if CoolerControl withdraws or cannot confirm the release.
It also checks for device removal while an RGB565 frame stays on screen.
Unchanged RGB565 frames are skipped after the first frame has primed both
buffers. After a failure CoolerDash waits five seconds and checks ownership
again before reopening the stream. The CoolerControl shutdown image test
requires an enabled LCD channel.

## Shutdown Image

CoolerDash registers the shutdown image at startup, after relevant settings or
image content change on reload, and after device cache recovery. It uses
CoolerControl's shutdown-image API:

```
PUT /devices/{uid}/settings/{channel}/lcd/shutdown-image
```

CoolerControl stores the image and displays it when it stops. Configure a custom
shutdown image via `paths.image_shutdown`, or keep the default file at
`/var/lib/coolercontrol/plugins/coolerdash/shutdown.png`.

When the CoolerControl LCD channel is already in Image mode, CoolerDash also
updates its saved preview at startup and when its source image changes on
reload. The preview uses the configured background image when available, or
the shutdown image otherwise. CoolerControl stores this preview in `lcd_images`
with its existing brightness and orientation settings.

The UI can import a local image into the plugin-owned directory as
`user-shutdown-image`. Each successful import atomically replaces that one file;
a failed import keeps the previous image. Images are limited to 16 MiB and 32
megapixels. The UI shows a still preview of the selected image; animated
GIFs show their first frame. Save the settings after import so CoolerDash
restarts and registers the new shutdown image. Existing custom paths remain in
the configuration until another image is selected. A path in a private home
directory may be unreadable to the plugin.

"Show on LCD for 5 seconds" sends the selected image to the physical display
without stopping CoolerControl. The normal dashboard resumes after five seconds.
This checks the image and LCD upload, but the actual CoolerControl shutdown hook
still requires a shutdown test.

CoolerDash detects PNG, GIF, JPEG, BMP, and TIFF files by content. At 0° it
sends the original file with its matching MIME type; animated GIF support then
depends on the LCD device and driver. At other angles it sends a rotated PNG
copy. For animated sources, that copy contains the first frame.

![Shutdown image preview](../images/shutdown.png)

## Plugin UI

Theme-adaptive UI using CoolerControl CSS variables + Tailwind CSS + PrimeIcons.

### CSS Variables

```css
--colors-bg-one       /* Primary background */
--colors-bg-two       /* Secondary background */
--colors-border-one   /* Border color */
--colors-text         /* Text color */
--colors-accent       /* Accent color */
```

### Manifest

```toml
version = "{{VERSION}}"
privileged = false
url = "https://github.com/damachine/coolerdash"
```

Displayed on the CoolerControl plugin page.

## Settings UI Sections

- Daemon: API address, access token
- Display: Mode, refresh interval, brightness, orientation
- Advanced: Display dimensions

## Background Preview

The image controls load a thumbnail through
`pluginFetch('/background-preview?path=' + encodeURIComponent(path))` on the
existing loopback plugin data server. The path must name a configured image, a
managed import or the bundled shutdown image. Both preview endpoints accept
regular PNG, GIF, JPEG, BMP and TIFF files, with limits of 16 MiB and 32
megapixels. Thumbnail output fits within 480 × 480 pixels. GIFs produce a still
frame, independently of device animation.

The preview renderer applies background fit, zoom, color and overlay settings
to the full layout. Clearing the path restores the solid background color.
The plugin executable must be running for thumbnail and layout preview requests.

Image imports and the live LCD test use your signed-in CoolerControl session.
CoolerDash publishes a key for these actions through the authenticated plugin
configuration API. The daemon uses the access token you saved in Setup for
its own CoolerControl API requests.

## Display Preview

The Display tab can send its unsaved configuration as JSON to the loopback
`POST /render-preview` endpoint. CoolerDash renders deterministic sample sensor
values with the production Cairo renderer and returns a PNG data URI. The
endpoint writes only private temporary files, does not save the configuration,
does not query live sensors and never uploads an image to the LCD. Requests are
limited to 64 KiB.

Circle (Rings) previews also return `ring_defaults`, keyed by each ring's
`tuning_key`. The colors include sensor thresholds for the sample readings.

The Custom Layout editor sends only the active draft and the display settings
it needs. Its preview keeps the rendered image at the device resolution.

Image widgets use `POST /widget-image-import` with the same authorization
and chunked upload as background and shutdown images. The finish response
returns the immutable local image ID stored in the widget configuration.

## System Font Selection

The Font Face field loads installed family names from Fontconfig through the
loopback `/fonts` endpoint. It remains editable so an existing or custom family
name can still be saved when discovery is unavailable. Only the selected family
name is stored in `font.face` in the plugin configuration.

## Related

- [Configuration Guide](config-guide.md)
- [Plugin UI Theming](plugin-ui-theming.md)
- [CoolerControl Custom Device Plugin](https://gitlab.com/coolercontrol/cc-plugin-custom-device)
