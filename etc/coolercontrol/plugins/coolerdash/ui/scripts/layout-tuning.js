        const layoutTuning = (() => {
            const panel = document.getElementById('element_tuning');
            const mode = document.getElementById('display_mode');
            const icon = document.getElementById('tty_icon');
            const ttySlots = document.getElementById('tty_sensor_slots');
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

            function renderWidgets() {
                const rings = mode.value === 'circle-rings';
                const elements = rings ? presets?.['circle-rings']?.screens?.[previewScreen()]?.elements :
                    presets?.terminal?.elements;
                widgets = (elements || []).filter(widget => widget.tuning_key &&
                    (rings || icon.value === 'large' || (widget.tuning_key !== 'tty-prompt-tile' &&
                        (icon.value !== 'off' || !['tty-prompt', 'tty-load-heading'].includes(widget.tuning_key)))));
                const selected = picker.value;
                picker.replaceChildren(...widgets.map(({ tuning_key: key }) => new Option(widgetTitle(key), key)));
                if (widgets.some(widget => widget.tuning_key === selected)) picker.value = selected;
                picker.disabled = !widgets.length;
                renderFields();
            }

            function renderSensorSlots() {
                const slots = (presets?.terminal?.elements || []).filter(widget =>
                    widget.tuning_key && (widget.type === 'value' || widget.type === 'bar'));
                ttyFields.replaceChildren(...slots.map(widget => {
                    const key = widget.tuning_key;
                    const choice = drafts[key]?.source || '';
                    const group = document.createElement('div');
                    group.className = 'form-group';
                    const label = document.createElement('label');
                    label.className = 'form-label';
                    label.textContent = widgetTitle(key);
                    const select = document.createElement('select');
                    select.id = label.htmlFor = 'source_' + key;
                    select.className = 'form-control';
                    customLayouts.setWidgetSensorOptions(select, choice === 'none' ? '' : choice);
                    const fallback = Array.from(select.options).find(option => option.value === widget.source);
                    select.options[0].textContent = 'Default (' + (fallback?.textContent || widget.source) + ')';
                    select.add(new Option('Off', 'none'), 1);
                    select.value = choice;
                    select.addEventListener('change', () => {
                        setValue(key, 'source', select.value || null);
                        ensureSensorConfigsForSlots();
                    });
                    group.append(label, select);
                    return group;
                }));
                ttyStatus.textContent = slots.length ? '' : 'TTY sensor slots are unavailable.';
            }

            async function sync() {
                const rings = mode.value === 'circle-rings';
                const tty = mode.value === 'terminal';
                panel.hidden = !rings && !tty;
                ttySlots.hidden = !tty;
                document.getElementById('tuning_screen_group').hidden = !rings;
                document.getElementById('tty_row_spacing_group').hidden = !tty;
                if ((panel.hidden || !panel.open) && (ttySlots.hidden || !ttySlots.open)) return;
                if (!presets) {
                    status.textContent = ttyStatus.textContent = 'Loading layout elements…';
                    try {
                        presets = await customLayouts.loadPresets();
                    } catch {
                        status.textContent = ttyStatus.textContent = 'Could not load layout elements. Reopen this section to retry.';
                        return;
                    }
                }
                if (!ttySlots.hidden && ttySlots.open) renderSensorSlots();
                if (!panel.hidden && panel.open) {
                    renderWidgets();
                    status.textContent = widgets.length ? '' : 'Layout elements are unavailable.';
                }
            }

            panel.addEventListener('toggle', sync);
            ttySlots.addEventListener('toggle', sync);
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
                if (!ttySlots.hidden && ttySlots.open) renderSensorSlots();
                picker.focus();
                updateModePreview();
            });

            return {
                load(input) {
                    drafts = Object.fromEntries(Object.entries(input || {}).filter(([key, value]) =>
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
                sensorSources: () => Object.values(drafts).map(widget => widget.source)
                    .filter(source => typeof source === 'string' && source && source !== 'none'),
                previewScreen,
                sync
            };
        })();
