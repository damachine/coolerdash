        // ===== UI FUNCTIONS =====
        function setupSettingHelp() {
            const tooltip = document.getElementById('setting_help');
            const preview = document.querySelector('.custom-preview');
            const controls = 'input:not([type="hidden"]):not([hidden]), select:not([hidden]), textarea, button, summary, a[data-help]';
            let hovered = null;
            let focused = null;
            let shown = null;
            let dismissed = null;
            let showTimer;
            let leaveTimer;

            function helpText(control) {
                const hint = control.closest('.form-group')?.querySelector('.form-hint:not([role]):not([hidden])');
                return (control.dataset.help || hint?.textContent || '').trim();
            }

            function helpControl(node) {
                if (!(node instanceof Element) || node.closest('.form-hint, [role="status"]')) return null;
                const control = node.closest(controls) || node.closest('label')?.control ||
                    node.closest('.form-group')?.querySelector(controls);
                return control && helpText(control) ? control : null;
            }

            function describe(control, add) {
                const ids = (control.getAttribute('aria-describedby') || '').split(/\s+/)
                    .filter(id => id && id !== tooltip.id);
                if (add) ids.push(tooltip.id);
                if (ids.length) control.setAttribute('aria-describedby', ids.join(' '));
                else control.removeAttribute('aria-describedby');
            }

            function hide() {
                tooltip.hidden = true;
                if (shown) describe(shown, false);
                shown = null;
            }

            function position() {
                if (!shown) return;
                const rect = shown.getBoundingClientRect();
                if (!shown.getClientRects().length || rect.bottom < 0 || rect.top > window.innerHeight ||
                    rect.right < 0 || rect.left > window.innerWidth) {
                    tooltip.hidden = true;
                    return;
                }
                tooltip.hidden = false;
                const margin = 8;
                const gap = 5;
                const width = tooltip.offsetWidth;
                const height = tooltip.offsetHeight;
                const left = Math.max(margin, Math.min(rect.left, window.innerWidth - width - margin));
                const above = rect.top - height - gap;
                const canvas = preview.getBoundingClientRect();
                const crossesCanvas = canvas.width && canvas.height &&
                    left < canvas.right && left + width > canvas.left;
                const y = [above, rect.bottom + gap].find(top =>
                    top >= margin && top + height <= window.innerHeight - margin &&
                    (!crossesCanvas || top >= canvas.bottom || top + height <= canvas.top));
                if (y === undefined) {
                    tooltip.hidden = true;
                    return;
                }
                tooltip.style.left = left + 'px';
                tooltip.style.top = y + 'px';
            }

            function refresh(delay = 0) {
                clearTimeout(showTimer);
                const target = hovered || focused;
                if (dismissed !== target) dismissed = null;
                if (target && target === shown && !dismissed) return;
                hide();
                if (!target || dismissed) return;
                function show() {
                    if (!target.isConnected) return;
                    shown = target;
                    tooltip.textContent = helpText(target);
                    describe(target, true);
                    position();
                }
                if (delay) showTimer = setTimeout(show, delay);
                else show();
            }

            function movePointer(node) {
                clearTimeout(leaveTimer);
                if (node && preview.contains(node)) {
                    hovered = null;
                    dismiss();
                    return;
                }
                if (tooltip.contains(node)) return;
                const target = helpControl(node);
                if (target === hovered) return;
                if (!target && shown === hovered) {
                    // Give the pointer time to cross the gap to the tooltip.
                    leaveTimer = setTimeout(() => {
                        hovered = null;
                        refresh();
                    }, 180);
                    return;
                }
                hovered = target;
                refresh(target ? 450 : 0);
            }

            document.addEventListener('pointerover', event => {
                if (event.pointerType !== 'touch') movePointer(event.target);
            });
            document.addEventListener('pointerout', event => {
                if (event.pointerType !== 'touch' && !event.relatedTarget) movePointer(null);
            });
            document.addEventListener('focusin', event => {
                clearTimeout(leaveTimer);
                hovered = null;
                focused = helpControl(event.target);
                refresh();
            });
            document.addEventListener('focusout', () => {
                focused = null;
                refresh();
            });
            function dismiss() {
                dismissed = hovered || focused;
                clearTimeout(showTimer);
                hide();
            }
            document.addEventListener('keydown', event => {
                if (event.key === 'Escape') dismiss();
            }, true);
            document.addEventListener('pointerdown', event => {
                if (!tooltip.contains(event.target)) dismiss();
            }, true);
            window.addEventListener('resize', position);
            document.addEventListener('scroll', position, true);
            new MutationObserver(() => {
                if (shown && !shown.isConnected) {
                    if (hovered === shown) hovered = null;
                    if (focused === shown) focused = null;
                    refresh();
                }
            }).observe(document.getElementById('configForm'), { childList: true, subtree: true });
        }

        function setModePreviewShape(shape) {
            var circular = shape === 'circular';
            document.getElementById('mode_preview_frame').setAttribute('rx', circular ? '116' : '10');
            document.getElementById('preview_screen_clip_rect').setAttribute('rx', circular ? '113' : '7');
        }

        function isLayoutEditorOpen() {
            return !document.getElementById('panel_layout_editor').hidden;
        }

        function switchTab(id, focusPanel = false) {
            const previous = document.querySelector('[role="tab"][aria-selected="true"]');
            const tabs = document.querySelectorAll('[role="tab"]');
            tabs.forEach(tab => {
                const active = tab.id === id;
                tab.setAttribute('aria-selected', String(active));
                tab.tabIndex = active ? 0 : -1;
                document.getElementById(tab.getAttribute('aria-controls')).hidden = !active;
            });
            if (previous.id !== id) {
                window.scrollTo(0, 0);
                if (previous.id === 'tab_layout_editor') customLayouts.schedulePreview();
                updateModePreview();
            }
            if (focusPanel) {
                const tab = document.getElementById(id);
                document.getElementById(tab.getAttribute('aria-controls')).focus({ preventScroll: true });
            }
        }

        document.querySelector('.tabs').addEventListener('keydown', event => {
            if (event.altKey || event.ctrlKey || event.metaKey || event.shiftKey) return;
            const tabs = Array.from(event.currentTarget.querySelectorAll('[role="tab"]'));
            const current = tabs.indexOf(event.target);
            if (current < 0) return;
            let next;
            switch (event.key) {
                case 'ArrowLeft': next = (current + tabs.length - 1) % tabs.length; break;
                case 'ArrowRight': next = (current + 1) % tabs.length; break;
                case 'Home': next = 0; break;
                case 'End': next = tabs.length - 1; break;
                default: return;
            }
            event.preventDefault();
            switchTab(tabs[next].id);
            tabs[next].focus();
        });

        var renderPreviewTimer = null;
        var renderPreviewGeneration = 0;

        async function requestCairoPreview(body) {
            const result = await pluginFetchWithTimeout('/render-preview', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body
            }, 'Preview timed out');
            if (!result || typeof result.image !== 'string' || result.image.length > 4000000 ||
                !/^data:image\/png;base64,[A-Za-z0-9+/]+={0,2}$/.test(result.image))
                throw new Error('Invalid preview image');
            return result;
        }

        function scheduleRenderedPreview() {
            var generation = ++renderPreviewGeneration;
            clearTimeout(renderPreviewTimer);
            var image = document.getElementById('mode_preview_rendered');
            var status = document.getElementById('render_preview_status');
            image.removeAttribute('href');
            image.style.display = 'none';
            if (document.getElementById('display_mode').value === 'custom' && !customLayouts.selectedName()) {
                status.textContent = 'Choose a layout in the Layout Editor.';
                return;
            }
            status.textContent = 'Loading preview…';
            renderPreviewTimer = setTimeout(async function () {
                try {
                    var config = buildConfig({ preview: true });
                    if (config.display.mode === 'circle-rings')
                        config.preview_screen = layoutTuning.previewScreen();
                    const body = config.display.mode === 'custom'
                        ? customLayouts.displayPreviewBody(config) : JSON.stringify(config);
                    var result = await requestCairoPreview(body);
                    if (generation !== renderPreviewGeneration) return;
                    if (result.shape)
                        setModePreviewShape(result.shape);
                    image.setAttribute('href', result.image);
                    image.style.display = '';
                    if (config.display.mode === 'circle-rings')
                        layoutTuning.setRingDefaults(result.ring_defaults);
                    status.textContent = '';
                } catch (error) {
                    if (generation === renderPreviewGeneration)
                        status.textContent = 'Preview unavailable.';
                }
            }, 400);
        }

        function refreshBackgroundPreview() {
            customLayouts.invalidatePreviews();
            updateModePreview();
        }

        function updateModePreview() {
            if (document.getElementById('panel_display').hidden) {
                ++renderPreviewGeneration;
                clearTimeout(renderPreviewTimer);
                if (isLayoutEditorOpen()) customLayouts.schedulePreview();
                return;
            }
            var mode = document.getElementById('display_mode').value;
            const layoutName = mode === 'custom' ? customLayouts.selectedName() : '';
            if (mode === 'custom')
                document.getElementById('open_layout_editor').textContent = layoutName ? 'Edit custom layout' : 'Choose custom layout';
            var color = document.getElementById('color_display_background').value || '#000000';
            document.getElementById('mode_preview_frame').setAttribute('fill', color);
            var descriptions = {
                dual: 'Two sensor readings with optional bars.',
                split: 'Two sensor columns; visible values share the available space.',
                circle: 'One sensor at a time; sensors alternate on the device.',
                terminal: 'Temperatures, processor load, power and RAM.',
                'circle-rings': 'Liquid, CPU and GPU alternate. The rings show temperature and pump duty or processor load.',
                custom: layoutName || 'Custom layout'
            };
            var modeName = { circle: 'Circle (Bars)', terminal: 'TTY (Terminal)', 'circle-rings': 'Circle (Rings)' }[mode] || mode;
            document.getElementById('mode_preview_title').textContent = modeName + ' layout preview: ' + descriptions[mode];
            document.getElementById('mode_preview_description').textContent = descriptions[mode];
            scheduleRenderedPreview();
        }

        function displayModeDefaults(mode) {
            const slots = DISPLAY_MODE_SLOTS.get(mode);
            const defaults = FACTORY_DEFAULTS.display;
            const fields = slots ? Object.fromEntries(SENSOR_SLOT_FIELDS.map((key, index) => [key, slots[index]])) : {};
            if (mode === 'circle') fields.circle_layout = defaults.circle_layout;
            if (mode === 'circle' || mode === 'circle-rings') fields.circle_switch_interval = defaults.circle_switch_interval;
            if (mode === 'terminal') fields.tty_icon = defaults.tty_icon;
            return fields;
        }

        function selectDisplayMode() {
            const mode = document.getElementById('display_mode').value;
            if (mode !== draftDisplayMode) {
                const field = key => document.querySelector('[name="display.' + key + '"]');
                const fields = Object.keys(displayModeDefaults(draftDisplayMode));
                if (fields.length) {
                    displayModeDrafts.set(draftDisplayMode, Object.fromEntries(fields.map(key => [key, field(key).value])));
                }
                for (const [key, value] of Object.entries(displayModeDrafts.get(mode) || displayModeDefaults(mode))) {
                    const input = field(key);
                    if (SENSOR_SLOT_FIELDS.includes(key)) setSensorSlotValue(input, value);
                    else input.value = value;
                }
                draftDisplayMode = mode;
            }
            toggleDisplayModeFields();
        }

        function toggleDisplayModeFields() {
            var mode = document.getElementById('display_mode').value;
            var isDual = mode === 'dual';
            var isCircle = mode === 'circle';
            var isSplit = mode === 'split';
            var isCustom = mode === 'custom';
            var isTerminal = mode === 'terminal';
            var isCircleRings = mode === 'circle-rings';
            var usesSlots = !isCustom && !isTerminal && !isCircleRings;
            var sensorGrid = document.getElementById('sensor_grid');
            document.getElementById('edit_preset').hidden = isCustom;
            document.getElementById('open_layout_editor').hidden = !isCustom;
            document.getElementById('legacy_sensor_help').hidden = !usesSlots;
            document.getElementById('legacy_display_background').hidden = isCustom;
            document.getElementById('tty_icon_group').style.display = isTerminal ? '' : 'none';
            document.getElementById('text_settings').hidden = isCustom;
            document.getElementById('layout_sensor_ring_settings').hidden = !isSplit;
            document.getElementById('layout_font_size_settings').hidden = isTerminal || isCircleRings || isCustom;
            document.getElementById('layout_positioning_settings').hidden = isTerminal || isCircleRings;
            document.getElementById('custom_text_settings').hidden = !isCustom;
            document.getElementById('bar_border_color_group').hidden = isSplit || isCustom || isCircleRings;
            document.getElementById('bar_border_default').textContent = isDual ? 'Default: Off' : 'Default: On';
            document.getElementById('bar_background_group').hidden = !isDual && !isCircle && !isTerminal;
            const barBackgroundLevel = isDual || isTerminal ? 80 : 52;
            setupColorPicker('color_bar_background', 'rgb_bar_background', barBackgroundOverride ??
                { r: barBackgroundLevel, g: barBackgroundLevel, b: barBackgroundLevel });
            document.getElementById('bar_border_color_label').textContent =
                isTerminal ? 'Bar and Tile Border' : 'Bar Border';
            document.getElementById('value_text_group').hidden = isSplit || isCircleRings;
            document.getElementById('value_text_label').textContent = isTerminal ? 'Value Text' : 'Temperature Text';
            document.getElementById('split_temperature_text_group').hidden = !isSplit;
            document.getElementById('split_label_text_hint').hidden = !isSplit;
            syncFontPicker(mode);
            sensorGrid.style.display = usesSlots ? '' : 'none';
            if (!isCustom) document.getElementById('custom_template').value = mode;
            document.getElementById('circle_interval_group').style.display = isCircle || isCircleRings ? 'block' : 'none';
            document.getElementById('circle_layout_group').style.display = isCircle ? 'block' : 'none';
            sensorGrid.classList.toggle('grid-3', isCircle || isDual);
            sensorGrid.classList.toggle('grid-2', !isCircle && !isDual);
            var slot1Group = document.getElementById('sensor_slot_1_group');
            var midSlotGroup = document.getElementById('sensor_slot_2_group');
            var slot3Group = document.getElementById('sensor_slot_3_group');
            var midBarHeightGroup = document.getElementById('bar_height_2_group');
            if (slot1Group) slot1Group.style.display = 'block';
            if (midSlotGroup) midSlotGroup.style.display = (isCircle || isSplit) ? 'block' : 'none';
            document.getElementById('dual_bars_group').hidden = !isDual;
            if (slot3Group) slot3Group.style.display = isSplit ? 'none' : 'block';
            if (midBarHeightGroup) midBarHeightGroup.style.display = isCircle ? 'block' : 'none';
            var barControls = document.querySelectorAll('.bar-mode-only');
            for (var b = 0; b < barControls.length; b++) {
                barControls[b].style.display = (isSplit || !usesSlots) ? 'none' : '';
            }
            var layoutHint = document.getElementById('layout_mode_hint');
            if (layoutHint) {
                layoutHint.innerHTML = isCustom
                    ? 'Set widget position, size, colors and fonts in the Custom Layout editor on the Display tab.'
                    : isTerminal
                    ? 'TTY arranges rows automatically. Use Elements to tune the prompt, labels, values, and bars.'
                    : isCircleRings
                    ? 'Use Elements to tune each sensor screen. The rings scale with the detected LCD.'
                    : isSplit
                    ? '<strong>Resolution-aware split layout</strong> The divider and both text columns adapt automatically to the detected LCD shape and size. Temperature values use each sensor\'s threshold colors.'
                    : '<strong>Resolution-aware layout</strong> Bar height, gap, border thickness, degree spacing, and global offsets use logical base units and are scaled uniformly to the LCD resolution. Width and label margins are percentage-based relative to the safe drawable area.';
            }
            layoutTuning.sync();
            customLayouts.update();
            updateModePreview();
            validateSensorSlots();
        }

        function updateSlotLabel(select, position) {
            const name = select.selectedOptions[0]?.text;
            select.labels[0].textContent = name ? position + ' · ' + name : position;
        }

        function updateSensorSlotLabels(mode) {
            const positions = mode === 'split' ? ['Left', 'Right', 'Slot 3'] : ['Slot 1', 'Slot 2', 'Slot 3'];
            SENSOR_SLOT_FIELDS.forEach((id, index) => updateSlotLabel(document.getElementById(id), positions[index]));
        }

        function validateSensorSlots() {
            var mode = document.getElementById('display_mode').value;
            if (mode === 'custom' || mode === 'terminal' || mode === 'circle-rings') {
                document.getElementById('sensor_slot_warning').style.display = 'none';
                return true;
            }
            updateSensorSlotLabels(mode);
            var slotUp = document.getElementById('sensor_slot_1').value;
            var slotMid = document.getElementById('sensor_slot_2').value;
            var slotDown = document.getElementById('sensor_slot_3').value;

            var warningDiv = document.getElementById('sensor_slot_warning');
            var warningText = document.getElementById('sensor_slot_warning_text');
            var warnings = [];

            var activeSlots = [];
            if (slotUp !== 'none') activeSlots.push({ name: mode === 'split' ? 'Left' : 'Slot 1', value: slotUp });
            if ((mode === 'circle' || mode === 'split') && slotMid !== 'none') activeSlots.push({ name: mode === 'split' ? 'Right' : 'Slot 2', value: slotMid });
            if (mode !== 'split' && slotDown !== 'none') activeSlots.push({ name: 'Slot 3', value: slotDown });

            var usedSensors = {};
            for (var i = 0; i < activeSlots.length; i++) {
                if (usedSensors[activeSlots[i].value]) {
                    warnings.push('Duplicate: "' + activeSlots[i].value + '" used in ' + usedSensors[activeSlots[i].value] + ' and ' + activeSlots[i].name + '.');
                } else {
                    usedSensors[activeSlots[i].value] = activeSlots[i].name;
                }
            }

            warningDiv.style.display = warnings.length > 0 ? 'block' : 'none';
            warningText.textContent = warnings.join(' ');

            // Ensure sensor configs exist for all active sensors
            ensureSensorConfigsForSlots();

            return warnings.length === 0;
        }

        function updateRangeValue(id, value, suffix, decimals) {
            var displayValue = decimals === undefined
                ? value
                : Number(value).toFixed(decimals);
            const valueText = displayValue + (suffix === undefined ? '%' : suffix);
            document.getElementById(id + '_value').textContent = valueText;
            document.getElementById(id).setAttribute('aria-valuetext', valueText);
        }

        function updateAutoValue(id, value, multiplier, suffix) {
            var numericValue = Number(value);
            const valueText = numericValue === 0
                ? 'Auto'
                : Math.round(numericValue * multiplier) + (suffix || '');
            document.getElementById(id + '_value').textContent = valueText;
            document.getElementById(id).setAttribute('aria-valuetext', valueText);
        }

        function rgbToHex(rgb) {
            var r = Math.round(rgb.r).toString(16).padStart(2, '0');
            var g = Math.round(rgb.g).toString(16).padStart(2, '0');
            var b = Math.round(rgb.b).toString(16).padStart(2, '0');
            return '#' + r + g + b;
        }

        function hexToRgb(hex) {
            var result = /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(hex);
            return result ? { r: parseInt(result[1], 16), g: parseInt(result[2], 16), b: parseInt(result[3], 16) } : null;
        }

        function updateColorRGB(colorId, rgbId) {
            var rgb = hexToRgb(document.getElementById(colorId).value);
            if (rgb) document.getElementById(rgbId).textContent = 'RGB(' + rgb.r + ', ' + rgb.g + ', ' + rgb.b + ')';
        }

        function updateBarBackground() {
            barBackgroundOverride = getColorFromPicker('color_bar_background');
            updateColorRGB('color_bar_background', 'rgb_bar_background');
        }

        function setupColorPicker(colorId, rgbId, rgbObj) {
            var colorInput = document.getElementById(colorId);
            if (rgbObj && colorInput) {
                colorInput.value = rgbToHex(rgbObj);
                var rgbEl = document.getElementById(rgbId);
                if (rgbEl) rgbEl.textContent = 'RGB(' + Math.round(rgbObj.r) + ', ' + Math.round(rgbObj.g) + ', ' + Math.round(rgbObj.b) + ')';
            }
        }

        function getColorFromPicker(colorId) {
            var el = document.getElementById(colorId);
            return el ? hexToRgb(el.value) : null;
        }
