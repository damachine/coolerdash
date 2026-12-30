# CoolerDash Configuration Guide

Config file: `/var/lib/coolercontrol/plugins/coolerdash/config.json`

Restart to apply changes:
```bash
sudo systemctl restart coolercontrold
```

---

## Daemon

```json
"daemon": {
    "address": "http://localhost:11987"
}
```

| Key | Default | Description |
|-----|---------|-------------|
| `address` | `http://localhost:11987` | CoolerControl API endpoint |

Set the access token in the **Setup** tab. CoolerDash checks it against
CoolerControl before saving it to `credentials.json` and removing it from
`config.json`. For displays managed by CoolerControl, verification includes
LCD write access. A token that could not be verified or stored stays pending.
Leave the token field empty to keep the saved token.

CoolerDash uses a Linux write lease on `config.json` to save token changes and
publish image action authorization on start or reload. CoolerControl serves
that authorization to the signed-in UI.

---

## Paths

```json
"paths": {
    "images": "/var/lib/coolercontrol/plugins/coolerdash",
    "image_coolerdash": "/var/lib/coolercontrol/plugins/coolerdash/coolerdash.png",
    "image_shutdown": "/var/lib/coolercontrol/plugins/coolerdash/shutdown.png"
}
```

| Key | Description |
|-----|-------------|
| `images` | Directory for generated images |
| `image_coolerdash` | Generated display image path |
| `image_background` | Optional PNG, animated GIF, JPEG, BMP, or TIFF background |
| `image_shutdown` | PNG, GIF, JPEG, BMP, or TIFF image shown on daemon shutdown |

With a nonzero orientation, CoolerDash uploads a rotated PNG copy of the shutdown image. Animated shutdown images use their first frame; the source file is not changed.

For a background-only display using native GIF playback, CoolerDash checks whether
the LCD is still available and resends the GIF after a detected disconnect.

If you previously disabled the LCD channel in CoolerControl for direct USB
streaming, re-enable it in CoolerControl. Older CoolerDash configurations
still load, and LCD output always uses the CoolerControl API.

---

## Display

```json
"display": {
    "mode": "dual",
    "width": 0,
    "height": 0,
    "refresh_interval": 3.5,
    "managed_gif_fps": 1,
    "brightness": 80,
    "orientation": 0,
    "circle_switch_interval": 8,
    "content_scale_factor": 0.98,
    "sensor_slot_1": "cpu",
    "sensor_slot_2": "none",
    "sensor_slot_3": "gpu"
}
```

| Key | Default | Description |
|-----|---------|-------------|
| `mode` | `dual` | `dual`, `split`, `circle`, `terminal`, `circle-rings`, or `custom` |
| `width` / `height` | `0` | Pixels. `0` = auto-detect from API |
| `refresh_interval` | `3.5` | Display update interval in seconds (0.01–60.0) |
| `managed_gif_fps` | `1` | GIF frame-rate limit from 1 to 30 for CoolerControl uploads. Limits of 5 and higher are experimental. The interval starts after each upload completes. |
| `brightness` | `80` | LCD brightness 0–100% |
| `orientation` | `0` | Clockwise software rotation, whole degrees `0`–`359`. CoolerControl receives `0`. The frame, including background images, rotates and fits the LCD. Uncovered corners use the background color. On non-circular displays, the Split ring follows the physical edge in PNG and GIF output. Existing quarter-turn values remain valid. |
| `tty_icon` | `large` | Prompt icon in TTY mode. Choose `large`, `small`, or `off`. |
| `dual_show_bars` | `true` | Shows the bars between the two readings in Dual. |
| `dual_bar_style` | `"flat"` | Shape of the Dual bars. Use `"flat"` for square corners or `"round"` for rounded corners. |
| `split_show_ring` | `true` | Shows the sensor ring around the display in Split. |
| `split_color_temperature` | `false` | Applies each sensor's threshold colors to the temperature text in Split. |
| `circle_switch_interval` | `8` | Screen rotation interval in Circle (Bars) and Circle (Rings) (1–60s) |
| `content_scale_factor` | `0.98` | Safe area percentage (0.5–1.0) |
| `sensor_slot_1/2/3` | `cpu`/`none`/`gpu` in Dual | Sensor assignment per slot. Set all visible slots to `none` for a background-only display. |

In Dual, slots 1 and 3 supply the upper and lower readings. The UI's
**Slot 2 · Center Bar** controls visibility and shape through these two settings.

In TTY, `layout.tty_slots` lists the five rows from top to bottom. The default
is `["cpu", "gpu", "liquid", "power", "ram-used"]`. Use `"none"` for any hidden
slot. Each active row can appear once.

