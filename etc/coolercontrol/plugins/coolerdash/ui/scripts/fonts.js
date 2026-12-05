        var installedFontFamilies = [];
        var standardFontPicker;
        const fontNameEncoder = new TextEncoder();

        function isFontFamily(name) {
            return typeof name === 'string' && name.trim() !== '' &&
                !/[\u0000-\u001f\u007f\uD800-\uDFFF]/u.test(name) &&
                fontNameEncoder.encode(name).length <= 255;
        }

        function selectedFontSetting(mode = document.getElementById('display_mode').value) {
            const id = mode === 'terminal' ? 'tty_font_face' :
                mode === 'circle-rings' ? 'rings_font_face' : 'standard_font_face';
            return document.getElementById(id);
        }

        function defaultFontFace(mode) {
            return mode === 'terminal' ? FACTORY_DEFAULTS.font.tty_face : FACTORY_DEFAULTS.font.face;
        }

        function syncFontPicker(mode) {
            const input = document.getElementById('font_face');
            const fallback = defaultFontFace(mode);
            input.value = selectedFontSetting(mode).value;
            input.placeholder = fallback;
            document.getElementById('font_face_hint').textContent =
                'Default: ' + fallback + '. Type to search installed fonts, or clear the field to browse.';
            standardFontPicker?.hide();
            if (installedFontFamilies.length)
                document.getElementById('font_face_status').textContent =
                    installedFontFamilies.length + ' installed font families available.';
        }

        function bindFontPicker(picker, input, options, aliases, status) {
            input.setAttribute('role', 'combobox');
            input.setAttribute('aria-autocomplete', 'list');
            input.setAttribute('aria-controls', options.id);
            input.setAttribute('aria-expanded', 'false');
            input.autocomplete = 'off';
            input.maxLength = 255;

            function hide() {
                options.hidden = true;
                input.setAttribute('aria-expanded', 'false');
            }

            function show() {
                const query = input.value.trim().toLocaleLowerCase();
                const candidates = new Map([...aliases, ...installedFontFamilies.map(family => [family, family])]);
                const matches = [...candidates].filter(([value, label]) =>
                    value.toLocaleLowerCase().includes(query) || label.toLocaleLowerCase().includes(query));
                options.replaceChildren(...matches.slice(0, 40).map(([value, label]) => new Option(label, value)));
                options.size = Math.max(2, Math.min(6, matches.length));
                options.hidden = matches.length === 0;
                input.setAttribute('aria-expanded', String(!options.hidden));
                if (status && installedFontFamilies.length)
                    status.textContent = matches.length
                        ? installedFontFamilies.length + ' installed font families available.' +
                            (matches.length > 40 ? ' Type to narrow the list.' : '')
                        : 'No matching installed font. Manual entry still works.';
            }

            function choose() {
                if (options.selectedIndex < 0) return;
                input.value = options.value;
                input.focus();
                hide();
                input.dispatchEvent(new Event('change', { bubbles: true }));
            }

            input.addEventListener('focus', show);
            input.addEventListener('input', show);
            input.addEventListener('keydown', event => {
                if (event.key === 'Escape') hide();
                if (event.key === 'ArrowDown' && !options.hidden) {
                    event.preventDefault();
                    options.focus();
                }
            });
            options.addEventListener('click', choose);
            options.addEventListener('keydown', event => {
                if (event.key === 'Enter') {
                    event.preventDefault();
                    choose();
                } else if (event.key === 'Escape') {
                    input.focus();
                    hide();
                }
            });
            picker.addEventListener('focusout', () => {
                setTimeout(() => {
                    if (!picker.contains(document.activeElement)) hide();
                }, 0);
            });
            return { show, hide };
        }

        async function loadSystemFonts() {
            const input = document.getElementById('font_face');
            const options = document.getElementById('font_face_options');
            const status = document.getElementById('font_face_status');
            standardFontPicker = bindFontPicker(document.getElementById('font_picker'), input, options,
                [['Sans-serif', 'Sans-serif'], ['Monospace', 'Monospace']], status);

            function setFontField(event) {
                const family = input.value.trim();
                const setting = selectedFontSetting();
                if (!family || isFontFamily(family)) {
                    setting.value = family;
                } else if (event.type === 'change') {
                    input.value = setting.value;
                    status.textContent = 'Enter a valid font family name (up to 255 UTF-8 bytes).';
                }
            }
            input.addEventListener('input', setFontField);
            input.addEventListener('change', setFontField);

            try {
                const result = await pluginFetchWithTimeout('/fonts', undefined, 'Font discovery timed out', 3000);
                if (!result || !Array.isArray(result.fonts))
                    throw new Error('Invalid font list');

                installedFontFamilies = [...new Set(result.fonts.filter(isFontFamily).map(family => family.trim()))]
                    .sort((a, b) => a.localeCompare(b));
                status.textContent = installedFontFamilies.length + ' installed font families available.';
                if (document.activeElement === input) standardFontPicker.show();
            } catch (error) {
                console.warn('Font discovery failed:', error);
                status.textContent = 'Installed fonts unavailable; manual entry still works.';
            }
        }
