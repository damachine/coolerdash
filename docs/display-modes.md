# Display Modes

CoolerDash offers **Dual** (default), **Split**, **Circle (Bars)**,
**TTY (Terminal)**, **Circle (Rings)**, and **Custom Layout**.

Choose a mode in the plugin or set `display.mode` in `config.json`. The CLI
supports `--split`, `--dual`, `--circle`, `--terminal`, and `--circle-rings`.

Built-in modes use a fixed set of display elements. Choose **Edit as Custom
Layout** to add or remove widgets in an editable copy.

Slot selectors show the current assignment. Dual, Split, Circle (Bars), and
TTY use the selected sensor's name or its configured custom label on the LCD.

Open **Sensor settings** on the **Display** tab to tune the sensors used by the
current mode. Built-in layouts show the assigned sensors, and Circle (Rings)
shows its three temperature sources. TTY offers reading labels and scale for
assigned bar sources. Custom Layout has per-widget settings in its editor.

## TTY (Terminal)

Choose **Display → TTY (Terminal)** for a monospace dashboard that fits
the detected LCD. The five slots below **TTY Icon** start with CPU, GPU, LIQ,
PWR, and RAM. CPU and GPU show temperatures and load bars. LIQ shows liquid
temperature, PWR shows processor power, and RAM shows host memory used in GiB
with the suffix `G`.
Select a row in any slot to move it. Selecting a row that is
already assigned swaps the two slots. **Off** hides the entire row, including
its load bar. The remaining readings and bars can grow to fill the available
space. Labels stay compact, and readings align at their first digit. Liquid
temperature uses the same size for the whole reading, including its decimal.
The load bars use RGB(80, 80, 80) as their default background.

Under **TTY Sensor Sources**, each value and load bar can use a standard
reading, a discovered CoolerControl sensor, or **Off**. Turning a value off
here hides its label and default bar. A bar with its own assigned sensor can
stay visible. Source assignments and styling follow the row when it moves.

The power row sums the available CPU and GPU readings. When only one is
available, the row identifies that processor. Missing readings show a dash,
and unavailable load bars show an empty track. The mode uses the standard
CoolerControl sensors and uses the configured LCD background color, image or GIF.
**TTY Icon** offers a large prompt tile or a small, left-aligned prompt.
**Off** hides the prompt. The heading stays visible while bars are shown.
Under **Layout tuning → Elements**, adjust the automatic row spacing and
select a prompt, label, reading, or load bar to move and style it. Load bars
have controls for width, thickness, border, segments, and segment gap.
The large prompt tile has its own size and border controls.
A Custom copy made with **Large** includes the prompt tile as a separate
frame widget. You can move or resize it and edit its color and **Fill Opacity**.

## Circle (Rings)

Choose **Display → Circle (Rings)** to cycle through liquid, CPU, and GPU screens.
The outer ring shows temperature on a 0–100 °C scale and uses the sensor's
threshold colors. The inner ring keeps its fixed color and shows pump duty on
the liquid screen and load on the CPU and GPU screens. The temperature digits
are centered under the sensor label. The degree symbol sits to their right
and uses the same size relative to the digits as in Dual. A missing
temperature shows a dash.
Each ring is empty when its reading is unavailable. Set **Switch Interval** to
control how long each screen stays visible. The LIQ, CPU, and GPU labels use
**Label Text** under **Layout tuning → Colors and fonts**.

Use **Layout tuning → Elements** to choose a sensor screen and update its
Cairo preview. Set each ring's color, position, diameter, thickness, border,
segments, and segment gap. **Use default color** restores the outer ring's
sensor thresholds or the inner ring's preset color. The color swatch shows
the default color used for the sample when there is no override. The
diameters control the spacing between the rings. The label and reading have
separate position, font face, and font size controls with their preset sizes
shown. **Reset element** restores all defaults for the selected element.
Changes are saved with **Apply to LCD**.

The mode uses the configured LCD background. Select **Edit as Custom Layout**
to start with an editable copy of all three screens, the current background and
label colors, switch interval, and temperature thresholds. Both the mode and its
copy place widgets inside a centered square. Save to activate your copy. The
previous `activity-rings` configuration value and `--activity-rings` CLI flag
still work.

