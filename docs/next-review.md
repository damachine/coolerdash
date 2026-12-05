# Maintainer review of `next`

The review uses `64b5204` as its baseline. The branch combines a C daemon, a CoolerControl plugin page, and Linux packaging. The daemon owns the LCD session. The page handles settings and layout editing. The package installs both through the existing CoolerControl plugin directory.

## Inventory

| Area | Baseline | Ownership after the review |
|------|----------|----------------------------|
| Daemon and CLI | Startup, reload, shutdown, job scheduling, instance lock, and CLI parsing | Keep the existing entry points. The daemon now owns the update worker and its lifetime. |
| Configuration | `device/config.c`, 1,647 lines | Separate display loading, style, sensor settings, and file storage. Preview requests use the same display parser with a JSON buffer. |
| CoolerControl client | `cc_conf.c`, 1,071 lines. `cc_main.c`, 667. `cc_sensor.c`, 674. | Separate device requests, selection, cache, shared HTTP I/O, and sensor slot resolution. Keep the existing timeouts, endpoint paths, and recovery rules. |
| Renderers and USB | 21 C files under `src/mods`, with shared drawing primitives and built-in presets | Keep the mode renderers. Remove the inactive single-sensor ring and its callbacks. Reuse the checked image loader and keep the supported local path behavior. |
| Hardware report | `hwreport.c`, 2,558 lines | The entry point combines data from the CoolerControl, system, redaction, output, and LCD test modules. The LCD test stays together because it owns the snapshot, temporary image, and restore. |
| Plugin UI | One 5,722-line HTML file | Source files group panels, styles, settings, discovery, images, and layout editing. The installed artifact is still `ui/index.html`. |
| Build and packaging | Make, two Arch recipes, DEB, RPM, and three GitHub Actions workflows | Package recipes use the Make install layout. Compiler-generated dependencies handle changed headers. Release and installation workflows keep their existing entry points. |
| Contracts and data | Manifest, factory configuration, presets, API snapshot, guides, and image assets | Keep the manifest ID, defaults, presets, plugin paths, saved keys, media assets, and CLI modes. The UI build reads factory values from the shipped configuration. |

Cairo draws frames. Fontconfig resolves system fonts. GdkPixbuf loads image formats. Jansson parses and writes JSON. libcurl calls CoolerControl and the release API. libusb and HIDAPI support different LCD transports. Each is used by a production path.

## Findings and implementation order

| Priority | Finding at the baseline | Change and evidence |
|----------|-------------------------|---------------------|
| P1 | The UI turned an initial configuration timeout into factory defaults. A later Apply could overwrite saved settings. | Keep Apply and Restore disabled until a valid configuration loads. Test missing and invalid replies, an empty object, and successful saves. [Settings UI](../etc/coolercontrol/plugins/coolerdash/ui/scripts/init.js) |
| P1 | The built-in Circle renderer passed a stack layout to a parser that left some fields uninitialized. Clock and frame elements could be interpreted as sensor users. | Initialize parser output before filling it. Compare renderer output and test repeated parsing into the same storage. [Layout parser](../src/mods/elements.c) |
| P1 | SIGHUP read and cleared a shared flag in separate operations. A reload request could disappear between them. | Use an atomic exchange and preserve `errno` in the signal handler. [Daemon process](../src/daemon_process.c) |
| P1 | A large saved sensor map could place selected entries after the 32-entry runtime limit. The UI also sent the full map with each built-in preview. | Reserve space for selected and legacy sensors. Log the limit and send only relevant entries in previews. Keep the complete saved map. [Sensor configuration](../src/device/config_sensors.c) |
| P2 | Preview parsing wrote a temporary JSON file for every request. A file-oriented load could also reach credential handling. | Parse display settings in memory. Compare 36 full preview responses and 12 invalid requests. [Plugin API](../src/srv/plugin_api.c) |
| P2 | Device Refresh used the SDK cache. Older requests could finish after newer discovery requests. A network failure could look like an empty successful result. | Force a fresh device list for Refresh, keep address and token together, discard stale results, and surface request failures. [Sensor discovery](../etc/coolercontrol/plugins/coolerdash/ui/scripts/sensor-discovery.js) |
| P2 | Numeric paths became numbers in saved JSON. CoolerControl rejected preview queries for some valid filenames. | Use the factory field type when reading the form. Encode the query for the CoolerControl proxy. [Image UI](../etc/coolercontrol/plugins/coolerdash/ui/scripts/images.js) |
| P2 | The live background loader skipped limits used for previews and imports. Circle switching and USB polling used the wall clock. An expired screen deadline could override render pacing. | Share image checks and preserve configured symlinks. Use monotonic time and leave expired screen deadlines out of the wait calculation. [Background](../src/mods/background.c), [Daemon loop](../src/main.c) |
| P2 | Device dimensions narrowed before use. HTTP responses could grow without a practical limit, and failed curl header allocations could lose the previous list. | Make sure both dimensions fit the configuration type. Use a wide candidate score. Bound client responses to 16 MiB and keep header ownership on failure. [Discovery](../src/srv/cc_discovery.c), [HTTP client](../src/srv/cc_http.c) |
| P2 | A detached update worker could finish after a restart. Hardware report command timeouts counted polls as elapsed time. | The daemon reaps or stops its update worker. The report uses a monotonic five-second deadline and makes sure that capture and redaction succeed. [Update worker](../src/srv/update.c), [Report I/O](../src/device/hwreport_io.c) |
| P2 | Image import mapped storage failures to input errors. The LCD report test reused old signal-handler state if installing a handler failed. | Keep HTTP 500 for an internal storage failure. Stop the LCD test setup if its interruption handlers cannot be installed. [Plugin API](../src/srv/plugin_api.c), [LCD report test](../src/device/hwreport_lcd.c) |
| P3 | A permanently disabled ring path ran through several modes. Header edits rebuilt every object, and each package recipe listed the installed plugin files separately. | Remove inactive code. Keep the legacy serialized keys. Use compiler dependencies and share the staged install layout. [Rendering](../src/mods/render.c), [Makefile](../Makefile) |

