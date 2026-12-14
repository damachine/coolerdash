        const layoutTuning = (() => {
            const panel = document.getElementById('element_tuning');
            const mode = document.getElementById('display_mode');
            const icon = document.getElementById('tty_icon');
            const ttySlots = document.getElementById('tty_slots');
            const ttySources = document.getElementById('tty_sensor_sources');
            const ttyFields = document.getElementById('tty_sensor_fields');
            const ttyStatus = document.getElementById('tty_sensor_status');
            const screen = document.getElementById('tuning_screen');
            const picker = document.getElementById('tuning_widget');
            const fields = document.getElementById('tuning_fields');
            const reset = document.getElementById('tuning_reset');
            const status = document.getElementById('tuning_status');
            const units = document.getElementById('tuning_units');
            const colorGroup = document.getElementById('tuning_ring_color');
            const colorInput = document.getElementById('widget_tuning_color');
            const colorHint = document.getElementById('widget_tuning_color_default');
            const resetColor = document.getElementById('tuning_reset_color');
            const previewScreen = () => Number(screen.value);
            const defaultTtyOrder = FACTORY_DEFAULTS.layout.tty_slots;
            const ttyLabels = { cpu: 'CPU', gpu: 'GPU', liquid: 'LIQ', power: 'PWR', 'ram-used': 'RAM', none: 'Off' };
            let ttyOrder = defaultTtyOrder.slice();
            let drafts = {};
            let presets;
            let widgets = [];
            const ringDefaults = new Map();
            const selectedWidget = () => widgets.find(widget => widget.tuning_key === picker.value);

            function setValue(widgetKey, key, value) {
                if (value !== null) {
                    (drafts[widgetKey] ??= {})[key] = value;
                } else if (drafts[widgetKey]) {
                    delete drafts[widgetKey][key];
                    if (!Object.keys(drafts[widgetKey]).length) delete drafts[widgetKey];
                }
                reset.disabled = !drafts[picker.value];
            }

            function field(label, key, min, max, step = 1, help = '', placeholder = 'Default') {
                const widgetKey = picker.value;
                const group = document.createElement('div');
                group.className = 'form-group';
                const caption = document.createElement('label');
                caption.className = 'form-label';
                caption.textContent = label;
                const input = document.createElement('input');
                input.id = caption.htmlFor = 'widget_tuning_' + key;
                input.className = 'form-control';
                input.dataset.help = help;
                input.placeholder = placeholder;
                input.setAttribute('aria-describedby', units.id);
                input.type = key === 'font' ? 'text' : 'number';
                if (key === 'font') {
                    input.maxLength = 255;
                } else {
                    input.min = min;
                    input.max = max;
                    input.step = step;
                }
                const current = () => drafts[widgetKey]?.[key] ?? '';
                input.value = current();
                input.addEventListener('input', () => {
                    const value = input.value.trim();
                    if (!input.validity.valid || (key === 'font' && value && !isFontFamily(value))) return;
                    setValue(widgetKey, key, value ? (key === 'font' ? value : input.valueAsNumber) : null);
                });
                input.addEventListener('change', () => { input.value = current(); });
                group.append(caption, input);
                return group;
            }

            function showRingColor(widget = selectedWidget()) {
                colorGroup.hidden = widget?.type !== 'ring';
                if (colorGroup.hidden) return;
                const sample = ringDefaults.get(widget.tuning_key);
                const color = drafts[widget.tuning_key]?.color;
                const custom = ['r', 'g', 'b'].every(channel => {
                    const value = color?.[channel];
                    return Number.isInteger(value) && value >= 0 && value <= 255;
                });
                const value = custom ? rgbToHex(color) : sample || widget.color;
                if (colorInput.value !== value) colorInput.value = value;
                resetColor.disabled = !custom;
                colorHint.textContent = ['liquid', 'cpu', 'gpu'].includes(widget.source)
                    ? (sample ? 'Default: sensor thresholds (' + sample + ' in preview)' : 'Default: sensor thresholds')
                    : 'Default: ' + (sample || widget.color);
            }

            function renderFields() {
                fields.replaceChildren();
                const widget = selectedWidget();
                showRingColor(widget);
                reset.hidden = units.hidden = !widget;
                if (!widget) return;
                const { type } = widget;
                reset.disabled = !drafts[picker.value];
                fields.append(field('X Offset (px)', 'x', -120, 120, 1, 'Move the element left or right.'),
                    field('Y Offset (px)', 'y', -120, 120, 1, 'Move the element up or down.'));
                if (type === 'text' || type === 'value') {
                    const size = mode.value === 'circle-rings' ? 'Default (' + widget.size + ' px)' : 'Automatic';
                    const face = selectedFontSetting(mode.value).value || widget.font;
                    fields.append(field('Font Size (px)', 'size', 1, 120, 1, 'Set the size at 240 × 240.', size),
                        field('Font Face', 'font', undefined, undefined, 1, '', face));
                    return;
                }
                fields.append(field(type === 'ring' ? 'Diameter (px)' : 'Width (px)', 'width', 1, 240, 1,
                    type === 'ring' ? 'Change the diameter to adjust the spacing between rings.' : ''));
                fields.append(type === 'ring' ? field('Thickness (px)', 'thickness', 1, 120) :
                    field(type === 'bar' ? 'Thickness (px)' : 'Height (px)', 'height', 1, 120));
                fields.append(field('Border Thickness (px)', 'border', 0, 10, 0.1));
                if (type === 'ring' || type === 'bar') {
                    fields.append(field('Segments', 'segments', 1, 80),
                        field('Segment Gap (%)', 'gap', 0, 90, 1, 'Set the gap as a percentage of each segment when using two or more segments.'));
                }
            }

            function widgetTitle(key) {
                const title = key.replace(/^tty-/, '').replace(/-/g, ' ')
                    .replace(/\b(cpu|gpu|ram)\b/g, word => word.toUpperCase());
                return title[0].toUpperCase() + title.slice(1);
            }

            function ttyRows(elements) {
                const headerCount = elements[0]?.type === 'frame' ? 3 : 2;
                const rows = new Map();
                for (let i = headerCount; i < elements.length;) {
                    const start = i;
                    const source = elements[i + 1].source;
                    i += 2;
                    if (elements[i]?.type === 'bar') i++;
                    rows.set(source, { start, end: i });
                }
                return { headerCount, rows };
            }

            function terminalElements() {
                const elements = presets?.terminal?.elements || [];
                const { headerCount, rows } = ttyRows(elements);
                return elements.slice(0, headerCount).concat(ttyOrder.flatMap(source => {
                    const range = rows.get(source);
                    return range ? elements.slice(range.start, range.end) : [];
                }));
            }

            function ttySensorSettings() {
                const settings = new Map();
                if (mode.value !== 'terminal') return settings;
                const elements = presets?.terminal?.elements || [];
                const { rows } = ttyRows(elements);
                for (const slot of ttyOrder) {
                    const row = rows.get(slot);
                    if (!row) continue;
                    const value = elements[row.start + 1];
                    const valueSource = drafts[value.tuning_key]?.source || value.source;
                    if (valueSource !== 'none') {
                        const fields = settings.get(valueSource) || {};
                        fields.label = true;
                        settings.set(valueSource, fields);
                    }
                    const bar = row.end - row.start === 3 ? elements[row.start + 2] : null;
                    const barSource = bar && drafts[bar.tuning_key]?.source;
                    if (barSource && barSource !== 'none' && barSource !== bar.source) {
                        const fields = settings.get(barSource) || {};
                        fields.scale = true;
                        settings.set(barSource, fields);
                    }
                }
                return settings;
            }

            function sensorField(title, id) {
                const group = document.createElement('div');
                group.className = 'form-group';
                const label = document.createElement('label');
                label.className = 'form-label';
                label.textContent = title;
                const select = document.createElement('select');
                select.id = label.htmlFor = id;
                select.className = 'form-control';
                group.append(label, select);
                return { group, select };
            }

            const ttySlotSelects = defaultTtyOrder.map((_, index) => {
                const { group, select } = sensorField('Slot ' + (index + 1), 'tty_slot_' + (index + 1));
                select.replaceChildren(...Object.entries(ttyLabels).map(([source, label]) => new Option(label, source)));
                select.value = ttyOrder[index];
                select.addEventListener('change', () => {
                    const source = select.value;
                    const other = source === 'none' ? -1 : ttyOrder.indexOf(source);
                    if (other !== -1)
                        ttySlotSelects[other].value = ttyOrder[other] = ttyOrder[index];
                    ttyOrder[index] = source;
                    sync();
                });
                ttySlots.append(group);
                return select;
            });

            function renderWidgets() {
                const rings = mode.value === 'circle-rings';
                const elements = rings ? presets?.['circle-rings']?.screens?.[previewScreen()]?.elements :
                    terminalElements();
                widgets = (elements || []).filter(widget => widget.tuning_key &&
                    (rings || icon.value === 'large' || (widget.tuning_key !== 'tty-prompt-tile' &&
                        (icon.value !== 'off' || widget.tuning_key !== 'tty-prompt'))));
                const selected = picker.value;
                picker.replaceChildren(...widgets.map(({ tuning_key: key }) => new Option(widgetTitle(key), key)));
                if (widgets.some(widget => widget.tuning_key === selected)) picker.value = selected;
                picker.disabled = !widgets.length;
                renderFields();
            }

            function renderSensorSlots() {
                const slots = terminalElements().filter(widget =>
                    widget.tuning_key && (widget.type === 'value' || widget.type === 'bar'));
                ttyFields.replaceChildren(...slots.map(widget => {
                    const key = widget.tuning_key;
                    const choice = drafts[key]?.source || '';
                    const { group, select } = sensorField(widgetTitle(key), 'source_' + key);
                    customLayouts.setWidgetSensorOptions(select, choice === 'none' ? '' : choice);
                    const fallback = Array.from(select.options).find(option => option.value === widget.source);
                    select.options[0].textContent = 'Default (' + (fallback?.textContent || widget.source) + ')';
                    select.add(new Option('Off', 'none'), 1);
                    select.value = choice;
                    select.addEventListener('change', () => {
                        setValue(key, 'source', select.value || null);
                        renderSensorConfigs();
                    });
                    return group;
                }));
                ttyStatus.textContent = slots.length ? '' : 'TTY sensor slots are unavailable.';
            }

            async function sync() {
                const rings = mode.value === 'circle-rings';
                const tty = mode.value === 'terminal';
                if (tty)
                    ttySlotSelects.forEach((select, index) => updateSlotLabel(select, 'Slot ' + (index + 1)));
                panel.hidden = !rings && !tty;
                ttySlots.hidden = !tty;
                ttySources.hidden = !tty || ttyOrder.every(source => source === 'none');
                document.getElementById('tuning_screen_group').hidden = !rings;
                document.getElementById('tty_row_spacing_group').hidden = !tty;
                if (!tty && (panel.hidden || !panel.open)) return;
                if (!presets) {
                    status.textContent = ttyStatus.textContent = 'Loading layout elements…';
                    try {
                        presets = await customLayouts.loadPresets();
                    } catch {
                        status.textContent = ttyStatus.textContent = 'Could not load layout elements. Reopen this section to retry.';
                        return;
                    }
                }
                if (mode.value === 'terminal') renderSensorConfigs();
                if (!ttySources.hidden && ttySources.open) renderSensorSlots();
                if (!panel.hidden && panel.open) {
                    renderWidgets();
                    status.textContent = widgets.length ? '' : 'Layout elements are unavailable.';
                }
            }

            panel.addEventListener('toggle', sync);
            ttySources.addEventListener('toggle', sync);
            picker.addEventListener('input', event => event.stopPropagation());
            picker.addEventListener('change', event => {
                event.stopPropagation();
                renderFields();
            });
            screen.addEventListener('change', renderWidgets);
            colorInput.addEventListener('input', () => {
                setValue(picker.value, 'color', hexToRgb(colorInput.value));
                resetColor.disabled = false;
            });
            resetColor.addEventListener('click', () => {
                setValue(picker.value, 'color', null);
                showRingColor();
                colorInput.focus();
                updateModePreview();
            });
            reset.addEventListener('click', () => {
                delete drafts[picker.value];
                renderFields();
                renderSensorConfigs();
                if (!ttySources.hidden && ttySources.open) renderSensorSlots();
                picker.focus();
                updateModePreview();
            });

            return {
                load(layout) {
                    const slots = layout?.tty_slots;
                    const assigned = Array.isArray(slots) ? slots.filter(source => source !== 'none') : [];
                    const valid = Array.isArray(slots) && slots.length === defaultTtyOrder.length &&
                        assigned.every(source => defaultTtyOrder.includes(source)) &&
                        new Set(assigned).size === assigned.length;
                    ttyOrder = (valid ? slots : defaultTtyOrder).slice();
                    ttySlotSelects.forEach((select, index) => { select.value = ttyOrder[index]; });
                    drafts = Object.fromEntries(Object.entries(layout?.element_tuning || {}).filter(([key, value]) =>
                        /^[a-z][a-z0-9-]{0,30}$/.test(key) && value && typeof value === 'object' && !Array.isArray(value)));
                    screen.value = '0';
                    ringDefaults.clear();
                },
                setRingDefaults(colors) {
                    for (const [key, color] of Object.entries(colors || {}))
                        if (/^#[0-9a-f]{6}$/i.test(color)) ringDefaults.set(key, color);
                    showRingColor();
                },
                values: () => cloneConfig(drafts),
                ttySlots: () => ttyOrder.slice(),
                ttyRows,
                ttySensorSettings,
                previewScreen,
                sync
            };
        })();