## Custom Layout

Open **Display → Custom Layout** in the CoolerControl plugin. Start with an
editable copy of **Dual**, **Split**, **Circle (Bars)**, **TTY (Terminal)**, or
**Circle (Rings)**, or create a blank layout with **New layout**. The five editable
templates are defined in `presets.json`.

The **Circle (Bars)** template creates one screen per active sensor slot in
slot order. It copies the switch interval, sensor labels, and temperature
bar thresholds and colors. Load, frequency, power, and fan or pump speed
become separate value widgets. The copy uses the text alignment from **Classic**
or **Centered**. An empty slot is skipped. With no active slots, the copy
contains one blank screen.

Use **Add Screen** to create up to five screens in a layout. Select a numbered
preview to edit that screen's widgets. Under **Replace Screen**, pick a
template or another screen and click **Replace Screen**. A template replaces
the widgets. A screen copy includes the widgets and duration. Replacing or
removing a screen or deleting a layout edits the draft. **Apply to LCD**
saves these changes.

The LCD cycles through the screens in order. Set **Screen Duration** for
each screen from 1 to 60 seconds. New screens start at 6 seconds. The layout
background applies to all its screens.

Add a **Clock** widget to any screen to show the local time in HH:MM.
Move and style it like a text widget. To add a clock to a built-in design,
choose **Edit as Custom Layout** and add the widget to the copy.

**Date** shows the local date in YYYY-MM-DD. **Icon** offers a chip, fan,
droplet, or power symbol. Use **Choose Image** on an **Image** widget to
import a local file up to 16 MiB. The image fits inside the widget and keeps
its aspect ratio. In the widget properties, set **Opacity** from 0% (hidden)
to 100% (default). An animated file uses its first frame as a widget.

**Sensor Chart** plots up to 60 recent samples for its assigned reading.
Set its range and **Line Thickness (px)** under **Advanced settings**.
The daemon samples at most once a second using its existing display updates,
including for screens outside the current rotation slot. Missing samples
leave gaps.
The history starts fresh when CoolerDash starts or reloads its display.

Under **Arrangement**, choose **Automatic Columns** to let the LCD place
widgets in two columns. Move a widget by changing its column or using
**Move Up** and **Move Down**. Set its preferred height or let it fill the
remaining space. An empty column releases its space to the other one.
Choose **Free** to place widgets across the LCD or **Centered Square** to place
them inside a square centered on the LCD. Circle (Rings) copies use **Centered
Square** by default.

Click a widget to add it in the center, or drag it from the palette onto the
display. Drag a widget to move it. In Free and Centered Square layouts,
drag any edge or corner handle to resize it.
The preview shows the selected widget's X, Y, width and height in layout
units and updates them while you drag. **Snap to edges and centers** aligns
the widget with the layout area or nearby widgets. A guide shows the snap
position. Turn snapping off for free dragging.
Drag its round handle to rotate it in a Free or Centered Square layout.
Use **Rotation (°)** in the inspector to enter an exact angle in any
arrangement. The divider between automatic columns keeps its orientation.
You can also edit its coordinates and size in the inspector or use the arrow
keys once the widget has focus. Hold Shift to move in larger steps or Alt to
resize. In Automatic Columns, Up and Down reorder widgets within a column.
With a widget or its layer entry focused, press **Ctrl/Cmd + C** to copy it,
**Ctrl/Cmd + D** to duplicate it, or **Delete** to remove it. Focus a preview
or the layer list and press **Ctrl/Cmd + V** to paste the widget into the
current screen.

Use **Sensor** in the inspector to choose the reading for each value, bar,
or ring. An existing device-relative reading stays selected until you choose
a sensor. A missing reading displays a dash or an empty gauge. A ring turns
the sensor's range into a full circle or an arc. Set its **Thickness** and
**Opacity** in the widget properties. Use **Advanced settings** for the start
angle, arc length, and segments. The Cairo previews use sample readings.
The editor fits the upright preview to the available space. The
**Display** tab previews the configured LCD rotation.

