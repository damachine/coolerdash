        // ===== CUSTOM LAYOUT BANK =====
        const customLayouts = (() => {
            const byId = id => document.getElementById('custom_' + id);
            const editor = byId('layout_editor');
            const screen = byId('screen');
            const mode = document.getElementById('display_mode');
    <!-- @include scripts/layout/model.js -->

            let bank = { active_id: '', items: [] };
            let activeScreen = 0;
            let selected = -1;
            let drag = null;
            let copiedWidget = null;
            const current = () => bank.items.find(item => item.id === bank.active_id);
            const currentScreen = () => current()?.screens[activeScreen];
            const screenElements = () => currentScreen()?.elements;
            const automatic = () => currentScreen()?.arrangement === 'columns';
            const widget = () => screenElements()?.[selected];
            const say = text => { byId('status').textContent = text; };
    <!-- @include scripts/layout/templates.js -->
            function copyName(name) {
                const taken = new Set(bank.items.map(item => item.name.toLowerCase()));
                const chars = Array.from(name);
                let index = 1;
                let copy;
                do {
                    const suffix = index === 1 ? ' (copy)' : ' (copy ' + index + ')';
                    while (encoder.encode(chars.join('')).length > 64 - suffix.length) chars.pop();
                    copy = chars.join('').trimEnd() + suffix;
                    index++;
                } while (taken.has(copy.toLowerCase()));
                return copy;
            }

            function load(input) {
                bank = { active_id: '', items: [] };
                const ids = new Map();
                if (Array.isArray(input?.items)) {
                    for (const item of input.items)
                        ids.set(item?.id, (ids.get(item?.id) || 0) + 1);
                    for (const item of input.items) {
                        try {
                            if (!string(item?.id, 48) || !item.id || ids.get(item.id) !== 1)
                                throw new Error('Invalid layout ID.');
                            bank.items.push(Object.assign(cleanLayout(item), { id: item.id }));
                        } catch (error) {
                            console.warn('Skipping invalid LCD layout:', error.message);
                        }
                    }
                }
                for (const item of bank.items) {
                    if (reservedNames.has(item.name.toLowerCase())) item.name = copyName(item.name);
                }
                if (bank.items.some(item => item.id === input?.active_id)) bank.active_id = input.active_id;
                activeScreen = 0;
                selected = -1;
                byId('screen_source').value = '';
                previewRequests.clear();
                clearScreenPreviews();
                const missingActiveLayout = mode.value === 'custom' && !current();
                if (missingActiveLayout) {
                    mode.value = 'split';
                    say('The active Custom Layout was unavailable. Split is selected.');
                }
                renderLayoutList();
                update();
                return missingActiveLayout;
            }

            function addLayout(layout) {
                let id;
                do {
                    id = Date.now().toString(36) + '-' + Math.random().toString(36).slice(2, 9);
                } while (bank.items.some(item => item.id === id));
                const item = cleanLayout(layout);
                if (reservedNames.has(item.name.toLowerCase())) item.name = copyName(item.name);
                bank.items.push({ ...item, id });
                renderLayoutList();
                selectLayout(id);
            }

            async function useTemplate(id, button, openEditor = false) {
                const sourceMode = mode.value;
                const sourcePanel = document.getElementById(openEditor ? 'panel_display' : 'panel_layout_editor');
                const status = document.getElementById('edit_preset_status');
                button.disabled = true;
                if (openEditor) status.textContent = '';
                try {
                    const layout = await template(id, openEditor);
                    if (mode.value !== sourceMode || sourcePanel.hidden) return;
                    addLayout(layout);
                    if (openEditor) {
                        switchTab('tab_layout_editor');
                        byId('workspace').focus();
                    }
                } catch (error) {
                    const message = 'Could not open the layout. ' + error.message;
                    if (openEditor) status.textContent = message;
                    else say(message);
                } finally {
                    button.disabled = false;
                }
            }

            function selectLayout(id) {
                bank.active_id = id;
                activeScreen = 0;
                selected = -1;
                byId('screen_source').value = '';
                clearScreenPreviews();
                byId('export_panel').hidden = true;
                say('');
                if (id && mode.value !== 'custom') {
                    mode.value = 'custom';
                    selectDisplayMode();
                } else {
                    update();
                }
            }

    <!-- @include scripts/layout/inspector.js -->
    <!-- @include scripts/layout/screens.js -->
            function insertWidget(element, index = screenElements().length) {
                const elements = screenElements();
                if (elements.length >= elementLimit) {
                    say('This screen already has ' + elementLimit + ' widgets.');
                    return false;
                }
                elements.splice(index, 0, element);
                selected = index;
                say('');
                update();
                return true;
            }

            function addWidget(key, point = { x: 500, y: 500 }) {
                const source = portable(key) ? key : '';
                const type = source ? 'value' : key;
                const sizes = {
                    ring: [500, 500], frame: [420, 220], bar: [420, 70],
                    image: [440, 440], icon: [180, 180], chart: [620, 280]
                };
                const [w, h] = sizes[type] || [520, 150];
                const element = make(type, clamp(point.x - w / 2, 0, grid - w),
                    clamp(point.y - h / 2, 0, grid - h), w, h);
                if (automatic()) element.column = point.x > grid / 2 ? 1 : 0;
                if (source) {
                    element.source = source;
                    element.text = source === 'liquid' ? 'Liquid' : source.toUpperCase();
                }
                insertWidget(element);
            }

            function pointAt(event) {
                const box = byId('targets').getBoundingClientRect();
                return {
                    x: Math.round((event.clientX - box.left) * grid / box.width),
                    y: Math.round((event.clientY - box.top) * grid / box.height)
                };
            }

            function moveElement(element, origin, dx, dy, resize) {
                if (resize) {
                    element.w = clamp(origin.w + dx, 20, grid - origin.x);
                    element.h = clamp(origin.h + dy, 20, grid - origin.y);
                } else {
                    element.x = clamp(origin.x + dx, 0, grid - origin.w);
                    element.y = clamp(origin.y + dy, 0, grid - origin.h);
                }
            }

            function focusPreviewWidget() {
                (screen.querySelector('.selected') || screen).focus({ preventScroll: true });
            }

            const pointerAngle = (event, center) =>
                Math.atan2(event.clientY - center.y, event.clientX - center.x);

            function resizeRotatedWidget(element, origin, dx, dy, area) {
                const angle = origin.rotation * Math.PI / 180;
                const cos = Math.cos(angle), sin = Math.sin(angle);
                const sx = area.width / grid, sy = area.height / grid;
                const width = Math.round(origin.w + dx * cos + dy * sy / sx * sin);
                const height = Math.round(origin.h + dy * cos - dx * sx / sy * sin);
                element.w = clamp(width, 20, grid);
                element.h = clamp(height, 20, grid);
                // Keep the rotated top-left corner fixed until a layout boundary is reached.
                const dw = element.w - origin.w, dh = element.h - origin.h;
                element.x = clamp(Math.round(origin.x + ((cos - 1) * dw - sin * dh * sy / sx) / 2),
                    0, grid - element.w);
                element.y = clamp(Math.round(origin.y + ((cos - 1) * dh + sin * dw * sx / sy) / 2),
                    0, grid - element.h);
            }

            function pasteWidget(source, index) {
                const element = cloneConfig(source);
                if (automatic()) {
                    element.column ??= element.x + element.w / 2 < grid / 2 ? 0 : 1;
                } else {
                    const step = 20;
                    const dx = element.x + element.w + step <= grid ? step : -step;
                    const dy = element.y + element.h + step <= grid ? step : -step;
                    moveElement(element, element, dx, dy, false);
                }
                if (insertWidget(element, index)) {
                    focusPreviewWidget();
                    say('Widget added to the draft.');
                }
            }

            screen.addEventListener('pointerdown', event => {
                const target = event.target.closest('[data-widget]');
                if (automatic() || drag || event.button !== 0 || !target) return;
                selected = Number(target.dataset.widget);
                const origin = { rotation: 0, ...widget() };
                const area = byId('targets').getBoundingClientRect();
                const center = {
                    x: area.left + (origin.x + origin.w / 2) * area.width / grid,
                    y: area.top + (origin.y + origin.h / 2) * area.height / grid
                };
                drag = { pointer: event.pointerId, point: pointAt(event), origin, area, center,
                    angle: pointerAngle(event, center), rotate: event.target.hasAttribute('data-rotate'),
                    resize: event.target.hasAttribute('data-resize') };
                screen.setPointerCapture(event.pointerId);
                screen.classList.add('dragging');
                renderTargets();
                event.preventDefault();
            });
            screen.addEventListener('pointermove', event => {
                if (drag?.pointer !== event.pointerId) return;
                const point = pointAt(event);
                const dx = point.x - drag.point.x, dy = point.y - drag.point.y;
                if (drag.rotate) {
                    const delta = (pointerAngle(event, drag.center) - drag.angle) * 180 / Math.PI;
                    widget().rotation = (Math.round(drag.origin.rotation + delta) + 720) % 360;
                } else if (drag.resize && drag.origin.rotation) {
                    resizeRotatedWidget(widget(), drag.origin, dx, dy, drag.area);
                } else {
                    moveElement(widget(), drag.origin, dx, dy, drag.resize);
                }
                positionTarget(screen.querySelector('.selected'), widget());
            });
            function endDrag(event) {
                if (drag?.pointer !== event.pointerId) return;
                if (event.type !== 'pointerup') Object.assign(widget(), drag.origin);
                drag = null;
                screen.classList.remove('dragging');
                update();
                screen.querySelector('.selected')?.focus({ preventScroll: true });
            }
            for (const event of ['pointerup', 'pointercancel', 'lostpointercapture'])
                screen.addEventListener(event, endDrag);
            screen.addEventListener('click', event => {
                const target = event.target.closest('[data-widget]');
                if (target && selected !== Number(target.dataset.widget)) {
                    selected = Number(target.dataset.widget);
                    update();
                    screen.querySelector('.selected')?.focus({ preventScroll: true });
                }
            });
            editor.addEventListener('keydown', event => {
                if (event.defaultPrevented || drag) return;
                const target = event.target.closest('[data-widget]');
                const onPreview = Boolean(target) || event.target === screen;
                if (!onPreview && event.target !== byId('layers')) return;
                const elements = screenElements();
                if (!elements) return;
                const index = target ? Number(target.dataset.widget) : selected;
                const element = elements[index];
                if (event.ctrlKey || event.metaKey) {
                    if (event.altKey || event.shiftKey) return;
                    const key = event.key.toLowerCase();
                    if ((key === 'c' || key === 'd') && element) {
                        event.preventDefault();
                        if (event.repeat) return;
                        if (key === 'c') {
                            copiedWidget = cloneConfig(element);
                            say('Widget copied. Use the Paste shortcut in this editor.');
                        } else {
                            pasteWidget(element, index + 1);
                        }
                    } else if (key === 'v' && copiedWidget) {
                        event.preventDefault();
                        if (!event.repeat) pasteWidget(copiedWidget, element ? index + 1 : elements.length);
                    }
                    return;
                }
                if (!element) return;
                if (event.key === 'Delete' && !event.altKey && !event.shiftKey) {
                    event.preventDefault();
                    if (!event.repeat) removeWidget(index, onPreview);
                    return;
                }
                if (!onPreview) return;
                const direction = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[event.key];
                if (!direction) return;
                if (automatic()) {
                    if (!direction[1] || event.altKey) return;
                    event.preventDefault();
                    if (!reorder(direction[1], index)) return;
                } else {
                    event.preventDefault();
                    selected = index;
                    const step = event.shiftKey ? 40 : 10;
                    moveElement(element, element, direction[0] * step, direction[1] * step, event.altKey);
                    update();
                }
                focusPreviewWidget();
            });
            const dragType = 'application/x-coolerdash-widget';
            screen.addEventListener('dragover', event => {
                if (event.dataTransfer.types.includes(dragType))
                    event.preventDefault();
            });
            screen.addEventListener('drop', event => {
                const key = event.dataTransfer.getData(dragType);
                if (!portable(key) && !Object.hasOwn(labels, key)) return;
                event.preventDefault();
                addWidget(key, pointAt(event));
            });

            for (const [key, label] of Object.entries({ ...standard, ...labels })) {
                const button = document.createElement('button');
                button.type = 'button';
                button.className = 'btn btn-secondary';
                button.textContent = label;
                button.dataset.help = 'Add this widget to the selected screen. You can also drag it onto the preview.';
                button.draggable = true;
                button.addEventListener('click', () => addWidget(key));
                button.addEventListener('dragstart', event => {
                    event.dataTransfer.setData(dragType, key);
                    event.dataTransfer.effectAllowed = 'copy';
                });
                byId('palette').append(button);
            }
            byId('new').addEventListener('click', event => useTemplate('', event.currentTarget));
            for (const [id, title] of Object.entries(templateNames))
                byId('template').add(new Option(title, id));
            byId('use_template').addEventListener('click', event =>
                useTemplate(byId('template').value, event.currentTarget));
            document.getElementById('edit_preset').addEventListener('click', event =>
                useTemplate(mode.value, event.currentTarget, true));
            byId('duplicate').addEventListener('click', () => {
                addLayout({ ...current(), name: copyName(current().name) });
            });
            byId('delete').addEventListener('click', () => {
                if (drag || !current()) return;
                bank.items = bank.items.filter(item => item.id !== bank.active_id);
                renderLayoutList();
                selectLayout('');
                say('Layout removed from the draft. Apply to LCD to save the change.');
                (byId('saved_layouts').firstElementChild || byId('new')).focus();
            });
            byId('name').addEventListener('change', event => {
                const name = event.target.value.trim();
                if (!name || !string(name, 64)) {
                    say('Enter a layout name up to 64 bytes long.');
                    event.target.value = current().name;
                    return;
                }
                if (reservedNames.has(name.toLowerCase())) {
                    say('Choose a name that differs from the built-in templates.');
                    event.target.value = current().name;
                    return;
                }
                current().name = name;
                say('');
                byId('saved_layouts').querySelector('[aria-pressed="true"]').textContent = name;
                update();
            });
            byId('background').addEventListener('input', event => {
                current().background = event.target.value;
                screen.style.background = event.target.value;
                renderScreens(current());
                schedulePreview();
            });
            byId('duration').addEventListener('change', event => {
                const part = current().screens[activeScreen];
                const duration = event.target.valueAsNumber;
                if (!integer(duration, 1, 60)) {
                    say('Set the screen duration to 1–60 seconds.');
                    event.target.value = part.duration;
                    return;
                }
                part.duration = duration;
                say('');
            });
            byId('arrangement').addEventListener('change', event => {
                const part = currentScreen();
                if (!part || drag) return;
                if (event.target.value === 'columns') {
                    for (const element of part.elements)
                        if (element.column === undefined)
                            element.column = element.x + element.w / 2 < grid / 2 ? 0 : 1;
                    part.arrangement = 'columns';
                } else {
                    const boxes = automatic() ? activeBoxes() : null;
                    for (const [index, element] of part.elements.entries()) {
                        const box = boxes?.[index];
                        if (!box?.w || !box.h) continue;
                        element.x = clamp(Math.round(box.x), 0, grid - 20);
                        element.y = clamp(Math.round(box.y), 0, grid - 20);
                        element.w = clamp(Math.round(box.w), 20, grid - element.x);
                        element.h = clamp(Math.round(box.h), 20, grid - element.y);
                    }
                    if (event.target.value === 'square') part.arrangement = 'square';
                    else delete part.arrangement;
                }
                say('');
                update();
            });
            byId('layers').addEventListener('change', event => { selected = Number(event.target.value); update(); });
            function adjacentWidget(offset, index = selected) {
                if (index < 0) return -1;
                const elements = screenElements();
                let other = index + offset;
                const column = elements[index].column ?? 0;
                while (automatic() && elements[other] && (elements[other].column ?? 0) !== column)
                    other += offset;
                return elements[other] ? other : -1;
            }

            function reorder(offset, index = selected) {
                const elements = screenElements();
                const other = adjacentWidget(offset, index);
                if (other < 0) return false;
                [elements[index], elements[other]] = [elements[other], elements[index]];
                selected = other;
                update();
                return true;
            }
            byId('back').addEventListener('click', () => reorder(-1));
            byId('front').addEventListener('click', () => reorder(1));
            function removeWidget(index, keepPreviewFocus = false) {
                const elements = screenElements();
                if (!elements?.[index]) return;
                elements.splice(index, 1);
                selected = keepPreviewFocus ? Math.min(index, elements.length - 1) : -1;
                update();
                if (keepPreviewFocus) {
                    focusPreviewWidget();
                    return;
                }
                const focus = elements.length ? byId('layers') : byId('palette').querySelector('button');
                focus?.focus({ preventScroll: true });
            }
            byId('remove').addEventListener('click', () => removeWidget(selected));
            byId('import').addEventListener('click', () => byId('file').click());
            byId('file').addEventListener('change', async event => {
                const file = event.target.files[0];
                event.target.value = '';
                if (!file) return;
                const sourceMode = mode.value;
                try {
                    if (file.size > fileLimit) throw new Error('Select a JSON file up to ' + fileLimit / 1024 + ' KiB.');
                    const layout = cleanLayout(JSON.parse(await file.text()));
                    if (mode.value !== sourceMode || !isLayoutEditorOpen()) return;
                    const widgets = layout.screens.flatMap(screen => screen.elements);
                    for (const element of widgets)
                        if (element.source && !portable(element.source)) element.source = '';
                    addLayout(layout);
                    say(widgets.some(element => bound(element.type) && !element.source)
                        ? 'Layout imported. Assign the local sensors in its widgets.' : 'Layout imported.');
                } catch (error) {
                    say('Import failed. ' + error.message);
                }
            });
            byId('export').addEventListener('click', () => {
                const layout = cleanLayout(current());
                for (const screen of layout.screens)
                    for (const element of screen.elements)
                        if (element.source && !portable(element.source)) element.source = '';
                byId('export_text').value = JSON.stringify(serializeLayout(layout), null, 2) + '\n';
                byId('download').hidden = isInCoolerControl;
                byId('export_panel').hidden = false;
                byId('export_text').focus();
                byId('export_text').select();
                say(isInCoolerControl ? 'Copy the JSON into a .json file to share it.' : '');
            });
            byId('copy').addEventListener('click', () => {
                const textarea = byId('export_text');
                textarea.focus();
                textarea.select();
                const copied = document.execCommand('copy');
                say(copied ? 'JSON copied.' : 'Use your keyboard’s Copy shortcut to copy the selected JSON.');
            });
            byId('download').addEventListener('click', () => {
                const file = new Blob([byId('export_text').value], { type: 'application/json' });
                const link = document.createElement('a');
                link.href = URL.createObjectURL(file);
                link.download = (current().name.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '') || 'coolerdash-layout') + '.json';
                const url = link.href;
                link.click();
                setTimeout(() => URL.revokeObjectURL(url), 1000);
            });
            byId('close_export').addEventListener('click', () => { byId('export_panel').hidden = true; });
            for (const event of ['input', 'change'])
                editor.addEventListener(event, event => event.stopPropagation());

            return {
                load, update, schedulePreview, invalidatePreviews, refreshSensorOptions,
                selectedName: () => current()?.name,
                displayPreviewBody: config => {
                    const layout = current();
                    return customPreviewBody(config, layout, layout.screens[0]);
                },
                bank: () => cloneConfig({ active_id: bank.active_id, items: bank.items.map(serializeLayout) }),
                canSave: () => {
                    if (current()) return true;
                    switchTab('tab_layout_editor');
                    if (bank.items.length) {
                        setConfigActionStatus('Select a layout in the Layout Bank before applying.');
                        byId('saved_layouts').firstElementChild.focus();
                    } else {
                        setConfigActionStatus('Create a layout or choose a built-in display mode.');
                        byId('new').focus();
                    }
                    return false;
                }
            };
        })();
