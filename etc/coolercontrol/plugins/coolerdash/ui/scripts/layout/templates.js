            let presetsRequest;

            function loadPresets() {
                if (!presetsRequest) {
                    presetsRequest = pluginFetchWithTimeout('/presets', { method: 'GET' }, 'Layout request timed out')
                        .catch(error => {
                            presetsRequest = undefined;
                            throw error;
                        });
                }
                return presetsRequest;
            }

            function loadPreset(id) {
                return loadPresets().then(presets => cleanLayout(presets?.[id]));
            }

            function activeTemplateSlots(copyCurrent) {
                return [1, 2, 3].map(index => {
                    const key = 'sensor_slot_' + index;
                    return copyCurrent ? document.getElementById(key).value : FACTORY_DEFAULTS.display[key];
                }).filter(slot => slot && slot !== 'none');
            }

            function sensorLabel(slot, sensor, presetLabel) {
                const name = slot === 'liquid' ? 'LIQ' :
                    standardSensorNames[slot] ?? slot.slice(slot.indexOf(':') + 1);
                return [sensor?.label, presetLabel, name].find(label => label && string(label, 96)) || 'Sensor';
            }

            function copySensorBar(element, slot, sensor) {
                const widget = { ...element, source: slot };
                if (Number.isFinite(sensor?.max_scale) && sensor.max_scale > widget.min && sensor.max_scale <= readingLimit)
                    widget.max = sensor.max_scale;
                applySensorThresholds(widget, slot, sensor);
                return widget;
            }

            function applySensorThresholds(widget, slot, sensor) {
                const defaults = getDefaultSensorConfig(slot);
                const thresholdColor = index => {
                    const key = 'threshold_' + index + '_color';
                    return rgbToHex(sensor?.[key] || defaults[key]);
                };
                widget.color = thresholdColor(1);

                const thresholds = [];
                let boundary = -Infinity;
                for (let i = 1; i <= thresholdLimit; i++) {
                    const key = 'threshold_' + i;
                    const value = sensor?.[key];
                    const useDefault = !Number.isFinite(value) || (value === 0 && Object.hasOwn(standard, slot));
                    boundary = Math.max(boundary, useDefault ? defaults[key] : value);
                    if (boundary > readingLimit) break;

                    const color = thresholdColor(i + 1);
                    if (boundary < -readingLimit) widget.color = color;
                    // The built-in mode skips color bands with no readings in them.
                    else if (thresholds.at(-1)?.value === boundary) thresholds.at(-1).color = color;
                    else thresholds.push({ value: boundary, color });
                }
                if (thresholds.length) widget.thresholds = thresholds;
                else delete widget.thresholds;
            }

            function temperatureGauge(widget) {
                return colorGauge(widget.type) && !widget.channel && (Object.hasOwn(standard, widget.source) ||
                    discoveredSensors.some(sensor => sensor.id === widget.source && sensor.category === 'temp'));
            }

            function hasDefaultThresholds(widget) {
                if (!temperatureGauge(widget) || !widget.thresholds?.length) return false;
                const defaults = {};
                applySensorThresholds(defaults, widget.source);
                return widget.color === defaults.color && widget.thresholds.length === defaults.thresholds.length &&
                    widget.thresholds.every(({ value, color }, i) =>
                        value === defaults.thresholds[i].value && color === defaults.thresholds[i].color);
            }

            function applyCircleRingThresholds(screen, sensors) {
                for (const widget of screen.elements)
                    if (widget.type === 'ring' && !widget.channel && Object.hasOwn(standard, widget.source))
                        applySensorThresholds(widget, widget.source, sensors[widget.source]);
            }

            function circleDetails(widgets, slot, textStyle, valueColor) {
                return widgets.filter(({ channel }) => {
                    if (slot === 'liquid') return channel === 'rpm';
                    return channel !== 'duty' || slot === 'cpu' || slot === 'gpu';
                }).map(element => {
                    const widget = { ...element, ...textStyle, source: slot };
                    if (element.channel === 'duty') Object.assign(widget, { align: 'left', color: valueColor });
                    if (element.channel === 'rpm') {
                        if (slot === 'cpu') widget.source = 'liquid';
                        if (slot === 'liquid') {
                            const firstRow = widgets.find(item => item.channel === 'freq' || item.channel === 'watts');
                            if (firstRow) widget.y = firstRow.y;
                            widget.source = 'liquid-pump-rpm';
                            delete widget.channel;
                        }
                    }
                    return widget;
                });
            }

            async function circleTemplate(background, font, labelColor, valueColor, copyCurrent) {
                const slots = activeTemplateSlots(copyCurrent);
                const interval = copyCurrent
                    ? document.querySelector('[name="display.circle_switch_interval"]').valueAsNumber
                    : undefined;
                const centered = (copyCurrent ? document.getElementById('circle_layout').value :
                    FACTORY_DEFAULTS.display.circle_layout) === 'centered';
                const labelStyle = { font, color: labelColor, align: centered ? 'center' : 'left' };
                const sensors = copyCurrent ? collectSensorConfigsFromDOM() : {};
                const layout = await loadPreset('circle');
                const screen = layout.screens[0];
                const details = screen.elements.filter(element => element.channel);
                const primary = screen.elements.filter(element => !element.channel);
                const duty = details.find(element => element.channel === 'duty');
                const duration = integer(interval, 1, 60) ? interval : screen.duration;
                layout.screens = slots.map(slot => {
                    const hasDuty = duty && (slot === 'cpu' || slot === 'gpu');
                    const sensor = sensors[slot] || (copyCurrent ? getDefaultSensorConfig(slot) : null);
                    const label = sensorLabel(slot, sensor);
                    const elements = primary.map(element => {
                        if (element.type === 'text')
                            return { ...element, ...labelStyle, text: label };
                        if (gauge(element.type)) return copySensorBar(element, slot, sensor);
                        const right = element.x + element.w;
                        const sharesRow = hasDuty && duty.y < element.y + element.h &&
                            element.y < duty.y + duty.h;
                        const x = sharesRow ? clamp(duty.x + duty.w + 16, element.x, right - 20) : element.x;
                        return { ...element, x, w: right - x, font, color: valueColor, source: slot,
                            align: centered || !hasDuty ? 'center' : 'right' };
                    });
                    elements.push(...circleDetails(details, slot, labelStyle, valueColor));
                    return { duration, elements };
                });
                if (!layout.screens.length) layout.screens.push({ duration, elements: [] });
                layout.background = background;
                return layout;
            }

            async function template(id, copyCurrent = false) {
                const background = document.getElementById('color_display_background').value || '#000000';
                if (!id) return { version: 1, name: 'Untitled Layout', background, elements: [] };
                const selectedFont = selectedFontSetting(id).value.trim();
                const hasSelectedFont = isFontFamily(selectedFont);
                const labelColor = document.getElementById('color_font_label').value || '#c8c8c8';
                if (id === 'circle-rings') {
                    const interval = document.querySelector('[name="display.circle_switch_interval"]').valueAsNumber;
                    const layout = await loadPreset(id);
                    layout.background = background;
                    const sensors = collectSensorConfigsFromDOM();
                    for (const part of layout.screens) {
                        if (integer(interval, 1, 60)) part.duration = interval;
                        applyCircleRingThresholds(part, sensors);
                        for (const element of part.elements) {
                            if (element.type === 'text') element.color = labelColor;
                            if (hasSelectedFont && typing(element.type)) element.font = selectedFont;
                        }
                    }
                    return layout;
                }
                const font = hasSelectedFont ? selectedFont : defaultFontFace(id);
                const valueColor = document.getElementById('color_font_temp').value || '#ffffff';
                if (id === 'circle') return circleTemplate(background, font, labelColor, valueColor, copyCurrent);
                if (id === 'dual') {
                    const slots = copyCurrent ? {
                        cpu: document.getElementById('sensor_slot_1').value,
                        gpu: document.getElementById('sensor_slot_3').value
                    } : null;
                    const sensors = copyCurrent ? collectSensorConfigsFromDOM() : {};
                    const showBars = !copyCurrent || document.getElementById('dual_show_bars').value === '1';
                    const layout = await loadPreset(id);
                    const screen = layout.screens[0];
                    const elements = [];
                    for (let i = 0; i < screen.elements.length;) {
                        const label = screen.elements[i++];
                        const value = screen.elements[i++];
                        const bar = screen.elements[i]?.type === 'bar' ? screen.elements[i++] : null;
                        if (label.type !== 'text' || value?.type !== 'value' || (bar && bar.source !== value.source))
                            throw new Error('Invalid row in the Dual layout preset.');
                        const slot = slots ? slots[value.source] : value.source;
                        if (!slot || slot === 'none') continue;
                        const sensor = sensors[slot] || (copyCurrent ? getDefaultSensorConfig(slot) : null);
                        label.text = sensorLabel(slot, sensor, slot === value.source ? label.text : '');
                        label.font = value.font = font;
                        label.color = labelColor;
                        value.color = valueColor;
                        value.source = slot;
                        elements.push(label, value);
                        if (bar && showBars) elements.push(copySensorBar(bar, slot, sensor));
                    }
                    screen.elements = elements;
                    layout.background = background;
                    return layout;
                }
                if (id === 'split') {
                    const slots = copyCurrent ? activeTemplateSlots(true).slice(0, 2) : null;
                    const sensors = collectSensorConfigsFromDOM();
                    const layout = await loadPreset(id);
                    const screen = layout.screens[0];
                    const columns = [0, 1].map(column => {
                        const widgets = screen.elements.filter(widget => (widget.column ?? 0) === column);
                        return {
                            label: widgets.find(widget => widget.type === 'text'),
                            temperature: widgets.find(widget => widget.type === 'value' && !widget.channel),
                            speed: widgets.find(widget => widget.type === 'value' && widget.channel === 'rpm')
                        };
                    });
                    const presetLabels = Object.fromEntries(columns
                        .filter(({ label, temperature }) => label && temperature)
                        .map(({ label, temperature }) => [temperature.source, label.text]));
                    const cpuRpmSource = columns.find(({ temperature }) => temperature?.source === 'cpu')?.speed?.source;
                    const elements = [];
                    for (const widget of screen.elements) {
                        const column = widget.column ?? 0;
                        if (column === -1) {
                            if (slots?.length === 0) continue;
                            widget.color = labelColor;
                            elements.push(widget);
                            continue;
                        }
                        const { label, temperature } = columns[column];
                        const slot = slots ? slots[column] : temperature?.source;
                        if (slots && !slot) continue;
                        if (widget === label) {
                            if (slot) widget.text = sensorLabel(slot, sensors[slot], presetLabels[slot]);
                            widget.font = font;
                            widget.color = labelColor;
                        } else if (widget === temperature && slot) {
                            widget.font = font;
                            widget.source = slot;
                            applySensorThresholds(widget, slot, sensors[slot]);
                        } else if (widget.type === 'value' && widget.channel) {
                            if (slot)
                                widget.source = widget.channel === 'rpm' && slot === 'cpu' ? (cpuRpmSource ?? slot) : slot;
                            widget.font = font;
                            widget.color = labelColor;
                        }
                        elements.push(widget);
                    }
                    screen.elements = elements;
                    layout.background = background;
                    return layout;
                }
                const layout = await loadPreset(id);
                layout.background = background;
                const screen = layout.screens[0];
                if (id === 'terminal') {
                    if (copyCurrent) {
                        const tuning = layoutTuning.values();
                        const original = (await loadPresets()).terminal.elements;
                        const { headerCount, rows } = layoutTuning.ttyRows(original);
                        const positions = Array.from(rows.values(), ({ start }) => original[start].y);
                        const active = layoutTuning.ttySlots().filter(source => rows.has(source));
                        const widgets = active.flatMap((source, index) => {
                            const { start, end } = rows.get(source);
                            const [label, value, bar] = screen.elements.slice(start, end);
                            const valueSource = tuning[original[start + 1].tuning_key]?.source;
                            const barSource = bar && tuning[original[start + 2].tuning_key]?.source;
                            const title = valueSource && (valueSource.split(':')[1] || sources[valueSource]);
                            if (title && string(title, 96)) label.text = title;
                            if (valueSource) value.source = valueSource;
                            if (barSource) bar.source = barSource;
                            const visible = valueSource === 'none' ? [] : [label, value];
                            if (bar && barSource !== 'none' && (barSource || valueSource !== 'none')) visible.push(bar);
                            const offset = positions[index] - label.y;
                            visible.forEach(element => { element.y += offset; });
                            return visible;
                        });
                        screen.elements = screen.elements.slice(0, headerCount).concat(widgets);
                    }
                    const loadHeading = screen.elements[(screen.elements[0]?.type === 'frame' ? 1 : 0) + 1];
                    const icon = document.getElementById('tty_icon').value;
                    if (icon === 'small' || icon === 'off') {
                        if (screen.elements[0]?.type === 'frame') screen.elements.shift();
                        const [prompt, heading, ...rowWidgets] = screen.elements;
                        const centers = rowWidgets.map(element => element.y + element.h / 2);
                        const firstCenter = Math.min(...centers);
                        const span = (Math.max(...centers) - firstCenter) || 1;
                        const lift = rowWidgets.length
                            ? Math.min(icon === 'small' ? 50 : 100, ...rowWidgets.map(element => element.y)) : 0;
                        // Keep the last row in place and move widgets in each row together.
                        rowWidgets.forEach((element, index) => {
                            element.y -= Math.round(lift * (1 - (centers[index] - firstCenter) / span));
                        });
                        if (icon === 'off') {
                            screen.elements = rowWidgets;
                        } else {
                            if (prompt) Object.assign(prompt, { x: 154, y: 120, size: 16 });
                            if (heading) heading.y = Math.max(0, heading.y - lift);
                        }
                    }
                    if (!screen.elements.some(element => element.type === 'bar'))
                        screen.elements = screen.elements.filter(element => element !== loadHeading);
                }
                for (const element of screen.elements) {
                    if (!typing(element.type)) continue;
                    element.font = font;
                    element.color = element.type === 'text' ? labelColor : valueColor;
                }
                return layout;
            }