Use **Text Alignment** to place a text, value, or clock widget's content at
the left, center, or right of its box. New text widgets fit their box by
default. Set **Font size** to 0 for automatic sizing or enter a size at
240 × 240. Resizing a widget scales an explicit size with the box.
**Font Weight** offers **Normal** or
**Bold**. Circle (Rings) copies start with **Bold**.

For bars and rings, **Color Thresholds** appears next to **Base Color**.
Set up to three values and colors. The highest value reached sets the widget
color, and the base color applies below the first threshold.
**Use Sensor Defaults** restores the temperature palette. It starts green,
then switches to orange, red-orange, and red at 55, 65, and 75 °C for CPU and
GPU, or 30, 35, and 40 °C for liquid. New temperature bars and rings start
with these defaults. Values and charts use **Color Thresholds** under
**Advanced settings**. Thresholds use the selected reading's units.

Select a layout in the **Layout Bank** and enter its **Layout name**. Choose a
name distinct from the built-in templates. **Display Mode** shows the selected
name next to **Custom Layout**. Click **Apply to LCD** to save the layout and
activate it. **Export JSON** shows the selected layout with its colors
and widgets. In CoolerControl, copy the JSON into a `.json` file to share it.
Imported layouts appear as new entries. Built-in temperature, processor load,
power, and RAM sources keep their bindings. Assign any device-specific sources
again after import. An image widget references a local file. When sharing
the JSON with another installation, share the image separately and select
it in the imported widget. Background images and GIFs come from the local
background setting. Resetting plugin settings keeps saved layouts and selects Dual.

## Display Elements

- **Dual** shows bars for the two readings when **Slot 2 · Center Bar** is on.
- **Split** shows load, power, and a sensor ring enabled by default. Each half
  of the ring uses the threshold colors of one of the visible sensors. Under
  **Display → Layout tuning → Sensor Ring**, show or hide it and set its
  thickness and opacity. Temperature text is white by default. Under
  **Colors and fonts → Temperature Text**, enable **Use sensor threshold colors**
  to color the temperature text independently of the ring.
- **Circle (Bars)** shows the temperature bar and the available load, power,
  frequency, and fan or pump speed for the current sensor.

The preview uses the same Cairo renderer as the LCD and supplies example
readings. A status message appears while the preview loads or if it fails.

## Files

```
src/mods/
├── background.c/h    # Image loading, backgrounds and native GIF playback
├── bar.c/h           # Temperature and segmented bars
├── circle.c/h        # Circle (Bars) screen selection
├── circle_render.c/h # Circle's sensor layout and widget styles
├── circle_text.c/h   # Circle's reading formats and text sizing
├── custom.c/h        # Custom mode
├── display.c/h       # Mode dispatch, preview samples and LCD upload
├── dual.c/h          # Dual mode
├── elements.c/h      # Widget model and layout JSON validation
├── layout.c/h        # Display geometry, widget placement and screen timing
├── readings.c/h      # Sensor and system readings for widgets
├── render.c/h        # Cairo widgets and frame output
├── ring.c/h          # Widget rings and sensor rings at the display edge
├── rings.c/h         # Circle (Rings) mode
├── split.c/h         # Split mode
├── stream.c/h        # GIF frame streaming through CoolerControl
├── text.c/h          # Label and sensor value typography
└── tty.c/h           # TTY mode dashboard
```

The dispatcher uses the same renderer for an LCD frame and its PNG preview.
The TTY renderer takes its rows, sensor bindings, and bars from the same
`presets.json` entry the editor copies.

---

## Dual Mode

Dual stacks two sensor rows vertically. Slots 1 and 3 supply the upper and
lower readings and their respective bars. Each bar uses the scale and
thresholds of the sensor assigned to its row. **Slot 2 · Center Bar** offers
**Off**, **On (Round)**, and **On (Flat)**. The default is **On (Flat)**.
With the bars off, the readings can grow into the freed space. Compact labels
stay on the left, and readings stay right-aligned.
The default bar background is RGB(80, 80, 80), and **Show Border** defaults to **Off**.