## Verification

- GCC and Clang built with `-Wall -Wextra -Werror`. The built CLI returned its help text.
- The CoolerControl mock suite passed twelve cases on the baseline and after refactoring. The final AddressSanitizer and UndefinedBehaviorSanitizer run passed with leak detection disabled.
- The render comparison used six modes, four sizes, four rotations, and three slot selections. All 288 PNGs matched when both builds used the same inputs and mode selection path.
- Configuration fixtures covered 32 loads and the retained settings. The selected-sensor case also passed with more than 32 entries.
- Fourteen Node UI cases passed, along with a full script boot and ten built-in template comparisons. These cases used a mock document and host.
- Hardware report comparisons covered the JSON and Markdown, redaction, and a simulated LCD restore. Separate checks passed for the five-second command timeout and stopping an update worker during a request.
- Both Arch recipes produced the expected staged paths, versions, symlinks, and modes. The Make install, reinstall, and uninstall cycle preserved configuration and credentials in a temporary destination.

## Remaining work

| Priority | Remaining issue | Next bounded change |
|----------|-----------------|---------------------|
| P1 | Token activation updates two files. A failure after credentials are written can leave the old live session and the new stored token. The lease protects the file that is open for writing. A writer that replaces the path has a separate race. | Settle the writer contract with CoolerControl. Cover writes and replacement, failure between both publications, and restart before changing the credential format. [Credential storage](../src/device/config_storage.c) |
| P2 | Active native GIF playback stops ordinary device requests. A failed native upload falls back to a still image until reset. | Add a recovery fixture for a disconnected LCD and transient upload errors. Measure any extra polling before choosing a recovery interval. [Native GIF](../src/mods/background.c) |
| P2 | Missing readings can appear as zero in the built-in modes. Split can show a temperature unit for a saved non-temperature slot. Pump RPM can come from a different cooler than the selected liquid sensor. | Define missing-value and unit behavior in fixtures. Cover two coolers before changing the pump selection. [Readings](../src/mods/readings.c), [Split](../src/mods/split.c), [Slot resolution](../src/srv/cc_sensor_slots.c) |
| P2 | The preview timeout limits the caller wait. The CoolerControl SDK can keep an outstanding listener when it sends no reply. | Verify cancellation with the host SDK. Test iframe reload and overlapping requests before replacing the adapter. [SDK adapter](../etc/coolercontrol/plugins/coolerdash/ui/scripts/coolercontrol.js) |
| P3 | Cairo still writes a temporary PNG for the plugin preview. The HTTP server reserves a buffer sized for an import even on small requests. | Check allocation and I/O profiles. Cover framing limits and compare preview image bytes before changing either path. [Preview](../src/mods/preview.c), [Plugin HTTP](../src/srv/plugin_http.c) |
| P3 | The editor fragments still share one script scope. C and JavaScript still contain parts of the device scoring and layout rules in both languages. | Add shared fixtures for the cross-language contracts. Move only rules with stable inputs and a single owner. [UI editor](../etc/coolercontrol/plugins/coolerdash/ui/scripts/layout-editor.js), [Discovery](../src/srv/cc_discovery.c) |
| P3 | Software checks live mainly in local fixtures. The release workflow is longer than 500 lines and includes setup and verification for several distributions. | Move repeatable runtime tests into CI first. Keep package build, signing, upload, and publication as distinct jobs with their existing permissions. [Release workflow](../.github/workflows/release.yml) |

Manual installation refreshes an active service when appropriate. Staged packaging does not use this path. Check an actual package upgrade and a real CoolerControl session before publication, including USB ownership, physical LCD output, and the settings iframe.