The built-in element sets follow the [display mode defaults](display-modes.md#display-elements).
CoolerDash loads older files with element switches and uses the fixed element
set for built-in rendering. Existing Custom Layout widgets load from their
saved positions and settings.

---

## Custom Layouts

The [Layout Bank](display-modes.md#custom-layout) stores layouts in
`custom_layouts.items`. Set `custom_layouts.active_id` to one item's ID and
`display.mode` to `custom` to show it. An invalid or missing active layout
falls back to Split.

```json
{
  "active_id": "cpu",
  "items": [{
    "id": "cpu",
    "version": 1,
    "name": "CPU",
    "background": "#141927",
    "elements": [{
      "type": "value", "x": 220, "y": 400, "w": 560, "h": 200,
      "source": "cpu", "text": "CPU", "size": 32,
      "font": "mono", "color": "#e9f1ff"
    }]
  }]
}
```

The coordinates use a 0–1000 scale relative to the LCD's width and height.
Later elements draw over earlier ones. The font size is in pixels at 240 px.
Use `size: 0` to fit text to the widget, or a size from 8 to 120.
Set `font` on a value, text, clock, or date widget to a system font family. The
aliases `sans` and `mono` select the system's default sans-serif and monospace
families. If a named family is unavailable, the system selects a fallback.
Set `weight` to `bold` for bold text. Omit it or use `normal` for regular text.
Set `align` to `left`, `center`, or `right` to position text within the widget.
Omit it or use `auto` for the default alignment. Clocks, dates, and values without
labels are centered. Labels and values with labels are left aligned.
Use `"type": "clock"` to show the local time in HH:MM or `"type": "date"`
to show the local date in YYYY-MM-DD. The former
`display.show_clock` and `fit_clock` settings are ignored when loading
older configurations and layouts.
For a sensor widget, the optional `channel` field selects `duty`, `freq`,
`watts`, or `rpm` from the same device as its `source`. This works with
`cpu`, `gpu`, `liquid`, and device-specific sensor IDs. Use the
`liquid-pump-rpm` source for the liquid cooler's pump speed. It prefers
a pump channel and falls back to the first available liquid-cooler speed.
An exported file contains a single item with its `id` omitted.

An optional integer `rotation` from 0 to 359 turns a widget clockwise about
its center. The default is 0. Column dividers keep their orientation.

An `icon` widget uses the `icon` field with `chip`, `fan`, `droplet`, or
`power`. An `image` widget uses an optional `image` field containing the
32-character lowercase hexadecimal ID returned by the widget image import.
Its optional `opacity` ranges from 0 (invisible) to 1 (default).
Files are stored as `widget-image-<id>` in the plugin directory. Multiple
layouts may reference the same image. Removing a widget leaves the file
available to those layouts.

A `chart` widget uses the same `source`, optional `channel`, `min`, and
`max` fields as a bar or ring. Its line color follows its latest reading.
The optional `line_width` sets the stroke width from 0.5 to 12 pixels and
defaults to 2.

Set a screen's `arrangement` to `columns` to place its widgets automatically.
Set each widget's `column` to `0` for left or `1` for right. A frame with
`column: -1` separates the two occupied columns. In this arrangement, `h`
sets the preferred height in thousandths of a column. Set `grow: true` to
share the remaining height. Layouts with free positioning use `x`, `y`, `w`,
and `h` for their widget coordinates.
Set `arrangement` to `square` to place those coordinates inside a centered
square whose side matches the shorter LCD dimension.

Set a frame widget's `fill_opacity` to a number greater than 0 and up to 1
to fill it with its color. Omit the field or use 0 for an outline. Column
dividers keep their own appearance.

A layout with several screens uses `version: 2` and a `screens` array of one
to five objects. Each screen has its own `elements` array with up to 24
widgets and its own `duration` from 1 to 60 seconds. It defaults to 6 seconds.
An existing `switch_interval` supplies the duration for any screen without
its own value. Single-screen layouts with the default duration can use
version 1 and the top-level `elements` array shown above.

Sensor value, bar, ring, and chart widgets accept an optional `thresholds` array
with up to three entries in ascending order. Each entry contains a numeric
`value` in the source's units and a hex `color`. At or above a threshold,
the highest reached entry sets the widget color. The widget's base `color`
applies below the first threshold.

```json
{
  "thresholds": [
    {"value": 65, "color": "#ffcc00"},
    {"value": 80, "color": "#ff3333"}
  ]
}
```

Ring widgets accept these optional fields:

| Key | Default | Range and meaning |
|-----|---------|-------------------|
| `ring_thickness` | `0` | Thickness at 240 px, from 0 to 120. Use 0 for automatic sizing. |
| `opacity` | `1` | Opacity of the ring and its track, from 0 (hidden) to 1. |
| `ring_start` | `0` | Start angle clockwise from the top, from 0° to 359°. |
| `ring_sweep` | `360` | Total arc length, from 1° to 360°. |
| `segments` | `1` | Segment count, from 1 to 24. Use 1 for a continuous ring. |

---

## Layout

```json
"layout": {
    "bar_height": 24,
    "bar_width": 98,
    "bar_gap": 12,
    "bar_border": 1.0,
    "ring_width": 0,
    "ring_opacity": 1.0,
    "bar_border_enabled": null,
    "label_margin_left": 1,
    "label_margin_bar": 1,
    "bar_height_1": 0,
    "bar_height_2": 0,
    "bar_height_3": 0
}
```

| Key | Default | Description |
|-----|---------|-------------|
| `bar_height` | `20` | Bar height (px) |
| `bar_width` | `98` | Bar width (% of display width) |
| `bar_gap` | `10` | Gap between bars (px) |
| `bar_border` | `0.6` | Border thickness (px) |
| `ring_width` | `0` | Ring thickness in scaled logical units; `0` selects automatic sizing |
| `ring_opacity` | `1.0` | Opacity of the complete ring (`0.0`–`1.0`) |
| `bar_border_enabled` | `null` | Mode default (off in Dual, on in Circle (Bars)). Set `1` or `0` to override. |
| `label_margin_left` | `1` | Left label margin multiplier |
| `label_margin_bar` | `1` | Label-to-bar margin multiplier |
| `bar_height_1/2/3` | `0` | Per-slot height override. `0` = use `bar_height` |
| `tty_row_spacing` | `0` | TTY row spacing adjustment, from −20 to 20 px at 240 × 240 |
| `element_tuning` | `{}` | Per-element overrides for TTY and Circle (Rings) |

The keys in `element_tuning` match the `tuning_key` entries in `presets.json`.
Use `x` and `y` for offsets from −120 to 120 px. Text supports `size` from
1 to 120 px and `font` for the font family. Rings use `width` for diameter and
`thickness` for stroke width. TTY bars and the prompt tile use `width` and
`height`. Widths range from 1 to 240 px, and heights and ring strokes from
1 to 120 px.

Rings, TTY bars, and the prompt tile support `border` from 0 to 10 px and use
the color in `colors.bar_border`. Sizes and offsets scale from a 240 × 240 LCD.
A Circle (Rings) element can set `color` to an RGB object such as
`{"r": 64, "g": 180, "b": 255}`. This overrides its preset or sensor threshold
color. Each ring on each screen has its own override.
For segmented rings and bars, `segments` ranges from 1 to 80 and `gap` is a
percentage from 0 to 90. Omitting a property uses the built-in default.

TTY values and bars accept a `source` such as `gpu-load`, `liquid-pump-rpm`,
`ram-used`, or a CoolerControl `uid:name`. Use `none` to turn a slot off.
Omit `source` to use the original reading. A bar using its original binding
is hidden when the row's value is off. Percentage bars use a 0–100 scale.
Other reassigned bars use the sensor's `max_scale`. A RAM-used bar shows
the percentage of memory in use.

---

## Colors

RGB values (0–255):

```json
"colors": {
    "bar_background":  null,
    "bar_border":      { "r": 192, "g": 192, "b": 192 },
    "font_temp":       { "r": 255, "g": 255, "b": 255 },
    "font_label":      { "r": 200, "g": 200, "b": 200 }
}
```

Omit `bar_background` or set it to `null` to use RGB(80, 80, 80) in Dual and
TTY and RGB(52, 52, 52) for the Split ring and Circle (Bars). An explicit RGB
value overrides these defaults.

---

## Font

```json
"font": {
    "face": "Roboto Black",
    "tty_face": "Roboto Black",
    "rings_face": "",
    "size_temp": 0,
    "size_labels": 0,
    "font_growth_factor": 1.33
}
```

| Key | Default | Description |
|-----|---------|-------------|
| `face` | `Roboto Black` | Font family for Dual, Split, and Circle (Bars) |
| `tty_face` | `Roboto Black` | Font family for TTY. The font picker also accepts manual entries. |
| `rings_face` | `""` | Font family for Circle (Rings). An empty value uses Roboto Black from the preset. |
| `size_temp` / `size_labels` | `0` | Font size (pt). `0` = auto-scale from resolution |
| `font_growth_factor` | `1.33` | Scaling multiplier for auto-sized fonts |

---

## Temperature Zones

Four color zones per sensor. Bars transition through colors as temperature rises.

```json
"sensors": {
    "cpu": {
        "threshold_1": 55.0,
        "threshold_2": 65.0,
        "threshold_3": 75.0,
        "max_scale": 115.0,
        "threshold_1_color": { "r": 0,   "g": 255, "b": 0 },
        "threshold_2_color": { "r": 255, "g": 140, "b": 0 },
        "threshold_3_color": { "r": 255, "g": 70,  "b": 0 },
        "threshold_4_color": { "r": 255, "g": 0,   "b": 0 },
        "offset_x": 0,
        "offset_y": 0
    }
}
```

`max_scale` = temperature at 100% bar fill. Same structure for `gpu` and `liquid`.

---

## Positioning

```json
"positioning": {
    "degree_spacing": 16,
    "label_offset_x": 0,
    "label_offset_y": 0,
    "margin_top": 0,
    "margin_bottom": 0
}
```

---

## Troubleshooting

- **Display not updating**: Check `refresh_interval`, restart CoolerControl
- **Wrong colors**: RGB values must be 0–255
- **Text clipped**: Lower `content_scale_factor`
- **Bars too wide**: Lower `bar_width`

Full default config: `/var/lib/coolercontrol/plugins/coolerdash/config.json`
