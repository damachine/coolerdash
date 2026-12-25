# Display Geometry Detection

CoolerDash resolves known LCD geometry from immutable device profiles in
`src/device/profile.c`. The profile controls shape, native resolution,
visible diameter and center point.

## Match Priority

1. USB VID:PID, when the device API exposes it
2. Model-name tokens plus exact native resolution
3. Legacy size fallback for unknown devices

CoolerControl's current `/devices` response does not expose USB IDs, so the
second path is normally used today. Keeping VID:PID in the same profile makes
the first path available without redesigning the renderer later.

## Included NZXT Profiles

| USB ID | Model | Resolution | Shape |
|--------|-------|------------|-------|
| `1e71:3008` | Kraken Z series | 320×320 | circular |
| `1e71:300c` | Kraken 2023 Elite | 640×640 | circular |
| `1e71:300e` | Kraken 2023 | 240×240 | rectangular |
| `1e71:3012` | Kraken Elite (2024), RGB and non-RGB | 640×640 | circular |
| `1e71:3014` | Kraken Plus (2025), RGB and non-RGB | 240×240 | rectangular |

The USB IDs and native resolutions follow liquidctl's device table. Product
generation names and panel specifications follow NZXT's published specs.

## Circular Safe Area

Circular layouts use the actual vertical position and height of each element.
For a region spanning `y_top` to `y_bottom`, the limiting distance is:

```text
d = max(abs(y_top - center_y), abs(y_bottom - center_y))
width = 2 × sqrt(radius² - d²)
```

This gives each bar the widest chord that remains inside the visible circle.
Elements near the center can use more width; elements near the top or bottom
are narrowed automatically. `content_scale_factor` remains the global inset.

## Adding a Device

Add one `DisplayProfile` entry in `src/device/profile.c` with:

- canonical VID:PID
- exact native width and height
- shape
- visible diameter and center ratios
- conservative model-name match tokens

Unknown displays retain the old `>240px = circular` fallback to avoid breaking
existing installations.

Ask the contributor to run `coolerdash --hardware-report --test-lcd`. Report
schema 3 includes the model, driver, firmware and LCD capabilities reported by
CoolerControl, plus the contributor's observations of display shape,
visible calibration circle, centering, rotation, and distortion. The test
uses the device's raw 0° orientation, independently of CoolerDash's software
rotation. Display output requires a CoolerControl driver that exposes an LCD channel.