Select **Edit as Custom Layout** to copy the rows from `presets.json` with
their configured sensors, labels, font, and text colors. The copy uses
editable widget positions. Each bar takes the sensor's scale, base color,
and threshold colors. You can edit them in the Custom Layout inspector.

```
┌────────────────────────────┐
│          CPU 45°           │
│   [██████████          ]   │
│   [████████████        ]   │
│          GPU 52°           │
└────────────────────────────┘
```

### ScalingParams

```c
typedef struct {
    double scale_x, scale_y, scale_uniform;
    double corner_radius;
    double circle_center_x, circle_center_y;
    double circle_radius;
    int safe_bar_width;
    double safe_content_margin;
    int is_circular;
    DisplayShape shape;
    const char *profile_name;
} ScalingParams;
```

Base resolution: 240×240. Scales dynamically.
Circular displays use a position-dependent chord calculated from each rendered
region's Y position and height.

### Rendering Flow

1. `draw_dual_image()` — entry point
2. `get_cached_lcd_device_data()` — device info
3. `get_temperature_monitor_data()` — sensor data
4. Cairo: create surface → draw background → draw bars + labels → write PNG
5. `send_image_to_lcd()` — upload

---

## Split Mode

Split shows two sensor columns with a vertical divider. The renderer fits
the columns to the LCD. The preset defines their default labels, font-size
ratios, and secondary readings.

Select **Edit as Custom Layout** to copy the active sensors, labels, font,
and the load and power rows. The temperature values copy their
sensors' threshold colors. The copy starts with **Automatic
Columns** and uses the same spacing as Split. Remove a reading to give the
remaining widgets more space.

<a id="circle-mode"></a>

## Circle (Bars)

Alternates between sensor slots, one at a time. Optimized for circular high-res displays.

```
┌────────────────┐
│      45°       │
│    ┌──────┐    │
│    │██████│    │
│    └──────┘    │
│      CPU       │
└────────────────┘
```

### Sensor Slots

Configured in `config.json`:
```json
"sensor_slot_1": "cpu",
"sensor_slot_2": "liquid",
"sensor_slot_3": "gpu"
```

Cycles through slots at `circle_switch_interval` (default: 8s, range: 1–60s).

### Circle Layout

Selecting Circle (Bars) in the plugin UI reveals **Circle Layout**.

- **Mode 1 — Classic** (`"circle_layout": "classic"`): the existing layout,
  including CPU/GPU load beside the temperature when available.
- **Mode 2 — Centered** (`"circle_layout": "centered"`): temperature and degree
  symbol centered together above the bar, with centered label and extra info
  below. Available load appears beside the temperature.

Set `circle_layout` inside the `display` object. Missing or unsupported values
use Classic, so existing configurations keep their layout. Both layouts share
sensor slots, switch interval, and threshold colors.

Extra lines depend on the available sensor channels. The UI preview uses fixed
example values and switches with the selected layout.

### State

```c
static int current_slot = 0;      // 0→1→2→0
static time_t last_switch_time = 0;
```

### Centering

In Mode 2, temperature + degree symbol are measured and centered as a unit
within the safe display region. Conceptually:
```c
const double total_width = temp_ext.width + 5 + degree_ext.width;
double temp_x = (display_width - total_width) / 2.0;
```

### Rendering Flow

1. `draw_circle_image()` — entry point
2. `get_cached_lcd_device_data()` — device info
3. `get_temperature_monitor_data()` — sensor data
4. `update_sensor_mode()` — check switch interval
5. Cairo: create surface → draw single sensor → write PNG
6. `send_image_to_lcd()` — upload

---

## Adding a New Mode

1. Create `src/mods/newmode.c/h`
2. Implement `draw_newmode_image(const struct Config *config)`
3. Add dispatch in `display.c`
4. Add validation in `config.c` (`load_display_from_json`)
5. Add to Makefile `SRC_MODULES`
6. Add CLI flag in `main.c` (`parse_arguments`)
7. Update docs and `config.json`
