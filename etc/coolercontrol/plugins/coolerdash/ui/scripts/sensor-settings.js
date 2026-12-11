        // ===== DYNAMIC SENSOR CONFIG UI =====
        function renderSensorConfigs(config, preserveDraft = false) {
            var container = document.getElementById('sensor-config-container');
            if (!container) return;

            var sensors = config.sensors || {};

            // Always ensure legacy standard sensors have config entries
            var legacyDefaults = ['cpu', 'gpu', 'liquid'];
            for (var li = 0; li < legacyDefaults.length; li++) {
                if (!sensors[legacyDefaults[li]]) sensors[legacyDefaults[li]] = getDefaultSensorConfig(legacyDefaults[li]);
            }

            // Ensure all discovered CoolerControl sensors have a config entry
            for (var d = 0; d < discoveredSensors.length; d++) {
                var dsId = discoveredSensors[d].id;
                if (!sensors[dsId]) {
                    sensors[dsId] = getDefaultSensorConfig(dsId);
                }
            }

            var sensorIds = Object.keys(sensors);

            // Filter out dynamic sensors that duplicate a legacy sensor
            // e.g. if "liquid" exists, skip any "<uid>:liquid" entry
            var legacyNames = { cpu: true, gpu: true, liquid: true };
            sensorIds = sensorIds.filter(function(id) {
                if (legacyNames[id]) return true; // keep legacy entries
                var colonIdx = id.indexOf(':');
                if (colonIdx < 0) return true; // not dynamic
                var sensorName = id.substring(colonIdx + 1).toLowerCase();
                // Skip if a legacy key matches the sensor name
                if (sensorName === 'liquid' && sensors['liquid']) return false;
                if (sensorName === 'cpu' && sensors['cpu']) return false;
                if (sensorName === 'gpu' && sensors['gpu']) return false;
                return true;
            });

            // Sort: cpu/gpu/liquid always first, then alphabetically by display name
            var legacyOrder = { cpu: 0, gpu: 1, liquid: 2 };
            sensorIds.sort(function(a, b) {
                var aLegacy = legacyOrder.hasOwnProperty(a) ? legacyOrder[a] : 99;
                var bLegacy = legacyOrder.hasOwnProperty(b) ? legacyOrder[b] : 99;
                if (aLegacy !== bLegacy) return aLegacy - bLegacy;
                return getSensorDisplayName(a).localeCompare(getSensorDisplayName(b));
            });

            if (sensorIds.length === 0) {
                container.innerHTML = '<p style="color: rgb(var(--text-color-secondary)); text-align: center; padding: 20px;">No sensors found. Make sure CoolerControl is running and reachable.</p>';
                return;
            }

            const focused = preserveDraft ? document.activeElement : null;
            const existing = new Map(preserveDraft
                ? Array.from(container.querySelectorAll('.sensor-config-section'), section => [section.dataset.sensorId, section])
                : []);
            container.innerHTML = '';

            // Track group transitions: legacy sensors first, then all dynamically discovered sensors
            var addedStdHeader = false;
            var addedDynHeader = false;

            for (var si = 0; si < sensorIds.length; si++) {
                var sensorId = sensorIds[si];

                // Insert group header on first legacy sensor
                if (!addedStdHeader && legacyOrder.hasOwnProperty(sensorId)) {
                    addedStdHeader = true;
                    var stdHdr = document.createElement('div');
                    stdHdr.className = 'section-title';
                    stdHdr.style.marginTop = '0';
                    stdHdr.textContent = 'Standard Sensors';
                    container.appendChild(stdHdr);
                }
                // Insert group header on first dynamically discovered sensor
                else if (!addedDynHeader && !legacyOrder.hasOwnProperty(sensorId)) {
                    addedDynHeader = true;
                    var dynHdr = document.createElement('div');
                    dynHdr.className = 'section-title';
                    dynHdr.textContent = 'CoolerControl Sensors (' + (sensorIds.length - si) + ' discovered)';
                    container.appendChild(dynHdr);
                }

                const draft = existing.get(sensorId);
                if (draft) {
                    draft.querySelector('summary').textContent = getSensorDisplayName(sensorId);
                    container.appendChild(draft);
                    continue;
                }

                var sc = sensors[sensorId];
                var safeName = sensorElementKey(sensorId);
                var displayName = escapeHtml(getSensorDisplayName(sensorId));
                var defs = getDefaultSensorConfig(sensorId);
                var eSensorId = escapeHtml(sensorId);
                var eLabel = escapeHtml(sc.label || '');

                // Sanitize all numeric values to break taint chain
                var eFontSize = Number(sc.font_size_temp) || 0;
                var eOffsetX = Number(sc.offset_x) || 0;
                var eOffsetY = Number(sc.offset_y) || 0;
                var eValueGap = Number(sc.value_to_bar_gap) || 0;
                var eLabelGap = Number(sc.label_to_bar_gap) || 0;
                var eThresh1 = Number(sc.threshold_1 !== undefined ? sc.threshold_1 : defs.threshold_1);
                var eThresh2 = Number(sc.threshold_2 !== undefined ? sc.threshold_2 : defs.threshold_2);
                var eThresh3 = Number(sc.threshold_3 !== undefined ? sc.threshold_3 : defs.threshold_3);
                var eMaxScale = Number(sc.max_scale !== undefined ? sc.max_scale : defs.max_scale);

                var section = document.createElement('div');
                section.className = 'sensor-config-section';
                section.setAttribute('data-sensor-id', sensorId);

                section.innerHTML =
                    '<details class="sensor-details">' +
                        '<summary data-help="Open the display and color settings for this sensor.">' + displayName + '</summary>' +
                        '<div class="sensor-details-content">' +

                            // Display section
                            '<div class="sub-section-title">Display</div>' +
                            '<div class="grid grid-4">' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_label" class="form-label">Label</label>' +
                                    '<span class="form-hint">Custom label (empty = auto)</span>' +
                                    '<input id="sensor_' + safeName + '_label" type="text" data-sensor="' + eSensorId + '" data-field="label" data-help="Set the name shown on the LCD. Leave it blank to use the sensor name." class="form-control sensor-field" value="' + eLabel + '" maxlength="31" placeholder="auto">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_font_size_temp" class="form-label">Font Size</label>' +
                                    '<span class="form-hint">Default: auto (0 = dynamic/global)</span>' +
                                    '<input id="sensor_' + safeName + '_font_size_temp" type="number" data-sensor="' + eSensorId + '" data-field="font_size_temp" data-help="Limit the temperature text size for this sensor. Use 0 to follow the global size." class="form-control sensor-field" value="' + eFontSize + '" min="0" max="300" step="1">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_offset_x" class="form-label">X Offset</label>' +
                                    '<span class="form-hint">Auto-layout fine-tuning only</span>' +
                                    '<input id="sensor_' + safeName + '_offset_x" type="number" data-sensor="' + eSensorId + '" data-field="offset_x" data-help="Move the display elements for this sensor left or right." class="form-control sensor-field" value="' + eOffsetX + '" step="1">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_offset_y" class="form-label">Y Offset</label>' +
                                    '<span class="form-hint">Auto-layout fine-tuning only</span>' +
                                    '<input id="sensor_' + safeName + '_offset_y" type="number" data-sensor="' + eSensorId + '" data-field="offset_y" data-help="Move the display elements for this sensor up or down." class="form-control sensor-field" value="' + eOffsetY + '" step="1">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_value_to_bar_gap" class="form-label">Value Gap</label>' +
                                    '<span class="form-hint">% of height above bar (0 = auto)</span>' +
                                    '<input id="sensor_' + safeName + '_value_to_bar_gap" type="number" data-sensor="' + eSensorId + '" data-field="value_to_bar_gap" data-help="Set the gap above the bar. Use 0 for automatic spacing." class="form-control sensor-field" value="' + eValueGap + '" min="0" max="100" step="0.1">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_label_to_bar_gap" class="form-label">Label Gap</label>' +
                                    '<span class="form-hint">% of height below bar (0 = auto)</span>' +
                                    '<input id="sensor_' + safeName + '_label_to_bar_gap" type="number" data-sensor="' + eSensorId + '" data-field="label_to_bar_gap" data-help="Set the gap below the bar. Use 0 for automatic spacing." class="form-control sensor-field" value="' + eLabelGap + '" min="0" max="100" step="0.1">' +
                                '</div>' +
                            '</div>' +

                            // Thresholds section
                            '<div class="sub-section-title">Thresholds</div>' +
                            '<div class="grid grid-4">' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_threshold_1" class="form-label">Threshold 1</label>' +
                                    '<span class="form-hint">Default: ' + defs.threshold_1 + '</span>' +
                                    '<input id="sensor_' + safeName + '_threshold_1" type="number" data-sensor="' + eSensorId + '" data-field="threshold_1" data-help="Set the reading where color 2 starts." class="form-control sensor-field" value="' + eThresh1 + '" step="0.1">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_threshold_2" class="form-label">Threshold 2</label>' +
                                    '<span class="form-hint">Default: ' + defs.threshold_2 + '</span>' +
                                    '<input id="sensor_' + safeName + '_threshold_2" type="number" data-sensor="' + eSensorId + '" data-field="threshold_2" data-help="Set the reading where color 3 starts." class="form-control sensor-field" value="' + eThresh2 + '" step="0.1">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_threshold_3" class="form-label">Threshold 3</label>' +
                                    '<span class="form-hint">Default: ' + defs.threshold_3 + '</span>' +
                                    '<input id="sensor_' + safeName + '_threshold_3" type="number" data-sensor="' + eSensorId + '" data-field="threshold_3" data-help="Set the reading where color 4 starts." class="form-control sensor-field" value="' + eThresh3 + '" step="0.1">' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="sensor_' + safeName + '_max_scale" class="form-label">Max Scale</label>' +
                                    '<span class="form-hint">Default: ' + defs.max_scale + '</span>' +
                                    '<input id="sensor_' + safeName + '_max_scale" type="number" data-sensor="' + eSensorId + '" data-field="max_scale" data-help="Set the reading that fills the bar or value ring." class="form-control sensor-field" value="' + eMaxScale + '" step="0.1">' +
                                '</div>' +
                            '</div>' +

                            // Threshold colors drive bars and Split temperature text.
                            '<div class="sub-section-title">Threshold Colors</div>' +
                            '<div class="grid grid-4">' +
                                '<div class="form-group">' +
                                    '<label for="color_' + safeName + '_1" class="form-label">&lt; Threshold 1</label>' +
                                    '<div class="color-group">' +
                                        '<input type="color" id="color_' + safeName + '_1" class="color-swatch" data-help="Set the color used below threshold 1." onchange="updateColorRGB(\'color_' + safeName + '_1\', \'rgb_' + safeName + '_1\')">' +
                                        '<span class="color-rgb" id="rgb_' + safeName + '_1"></span>' +
                                    '</div>' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="color_' + safeName + '_2" class="form-label">Threshold 1-2</label>' +
                                    '<div class="color-group">' +
                                        '<input type="color" id="color_' + safeName + '_2" class="color-swatch" data-help="Set the color from threshold 1 up to threshold 2." onchange="updateColorRGB(\'color_' + safeName + '_2\', \'rgb_' + safeName + '_2\')">' +
                                        '<span class="color-rgb" id="rgb_' + safeName + '_2"></span>' +
                                    '</div>' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="color_' + safeName + '_3" class="form-label">Threshold 2-3</label>' +
                                    '<div class="color-group">' +
                                        '<input type="color" id="color_' + safeName + '_3" class="color-swatch" data-help="Set the color from threshold 2 up to threshold 3." onchange="updateColorRGB(\'color_' + safeName + '_3\', \'rgb_' + safeName + '_3\')">' +
                                        '<span class="color-rgb" id="rgb_' + safeName + '_3"></span>' +
                                    '</div>' +
                                '</div>' +
                                '<div class="form-group">' +
                                    '<label for="color_' + safeName + '_4" class="form-label">&gt; Threshold 3</label>' +
                                    '<div class="color-group">' +
                                        '<input type="color" id="color_' + safeName + '_4" class="color-swatch" data-help="Set the color at and above threshold 3." onchange="updateColorRGB(\'color_' + safeName + '_4\', \'rgb_' + safeName + '_4\')">' +
                                        '<span class="color-rgb" id="rgb_' + safeName + '_4"></span>' +
                                    '</div>' +
                                '</div>' +
                            '</div>' +

                        '</div>' +
                    '</details>';

                container.appendChild(section);

                // Setup color pickers after DOM insertion
                setupColorPicker('color_' + safeName + '_1', 'rgb_' + safeName + '_1', sc.threshold_1_color || defs.threshold_1_color);
                setupColorPicker('color_' + safeName + '_2', 'rgb_' + safeName + '_2', sc.threshold_2_color || defs.threshold_2_color);
                setupColorPicker('color_' + safeName + '_3', 'rgb_' + safeName + '_3', sc.threshold_3_color || defs.threshold_3_color);
                setupColorPicker('color_' + safeName + '_4', 'rgb_' + safeName + '_4', sc.threshold_4_color || defs.threshold_4_color);
            }

            if (focused && container.contains(focused)) focused.focus({ preventScroll: true });
            currentSensorConfig = sensors;
        }

        function ensureSensorConfigsForSlots() {
            var slotIds = ['sensor_slot_1', 'sensor_slot_2', 'sensor_slot_3'];
            var activeSensors = Array.from(new Set(layoutTuning.sensorSources()));

            for (var i = 0; i < slotIds.length; i++) {
                var select = document.getElementById(slotIds[i]);
                if (select && select.value !== 'none' && select.value !== '') {
                    if (activeSensors.indexOf(select.value) === -1) {
                        activeSensors.push(select.value);
                    }
                }
            }

            // Check if any sensor is missing from the config
            var needsRebuild = false;
            for (var s = 0; s < activeSensors.length; s++) {
                if (!currentSensorConfig[activeSensors[s]]) {
                    needsRebuild = true;
                    break;
                }
            }

            if (needsRebuild) {
                var sensors = { ...currentSensorConfig };
                // Add defaults for new sensors
                for (var ns = 0; ns < activeSensors.length; ns++) {
                    if (!sensors[activeSensors[ns]]) {
                        sensors[activeSensors[ns]] = getDefaultSensorConfig(activeSensors[ns]);
                    }
                }
                currentSensorConfig = sensors;
                renderSensorConfigs({ sensors: sensors }, true);
            }
        }

        function collectSensorConfigsFromDOM(sensorIds = null) {
            var sensors = Object.create(null);
            var sections = document.querySelectorAll('.sensor-config-section');
            for (var i = 0; i < sections.length; i++) {
                var section = sections[i];
                var sensorId = section.getAttribute('data-sensor-id');
                if (!sensorId || (sensorIds && !sensorIds.has(sensorId))) continue;

                var safeName = sensorElementKey(sensorId);
                var sc = {};

                // Threshold/offset fields (sanitize: numbers stay numbers, strings get escaped)
                var fields = section.querySelectorAll('.sensor-field');
                for (var f = 0; f < fields.length; f++) {
                    var field = fields[f].getAttribute('data-field');
                    if (field) {
                        if (field === 'label') {
                            // Label is the only string field - store as-is (escaped on render)
                            sc[field] = String(fields[f].value || '');
                        } else {
                            // All other fields are numeric - force to number
                            sc[field] = Number(fields[f].value) || 0;
                        }
                    }
                }

                // Colors
                sc.threshold_1_color = getColorFromPicker('color_' + safeName + '_1');
                sc.threshold_2_color = getColorFromPicker('color_' + safeName + '_2');
                sc.threshold_3_color = getColorFromPicker('color_' + safeName + '_3');
                sc.threshold_4_color = getColorFromPicker('color_' + safeName + '_4');

                sensors[sensorId] = sc;
            }
            return sensors;
        }
