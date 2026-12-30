        // ===== FACTORY DEFAULT CONFIGURATION =====
        const FACTORY_DEFAULTS =
        <!-- @include ../config.json -->
        ;
        delete FACTORY_DEFAULTS._comment;

        const DISPLAY_MODE_SLOTS = new Map([
            ['dual', ['cpu', 'none', 'gpu']],
            ['split', ['cpu', 'gpu', 'none']],
            ['circle', ['cpu', 'gpu', 'liquid']]
        ]);
        const SENSOR_SLOT_FIELDS = ['sensor_slot_1', 'sensor_slot_2', 'sensor_slot_3'];
        const LEGACY_DISPLAY_FIELDS = [
            'split_show_load', 'split_show_watts', 'split_show_rpm', 'split_ring_by_sensor',
            'circle_show_load', 'circle_show_rpm', 'circle_show_watts', 'circle_show_frequency',
            'circle_show_bar', 'circle_show_extra_info', 'sensor_ring_enabled', 'sensor_ring_sensor',
            'show_clock'
        ];
        const displayModeDrafts = new Map();
        let draftDisplayMode;
        let legacySettings = {};

        let DEFAULT_CONFIG = null;
        let discoveredSensors = [];
        let currentSensorConfig = {};
        let barBackgroundOverride = null;

        /**
         * @brief Escape HTML special characters to prevent XSS.
         */
        function escapeHtml(str) {
            if (str === null || str === undefined) return '';
            return String(str)
                .replace(/&/g, '&amp;')
                .replace(/</g, '&lt;')
                .replace(/>/g, '&gt;')
                .replace(/"/g, '&quot;')
                .replace(/'/g, '&#39;');
        }

        function cloneConfig(config) {
            return JSON.parse(JSON.stringify(config));
        }

        // ===== BUILD CONFIG FROM FORM =====
        function buildConfig({ preview = false } = {}) {
            var form = document.getElementById('configForm');
            var formData = new FormData(form);
            var config = {
                daemon: {}, device_detection: {}, paths: {},
                display: { ...legacySettings.display }, layout: { ...legacySettings.layout }, colors: {},
                font: {}, sensors: {}, positioning: {}
            };

            for (const [name, value] of formData) {
                const [section, key, extra] = name.split('.');
                if (!Object.hasOwn(config, section) || !key || extra !== undefined ||
                    name === 'daemon.access_token') continue;
                const numeric = typeof FACTORY_DEFAULTS[section][key] !== 'string' &&
                    /^-?\d+(\.\d+)?$/.test(value.trim());
                config[section][key] = numeric ? Number(value) : value;
            }
            if (config.layout.bar_border_enabled === '') config.layout.bar_border_enabled = null;
            const dualBarStyle = document.getElementById('dual_bar_style').value;
            config.display.dual_show_bars = dualBarStyle !== 'off';
            config.display.dual_bar_style = dualBarStyle === 'round' ? 'round' : 'flat';
            config.display.split_show_ring = document.getElementById('split_show_ring').checked;
            config.display.split_color_temperature = document.getElementById('split_color_temperature').checked;

            // Global colors
            config.colors.display_background = getColorFromPicker('color_display_background');
            config.colors.bar_background = barBackgroundOverride;
            config.colors.bar_border = getColorFromPicker('color_bar_border');
            config.colors.font_temp = getColorFromPicker('color_font_temp');
            config.colors.font_label = getColorFromPicker('color_font_label');

            // Sensor configs from dynamic form sections
            const previewSensors = preview ? new Set(['cpu', 'gpu', 'liquid',
                ...SENSOR_SLOT_FIELDS.map(slot => config.display[slot]), ...layoutTuning.ttySensorSettings().keys()]) : null;
            config.sensors = collectSensorConfigsFromDOM(previewSensors);

            var merged = mergeConfigWithDefaults(config, DEFAULT_CONFIG || FACTORY_DEFAULTS);
            merged.layout.element_tuning = layoutTuning.values();
            merged.layout.tty_slots = layoutTuning.ttySlots();
            if (previewSensors) {
                for (const id of Object.keys(merged.sensors))
                    if (!previewSensors.has(id)) delete merged.sensors[id];
            } else {
                var bank = customLayouts.bank();
                if (bank.items.length) merged.custom_layouts = bank;
            }
            if (merged.display) {
                delete merged.display.split_scale_factor;
                delete merged.display.text_scale_factor;
                delete merged.display.content_zoom_factor;
            }

            return merged;
        }

        // ===== POPULATE FORM FROM CONFIG =====
        function populateForm(config) {
            // These settings have no form controls, but older daemons still read them.
            legacySettings = {
                display: Object.fromEntries(LEGACY_DISPLAY_FIELDS
                    .filter(key => Object.hasOwn(config.display, key))
                    .map(key => [key, config.display[key]])),
                layout: { ring_rounded_corners: config.layout.ring_rounded_corners }
            };
            document.querySelector('[name="daemon.access_token"]').value = '';
            if (config.display) {
                delete config.display.split_scale_factor;
                delete config.display.text_scale_factor;
                delete config.display.content_zoom_factor;
            }

            // Standard form fields (non-sensor, non-color)
            for (var section in config) {
                if (!config.hasOwnProperty(section)) continue;
                if (section === 'sensors' || section === 'colors' || section === 'custom_layouts') continue;
                var fields = config[section];
                if (typeof fields === 'object' && fields !== null) {
                    for (var field in fields) {
                        if (!fields.hasOwnProperty(field)) continue;
                        if (section === 'daemon' && field === 'access_token') continue;
                        var value = fields[field];
                        var input = document.querySelector('[name="' + section + '.' + field + '"]');
                        if (input && typeof value !== 'object') {
                            input.value = (typeof value === 'boolean') ? (value ? "1" : "0") : value;
                            if (section === 'display' && field === 'orientation') updateRangeValue('display_orientation', input.value, '°');
                            if (field === 'brightness') updateRangeValue('brightness', value);
                            if (field === 'background_overlay_opacity') updateRangeValue('background_overlay', value, '', 2);
                            if (field === 'background_image_scale_factor') updateAutoValue('background_image_scale', value, 100, '%');
                            if (section === 'font' && field === 'size_temp') updateAutoValue('font_size_temp', value, 1, ' px');
                            if (section === 'font' && field === 'size_labels') updateAutoValue('font_size_labels', value, 1, ' px');
                            if (section === 'font' && field === 'size_duty') updateAutoValue('font_size_duty', value, 1, ' px');
                            if (section === 'font' && field === 'size_watts') updateAutoValue('font_size_watts', value, 1, ' px');
                        }
                    }
                }
            }

            // Sensor slot selects: ensure custom values are available as options
            var slotDefaults = { sensor_slot_1: 'cpu', sensor_slot_2: 'gpu', sensor_slot_3: 'none' };
            for (const key of SENSOR_SLOT_FIELDS) {
                var slotValue = config.display && config.display[key];
                if (slotValue) {
                    // Ensure value is a string (fix legacy numeric corruption)
                    slotValue = String(slotValue);
                    // Reject pure numeric values (corrupt from old parseFloat bug)
                    if (/^\d+$/.test(slotValue)) {
                        slotValue = slotDefaults[key] || 'cpu';
                        config.display[key] = slotValue;
                    }
                    setSensorSlotValue(document.getElementById(key), slotValue);
                }
            }

            const showDualBars = config.display?.dual_show_bars;
            const dualBarStyle = config.display?.dual_bar_style === 'round' ? 'round' : 'flat';
            document.getElementById('dual_bar_style').value =
                showDualBars === false || showDualBars === 0 ? 'off' : dualBarStyle;
            document.getElementById('split_show_ring').checked = config.display.split_show_ring !== false;
            document.getElementById('split_color_temperature').checked = config.display.split_color_temperature === true;
            const barBorder = config.layout?.bar_border_enabled;
            document.getElementById('layout_bar_border_enabled').value =
                typeof barBorder === 'boolean' || Number.isInteger(barBorder) ? (barBorder ? '1' : '0') : '';

            // Global colors
            const barBackground = config.colors?.bar_background;
            barBackgroundOverride = ['r', 'g', 'b'].every(channel => {
                const value = barBackground?.[channel];
                return Number.isInteger(value) && value >= 0 && value <= 255;
            }) ? barBackground : null;
            if (config.colors) {
                setupColorPicker('color_display_background', 'rgb_display_background', config.colors.display_background);
                setupColorPicker('color_bar_border', 'rgb_bar_border', config.colors.bar_border);
                setupColorPicker('color_font_temp', 'rgb_font_temp', config.colors.font_temp);
                setupColorPicker('color_font_label', 'rgb_font_label', config.colors.font_label);
            }

            currentSensorConfig = config.sensors || {};
            document.getElementById('sensor-config-container').replaceChildren();

            displayModeDrafts.clear();
            draftDisplayMode = document.getElementById('display_mode').value;
            layoutTuning.load(config.layout);
            if (customLayouts.load(config.custom_layouts)) {
                selectDisplayMode();
            } else {
                toggleDisplayModeFields();
            }
            updateSelectedImagePreview('background');
            updateSelectedImagePreview('shutdown');
        }

        // ===== APPLY SETTINGS =====
        let settingsReady = false;
        let configSaveInProgress = false;

        function setConfigActionStatus(message) {
            const status = document.getElementById('config_action_status');
            status.textContent = message;
            return status;
        }

        async function finishConfigSave() {
            setConfigActionStatus('Settings saved. Restarting CoolerDash…');
            var restarted = false;
            try {
                restarted = await ccRestartPlugin();
            } catch (error) {
                console.error('Plugin restart failed:', error);
            }
            if (restarted !== true) {
                setConfigActionStatus('Settings were saved. CoolerDash could not restart to apply them.');
                return;
            }
            setConfigActionStatus('Settings saved and applied.');
            close();
        }

        async function saveConfig() {
            if (!settingsReady || configSaveInProgress) return;
            if (imageActionBusy) {
                setConfigActionStatus('Wait for the image action to finish before saving.');
                return;
            }
            const gifLimit = document.getElementById('managed_gif_fps');
            if (!gifLimit.validity.valid) {
                switchTab('tab_display');
                gifLimit.closest('details').open = true;
                gifLimit.reportValidity();
                return;
            }
            if (!validateSensorSlots()) {
                setConfigActionStatus('Use a different sensor in each active slot before saving.');
                switchTab('tab_display');
                document.getElementById('sensor_slot_warning').focus();
                return;
            }
            if (document.getElementById('display_mode').value === 'custom' && !customLayouts.canSave())
                return;

            var config = buildConfig();
            var tokenInput = document.querySelector('[name="daemon.access_token"]');
            const applyButton = document.getElementById('apply_config');
            configSaveInProgress = true;
            applyButton.setAttribute('aria-disabled', 'true');
            setConfigActionStatus('Saving settings…');
            try {
                await ccSavePluginConfig(config, tokenInput.value.trim());
                tokenInput.value = '';
                await finishConfigSave();
            } catch (error) {
                console.error("Save failed:", error);
                setConfigActionStatus('Save failed. ' + error.message + '.');
            } finally {
                configSaveInProgress = false;
                applyButton.removeAttribute('aria-disabled');
            }
        }



        function openRestoreDefaults() {
            if (!settingsReady || configSaveInProgress) return;
            if (imageActionBusy) {
                setConfigActionStatus('Wait for the image action to finish before loading defaults.').focus();
                return;
            }
            document.getElementById('restore_defaults_dialog').showModal();
        }

        function restoreAndApplyDefaults() {
            const dialog = document.getElementById('restore_defaults_dialog');
            if (!settingsReady || !dialog.open || configSaveInProgress || imageActionBusy) return;

            const defaults = cloneConfig(DEFAULT_CONFIG || FACTORY_DEFAULTS);
            defaults.custom_layouts = { active_id: '', items: customLayouts.bank().items };
            populateForm(defaults);
            dialog.close();
            switchTab('tab_display', true);
            return saveConfig();
        }

        // ===== LEGACY CONFIG MIGRATION =====
        function mergeConfigWithDefaults(config, defaultConfig) {
            var defaults = defaultConfig || FACTORY_DEFAULTS;
            var sensors = config.sensors || {};

            // Detect legacy format: top-level cpu/gpu/liquid sections
            if (!config.sensors && (config.cpu || config.gpu || config.liquid)) {
                if (config.cpu) sensors.cpu = config.cpu;
                if (config.gpu) sensors.gpu = config.gpu;
                if (config.liquid) sensors.liquid = config.liquid;

                // Migrate per-sensor positioning offsets
                if (config.positioning) {
                    if (sensors.cpu) {
                        sensors.cpu.offset_x = config.positioning.temp_offset_x_cpu || 0;
                        sensors.cpu.offset_y = config.positioning.temp_offset_y_cpu || 0;
                    }
                    if (sensors.gpu) {
                        sensors.gpu.offset_x = config.positioning.temp_offset_x_gpu || 0;
                        sensors.gpu.offset_y = config.positioning.temp_offset_y_gpu || 0;
                    }
                    if (sensors.liquid) {
                        sensors.liquid.offset_x = config.positioning.temp_offset_x_liquid || 0;
                        sensors.liquid.offset_y = config.positioning.temp_offset_y_liquid || 0;
                    }
                }
            }

            // Build merged config
            var merged = {
                daemon: Object.assign({}, defaults.daemon || {}, config.daemon || {}),
                device_detection: Object.assign({}, defaults.device_detection || {}, config.device_detection || {}),
                paths: Object.assign({}, defaults.paths || {}, config.paths || {}),
                display: Object.assign({}, defaults.display || {}, config.display || {}),
                layout: Object.assign({}, defaults.layout || {}, config.layout || {}),
                colors: Object.assign({}, defaults.colors || {}, config.colors || {}),
                font: Object.assign({}, defaults.font || {}, config.font || {}),
                sensors: Object.assign(Object.create(null), defaults.sensors || {}),
                positioning: Object.assign({}, defaults.positioning || {}, config.positioning || {})
            };
            if (config.custom_layouts) merged.custom_layouts = config.custom_layouts;
            if (merged.display.mode === 'activity-rings') merged.display.mode = 'circle-rings';

            // Deep merge sensor configs (skip corrupt numeric keys)
            for (var [id, settings] of Object.entries(sensors)) {
                if (!settings || typeof settings !== 'object' || Array.isArray(settings)) continue;
                // Remove corrupt numeric sensor IDs from old parseFloat bug
                if (/^\d+$/.test(id)) continue;
                var sensorDefaults = merged.sensors[id] || getDefaultSensorConfig(id);
                merged.sensors[id] = Object.assign({}, sensorDefaults, settings);
                // Deep merge color objects
                var colorKeys = ['threshold_1_color', 'threshold_2_color', 'threshold_3_color', 'threshold_4_color'];
                for (var c = 0; c < colorKeys.length; c++) {
                    if (settings[colorKeys[c]]) {
                        merged.sensors[id][colorKeys[c]] = Object.assign({}, sensorDefaults[colorKeys[c]] || {}, settings[colorKeys[c]]);
                    }
                }
            }

            if (merged.display.circle_layout !== 'centered') {
                merged.display.circle_layout = 'classic';
            }
            if (!['large', 'small', 'off'].includes(merged.display.tty_icon)) {
                merged.display.tty_icon = 'large';
            }

            var displayInput = config.display || {};
            merged.display.dual_show_bars = merged.display.dual_show_bars !== false && merged.display.dual_show_bars !== 0;
            if (!Object.hasOwn(displayInput, 'split_ring_by_sensor')) {
                merged.display.split_ring_by_sensor = merged.display.mode === 'split' &&
                    !merged.display.sensor_ring_enabled;
            }
            if (Object.hasOwn(displayInput, 'circle_show_extra_info')) {
                for (const key of ['circle_show_rpm', 'circle_show_watts', 'circle_show_frequency']) {
                    if (!Object.hasOwn(displayInput, key)) merged.display[key] = displayInput.circle_show_extra_info;
                }
            }

            const isSplit = merged.display.mode === 'split';
            var modeSlots = DISPLAY_MODE_SLOTS.get(merged.display.mode);
            (modeSlots || DISPLAY_MODE_SLOTS.get('dual')).forEach(function (fallback, index) {
                var key = 'sensor_slot_' + (index + 1);
                var value = modeSlots ? displayInput[key] : merged.display[key];
                const inactive = modeSlots && fallback === 'none' && !isSplit;
                if (inactive || !value || /^\d+$/.test(value)) {
                    merged.display[key] = fallback;
                } else {
                    merged.display[key] = String(value);
                }
            });
            if (isSplit && merged.display.sensor_slot_3 !== 'none') {
                // Older Split layouts rendered the first two active slots, including slot 3.
                const active = SENSOR_SLOT_FIELDS.map(key => merged.display[key]).filter(slot => slot !== 'none');
                merged.display.sensor_slot_1 = active[0];
                merged.display.sensor_slot_2 = active[1] || 'none';
                merged.display.sensor_slot_3 = 'none';
            }

            // Clean up legacy positioning keys
            delete merged.positioning.temp_offset_x_cpu;
            delete merged.positioning.temp_offset_x_gpu;
            delete merged.positioning.temp_offset_y_cpu;
            delete merged.positioning.temp_offset_y_gpu;
            delete merged.positioning.temp_offset_x_liquid;
            delete merged.positioning.temp_offset_y_liquid;

            // Remove legacy top-level sensor sections
            delete merged.cpu;
            delete merged.gpu;
            delete merged.liquid;

            return merged;
        }

        async function loadDefaultConfig() {
            const fallbackDefaults = cloneConfig(FACTORY_DEFAULTS);
            if (isInCoolerControl) return fallbackDefaults;

            try {
                var response = await fetch('../config.json', { cache: 'no-store' });
                if (!response.ok) {
                    throw new Error('HTTP ' + response.status);
                }

                var parsedConfig = JSON.parse(await response.text());
                const defaults = mergeConfigWithDefaults(parsedConfig, fallbackDefaults);
                delete defaults.daemon.access_token;
                return defaults;
            } catch (error) {
                console.warn('Falling back to embedded factory defaults:', error);
                return fallbackDefaults;
            }
        }
