            const savedSensorReading = ':';
            const widgetHelp = {
                source: 'Choose the sensor or reading to show in this widget.',
                column: 'Place this widget in the left or right column.',
                grow: 'Use the space left in the column after fitting the other widgets.',
                text: 'Set the widget text. For a sensor value, it appears beside the reading.',
                font: 'Type to search system fonts, or clear the field to browse.',
                weight: 'Choose normal or bold text.',
                align: 'Align the text within the widget.',
                size: 'Use 0 to fit text to the widget, or enter 8–120 pixels at 240 × 240.',
                min: 'Set the bottom of the sensor range.',
                max: 'Set the top of the sensor range.',
                line_width: 'Set the chart line thickness in pixels.',
                segments: 'Divide the gauge into sections. Use 1 for a solid gauge.',
                ring_thickness: 'Set the stroke width in pixels on a 240-pixel display. Use 0 for automatic sizing.',
                ring_start: 'Set where the ring begins. Use 0° for the top and 90° for the right.',
                ring_sweep: 'Set the arc length. Use 360° for a full circle.',
                fill_opacity: 'Set the opacity of the fill from 0 to 1. Use 0 for an outline.',
                color: 'Set the color of this widget.',
                icon: 'Choose a built-in icon.',
                rotation: 'Turn the widget clockwise around its center.',
                x: 'Set the distance from the left edge. The screen width is 1000 units.',
                y: 'Set the distance from the top edge. The screen height is 1000 units.',
                w: 'Set the widget width. The screen width is 1000 units.',
                h: 'Set the widget height. The screen height is 1000 units.'
            };

            function elementLabel(element) {
                if (element.text) return element.text;
                if (element.channel) return labels[element.type] + ' · ' + channelLabels[element.channel];
                if (portable(element.source)) return labels[element.type] + ' · ' + sources[element.source];
                return labels[element.type];
            }

            function positionTarget(target, box, rotation = box.rotation || 0) {
                Object.assign(target.style, {
                    left: box.x / 10 + '%', top: box.y / 10 + '%',
                    width: box.w / 10 + '%', height: box.h / 10 + '%',
                    transform: rotation ? 'rotate(' + rotation + 'deg)' : ''
                });
            }

            function activeBoxes() {
                const result = screenCards[activeScreen].result;
                return result && result.widgetsKey === JSON.stringify(screenElements()) ? result.boxes : null;
            }

            function showCoordinates(box) {
                const coordinates = byId('coordinates');
                coordinates.hidden = !box;
                coordinates.textContent = box
                    ? `X ${Math.round(box.x)} · Y ${Math.round(box.y)} · W ${Math.round(box.w)} · H ${Math.round(box.h)}`
                    : '';
            }

            function selectTarget(target, active) {
                target.setAttribute('aria-pressed', String(active));
                target.classList.toggle('selected', active);
                target.replaceChildren();
                if (!active || automatic()) return;
                for (const direction of Object.keys(resizeHandles)) {
                    const handle = document.createElement('span');
                    handle.dataset.resize = direction;
                    handle.setAttribute('aria-hidden', 'true');
                    target.append(handle);
                }
                const rotate = document.createElement('span');
                rotate.dataset.rotate = 'true';
                rotate.setAttribute('aria-hidden', 'true');
                target.append(rotate);
            }

            function renderTargets() {
                const elements = screenElements() || [];
                const columns = automatic();
                const boxes = columns ? activeBoxes() : null;
                const targets = byId('targets');
                showCoordinates(columns ? boxes?.[selected] : elements[selected]);
                targets.replaceChildren(...elements.flatMap((element, index) => {
                    const box = columns ? boxes?.[index] : element;
                    if (!box?.w || !box.h) return [];
                    const target = document.createElement('button');
                    target.type = 'button';
                    target.className = 'custom-target';
                    target.dataset.widget = index;
                    target.setAttribute('aria-label', elementLabel(element));
                    target.setAttribute('aria-describedby', 'custom_keyboard_help');
                    selectTarget(target, index === selected);
                    positionTarget(target, box, element.column === -1 && columns ? 0 : element.rotation || 0);
                    return target;
                }));
            }

            function renderThresholds(element, baseColor) {
                const section = document.createElement('fieldset');
                section.className = 'display-elements';
                const title = document.createElement('legend');
                title.className = 'form-label';
                title.textContent = 'Color Thresholds';
                const defaults = document.createElement('button');
                Object.assign(defaults, { type: 'button', className: 'btn btn-secondary', textContent: 'Use Sensor Defaults' });
                defaults.dataset.help = 'Restore the standard temperature thresholds and colors for this sensor.';
                defaults.addEventListener('click', () => {
                    applySensorThresholds(element, element.source);
                    baseColor.value = element.color;
                    say('');
                    render();
                    defaults.focus();
                    schedulePreview();
                });

                function apply(thresholds) {
                    try {
                        const next = cleanThresholds(thresholds.sort((a, b) => a.value - b.value));
                        if (next.length) element.thresholds = next;
                        else delete element.thresholds;
                        say('');
                        schedulePreview();
                        return true;
                    } catch (error) {
                        say(error.message);
                        return false;
                    }
                }

                function render() {
                    section.replaceChildren(title);
                    const thresholds = element.thresholds || [];
                    const values = thresholds.map((threshold, index) => {
                        const row = document.createElement('div');
                        row.className = 'custom-threshold-row';
                        const value = document.createElement('input');
                        Object.assign(value, { type: 'number', step: 'any', min: -readingLimit, max: readingLimit,
                            value: threshold.value, className: 'form-control' });
                        value.setAttribute('aria-label', 'Threshold ' + (index + 1) + ' value');
                        value.dataset.help = 'Use the threshold color at or above this sensor reading.';
                        const swatch = document.createElement('input');
                        Object.assign(swatch, { type: 'color', value: threshold.color, className: 'color-swatch' });
                        swatch.setAttribute('aria-label', 'Threshold ' + (index + 1) + ' color');
                        swatch.dataset.help = 'Set the color for this threshold.';

                        function change(key, control, setting) {
                            const current = element.thresholds;
                            const next = current.map((item, i) => i === index ? { ...item, [key]: setting } : item);
                            if (!apply(next)) control.value = current[index][key];
                            else if (key === 'value' && element.thresholds[index].value !== setting) {
                                const wasFocused = control === document.activeElement;
                                const { values } = render();
                                if (wasFocused) values[element.thresholds.findIndex(item => item.value === setting)]?.focus();
                            }
                        }
                        value.addEventListener('change', () => change('value', value, value.valueAsNumber));
                        swatch.addEventListener('change', () => change('color', swatch, swatch.value));

                        const remove = document.createElement('button');
                        Object.assign(remove, { type: 'button', className: 'btn btn-secondary', textContent: 'Remove' });
                        remove.setAttribute('aria-label', 'Remove threshold ' + (index + 1));
                        remove.addEventListener('click', () => {
                            if (apply(element.thresholds.filter((_, i) => i !== index)))
                                render().add.focus();
                        });
                        row.append(value, swatch, remove);
                        section.append(row);
                        return value;
                    });
                    const add = document.createElement('button');
                    Object.assign(add, { type: 'button', className: 'btn btn-secondary', textContent: 'Add Threshold',
                        disabled: thresholds.length >= thresholdLimit });
                    add.dataset.help = 'Change the widget color when the sensor reaches a threshold.';
                    add.addEventListener('click', () => {
                        const current = element.thresholds || [];
                        const candidates = gauge(element.type)
                            ? [(element.min + element.max) / 2, element.max, element.min, 0, 1, -1]
                            : [0, 1, -1];
                        const value = candidates
                            .find(candidate => !current.some(threshold => threshold.value === candidate));
                        if (apply([...current, { value, color: element.color }])) {
                            const index = element.thresholds.findIndex(threshold => threshold.value === value);
                            render().values[index].focus();
                        }
                    });
                    const actions = document.createElement('div');
                    actions.className = 'custom-actions';
                    actions.append(add);
                    if (temperatureGauge(element)) actions.append(defaults);
                    section.append(actions);
                    return { values, add };
                }

                render();
                return section;
            }

            function setWidgetSensorOptions(select, source, channel) {
                const options = new Map([['', 'Assign a sensor'], ...Object.entries(sources)]);
                for (const sensor of discoveredSensors) options.set(sensor.id, sensor.label);
                if (!options.has(source))
                    options.set(source, 'Unavailable · ' + source.split(':').slice(1).join(':'));
                select.replaceChildren(...Array.from(options, ([id, title]) => new Option(title, id)));
                if (channel) {
                    const device = standardSensorNames[source] ?? options.get(source);
                    const saved = new Option(device + ' · ' + channelLabels[channel], savedSensorReading);
                    saved.disabled = true;
                    select.prepend(saved);
                }
                select.value = channel ? savedSensorReading : source;
            }

            function refreshSensorOptions() {
                const select = byId('properties').querySelector('[data-property="source"]');
                if (select) {
                    const element = widget();
                    setWidgetSensorOptions(select, element.source, element.channel);
                }
            }

            function renderImagePicker(properties, element) {
                const picker = document.createElement('input');
                picker.type = 'file';
                picker.hidden = true;
                picker.accept = 'image/png,image/jpeg,image/gif,image/bmp,image/tiff,.tif,.tiff';
                const choose = document.createElement('button');
                choose.type = 'button';
                choose.className = 'btn btn-secondary';
                choose.textContent = element.image ? 'Replace Image' : 'Choose Image';
                choose.addEventListener('click', () => picker.click());
                const clear = document.createElement('button');
                clear.type = 'button';
                clear.className = 'btn btn-secondary';
                clear.textContent = 'Clear Image';
                clear.hidden = !element.image;
                clear.addEventListener('click', () => {
                    if (imageActionBusy) return;
                    delete element.image;
                    choose.textContent = 'Choose Image';
                    clear.hidden = true;
                    choose.focus();
                    schedulePreview();
                });
                picker.addEventListener('change', async () => {
                    const file = picker.files[0];
                    picker.value = '';
                    if (!file) return;
                    if (imageActionBusy || configSaveInProgress) {
                        say('Wait for the current action to finish.');
                        return;
                    }
                    choose.disabled = clear.disabled = true;
                    setImageActionBusy('widget', true);
                    say('Importing image…');
                    try {
                        const result = await uploadImage(file, '/widget-image-import');
                        if (!imageId(result.id)) throw new Error('Image import did not finish.');
                        element.image = result.id;
                        if (widget() === element) {
                            if (choose.isConnected) {
                                choose.textContent = 'Replace Image';
                                clear.hidden = false;
                            } else if (!drag) {
                                renderProperties();
                            }
                        }
                        say('Image imported. Select Apply to LCD to save the layout.');
                        if (!drag) schedulePreview();
                    } catch (error) {
                        say('Import failed: ' + error.message);
                    } finally {
                        setImageActionBusy('widget', false);
                        choose.disabled = clear.disabled = false;
                    }
                });
                const row = document.createElement('div');
                row.className = 'custom-actions';
                row.append(choose, clear, picker);
                properties.append(row);
            }

            function renderOpacitySlider(parent, element) {
                const opacity = document.createElement('input');
                Object.assign(opacity, { id: 'custom_widget_opacity', type: 'range', className: 'range-input',
                    min: 0, max: 100, value: Math.round((element.opacity ?? 1) * 100) });
                const value = document.createElement('span');
                value.id = opacity.id + '_value';
                value.className = 'range-value';
                value.setAttribute('aria-hidden', 'true');
                const slider = document.createElement('div');
                slider.className = 'range-group';
                slider.append(opacity, value);
                const label = document.createElement('label');
                Object.assign(label, { htmlFor: opacity.id, className: 'form-label', textContent: 'Opacity' });
                const group = document.createElement('div');
                group.className = 'form-group';
                group.append(label, slider);
                parent.append(group);
                updateRangeValue(opacity.id, opacity.value);
                opacity.addEventListener('input', () => {
                    element.opacity = opacity.valueAsNumber / 100;
                    updateRangeValue(opacity.id, opacity.value);
                    schedulePreview();
                });
            }

            function renderProperties() {
                const element = widget();
                const properties = byId('properties');
                const advancedOpen = properties.querySelector('details')?.open || false;
                properties.replaceChildren();
                if (!element) {
                    const hint = document.createElement('p');
                    hint.className = 'form-hint';
                    hint.textContent = 'Select a widget to edit its properties.';
                    properties.append(hint);
                    return;
                }

                function field(parent, title, key, control) {
                    const label = document.createElement('label');
                    label.className = 'form-group';
                    label.textContent = title + ' ';
                    control.className = control.type === 'color' ? 'color-swatch' : 'form-control';
                    const fieldValue = () => {
                        if (key === 'source' && element.channel) return savedSensorReading;
                        if (key === 'grow') return String(Boolean(element.grow));
                        if (key === 'align') return element.align ?? 'auto';
                        if (key === 'weight') return element.weight ?? 'normal';
                        if (key === 'line_width') return element.line_width ?? chartLineWidth.defaultValue;
                        return element[key] ?? (['column', 'fill_opacity', 'rotation'].includes(key) ? 0 : '');
                    };
                    control.value = fieldValue();
                    control.dataset.property = key;
                    control.dataset.help = widgetHelp[key];
                    control.addEventListener('change', () => {
                        let value = control.type === 'number' ? control.valueAsNumber : control.value;
                        if (key === 'column') value = Number(value);
                        if (key === 'grow') value = value === 'true';
                        if (key === 'x') value = clamp(value, 0, grid - element.w);
                        if (key === 'y') value = clamp(value, 0, grid - element.h);
                        if (key === 'w') value = clamp(value, 20, grid - element.x);
                        if (key === 'h') value = clamp(value, 20, grid - element.y);
                        const next = { ...element, [key]: value };
                        if (key === 'source') delete next.channel;
                        if (key === 'source' && colorGauge(element.type) && hasDefaultThresholds(element)) {
                            if (temperatureGauge(next)) applySensorThresholds(next, next.source);
                            else delete next.thresholds;
                        }
                        if (key === 'source' && gauge(element.type) && value) {
                            const category = discoveredSensors.find(sensor => sensor.id === value)?.category;
                            Object.assign(next, { min: 0, max: { rpm: 3000, watts: 250, freq: 6000 }[category] || 100 });
                        }
                        if (!automatic() && (key === 'w' || key === 'h')) scaleWidgetFont(next, element);
                        try {
                            const cleaned = cleanElement(next);
                            if (!cleaned.channel) delete element.channel;
                            if (!cleaned.grow) delete element.grow;
                            if (!cleaned.align) delete element.align;
                            if (!cleaned.weight) delete element.weight;
                            if (!cleaned.fill_opacity) delete element.fill_opacity;
                            if (!cleaned.rotation) delete element.rotation;
                            if (!cleaned.thresholds) delete element.thresholds;
                            Object.assign(element, cleaned);
                            control.value = fieldValue();
                            if (!automatic() && (key === 'w' || key === 'h') && typing(element.type))
                                properties.querySelector('[data-property="size"]').value = element.size;
                            say('');
                            renderLayers();
                            renderTargets();
                            if (key === 'source' || key === 'column') {
                                renderProperties();
                                properties.querySelector('[data-property="' + key + '"]')?.focus({ preventScroll: true });
                            }
                            schedulePreview();
                        } catch (error) {
                            say(error.message);
                            control.value = fieldValue();
                        }
                    });
                    label.append(control);
                    parent.append(label);
                }

                function input(parent, title, key, type, attrs) {
                    const control = document.createElement('input');
                    control.type = type;
                    Object.assign(control, attrs);
                    field(parent, title, key, control);
                    return control;
                }

                const advanced = document.createElement('details');
                advanced.className = 'collapsible-details';
                advanced.open = advancedOpen;
                const summary = document.createElement('summary');
                summary.textContent = 'Advanced settings';
                summary.dataset.help = 'Fine-tune widget geometry, range and other type-specific settings.';
                const advancedFields = document.createElement('div');
                advancedFields.className = 'collapsible-details-content';
                advanced.append(summary, advancedFields);

                if (bound(element.type)) {
                    const select = document.createElement('select');
                    setWidgetSensorOptions(select, element.source, element.channel);
                    field(properties, 'Sensor', 'source', select);
                }
                if (element.type === 'image') {
                    renderImagePicker(properties, element);
                    renderOpacitySlider(properties, element);
                }
                if (element.type === 'icon') {
                    const select = document.createElement('select');
                    for (const [id, title] of Object.entries(icons)) select.add(new Option(title, id));
                    field(properties, 'Icon', 'icon', select);
                }
                if (typing(element.type)) {
                    if (element.type === 'text' || element.type === 'value')
                        input(properties, element.type === 'value' ? 'Label' : 'Text', 'text', 'text', { maxLength: 96 });
                    const picker = document.createElement('div');
                    picker.className = 'font-picker';
                    const font = document.createElement('input');
                    font.type = 'text';
                    const options = document.createElement('select');
                    options.id = 'custom_font_options';
                    options.className = 'form-control font-picker-options';
                    options.hidden = true;
                    options.setAttribute('aria-label', 'Matching system fonts');
                    field(picker, 'Font', 'font', font);
                    picker.append(options);
                    properties.append(picker);
                    bindFontPicker(picker, font, options, [['sans', 'Sans-serif'], ['mono', 'Monospace']]);
                    input(properties, 'Font size (0 = fit to box)', 'size', 'number', { min: 0, max: 120 });
                    const weight = document.createElement('select');
                    weight.add(new Option('Normal', 'normal'));
                    weight.add(new Option('Bold', 'bold'));
                    field(advancedFields, 'Font Weight', 'weight', weight);
                    const alignment = document.createElement('select');
                    for (const [id, title] of Object.entries(textAlignments)) alignment.add(new Option(title, id));
                    field(properties, 'Text Alignment', 'align', alignment);
                }
                if (gauge(element.type)) {
                    input(advancedFields, 'Minimum', 'min', 'number', { step: 'any' });
                    input(advancedFields, 'Maximum', 'max', 'number', { step: 'any' });
                }
                if (element.type === 'bar')
                    input(advancedFields, 'Segments', 'segments', 'number', { min: 1, max: 24 });
                if (element.type === 'chart')
                    input(advancedFields, 'Line Thickness (px)', 'line_width', 'number', chartLineWidth);
                if (element.type === 'ring') {
                    for (const { key, title, min, max } of ringFields)
                        input(key === 'ring_thickness' ? properties : advancedFields, title, key, 'number', { min, max });
                    renderOpacitySlider(properties, element);
                }
                if (element.type === 'frame' && (!automatic() || element.column !== -1))
                    input(advancedFields, 'Fill Opacity', 'fill_opacity', 'number', { min: 0, max: 1, step: 'any' });
                if (element.type !== 'image') {
                    const baseColor = input(properties, bound(element.type) ? 'Base Color' : 'Color', 'color', 'color');
                    if (bound(element.type))
                        (colorGauge(element.type) ? properties : advancedFields).append(renderThresholds(element, baseColor));
                }
                if (!automatic() || element.column !== -1)
                    input(properties, 'Rotation (°)', 'rotation', 'number', { min: 0, max: 359 });
                if (automatic()) {
                    const column = document.createElement('select');
                    column.add(new Option('Left', '0'));
                    column.add(new Option('Right', '1'));
                    if (element.type === 'frame') column.add(new Option('Divider', '-1'));
                    field(properties, 'Column', 'column', column);
                    if (element.column !== -1) {
                        const grow = document.createElement('select');
                        grow.add(new Option('Preferred height', 'false'));
                        grow.add(new Option('Fill available height', 'true'));
                        field(advancedFields, 'Height behavior', 'grow', grow);
                        input(advancedFields, 'Height share (per 1000)', 'h', 'number',
                            { min: 20, max: grid - element.y });
                    }
                } else {
                    const geometry = document.createElement('div');
                    geometry.className = 'custom-geometry';
                    const titles = { x: 'X', y: 'Y', w: 'Width', h: 'Height' };
                    for (const [key, title] of Object.entries(titles))
                        input(geometry, title + ' (per 1000)', key, 'number', { min: 0, max: grid });
                    advancedFields.append(geometry);
                }
                if (advancedFields.childElementCount) properties.append(advanced);
            }

            function renderLayers() {
                const layers = byId('layers');
                const elements = screenElements();
                byId('layer_tools').hidden = !elements.length;
                layers.replaceChildren(new Option('Select a widget', '-1'),
                    ...elements.map((element, index) => new Option(elementLabel(element), index)));
                layers.value = selected;
                byId('back').textContent = automatic() ? 'Move Up' : 'Send Backward';
                byId('front').textContent = automatic() ? 'Move Down' : 'Bring Forward';
                byId('back').disabled = adjacentWidget(-1) < 0;
                byId('front').disabled = adjacentWidget(1) < 0;
                byId('remove').disabled = selected < 0;
            }
