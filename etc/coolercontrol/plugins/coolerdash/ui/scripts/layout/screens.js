            let previewTimer;
            let previewGeneration = 0;
            let dragPreviewPending = false;
            let previewRequests = new Map();
            let nativeSize = { width: 240, height: 240 };

            const screenCards = Array.from({ length: screenLimit }, (_, index) => {
                const button = document.createElement('button');
                button.type = 'button';
                button.className = 'custom-screen-choice';
                button.dataset.help = 'Select this screen to edit its widgets and duration.';
                button.setAttribute('aria-label', 'Edit screen ' + (index + 1));
                button.addEventListener('click', () => selectScreen(index));
                const tile = document.createElement('span');
                tile.className = 'custom-screen-thumb';
                const image = document.createElement('img');
                image.alt = '';
                image.hidden = true;
                tile.append(image);
                const number = document.createElement('span');
                number.textContent = 'Screen ' + (index + 1);
                button.append(tile, number);
                byId('screens').append(button);
                return { button, tile, image, result: null };
            });

            function clearScreenPreview(card) {
                card.result = null;
                card.image.hidden = true;
                card.image.removeAttribute('src');
            }

            function clearScreenPreviews() {
                screenCards.forEach(clearScreenPreview);
                byId('preview_image').hidden = true;
            }

            function invalidatePreviews() {
                previewRequests.clear();
            }

            function selectScreen(index) {
                if (drag || index === activeScreen || !current()?.screens[index]) return;
                activeScreen = index;
                selected = -1;
                byId('screen_source').value = '';
                showSelectedPreview();
                say('');
                update();
            }

            function renderScreens(layout) {
                const count = layout.screens.length;
                for (const [index, card] of screenCards.entries()) {
                    card.button.hidden = index >= count;
                    card.button.setAttribute('aria-pressed', index === activeScreen);
                    card.tile.style.background = layout.background;
                }
                byId('add_screen').disabled = count === screenLimit;
                byId('remove_screen').disabled = count === 1;
                byId('duration_group').hidden = count === 1;
                byId('duration_label').textContent = 'Screen ' + (activeScreen + 1) + ' Duration (Seconds)';
                byId('duration').value = layout.screens[activeScreen].duration;
                byId('arrangement').value = layout.screens[activeScreen].arrangement || 'free';
                byId('screen_source_label').textContent = 'Replace Screen ' + (activeScreen + 1) + ' with';
                renderScreenSources(count);
            }

            function renderScreenSources(count) {
                const source = byId('screen_source');
                const previous = source.value;
                const templates = document.createElement('optgroup');
                templates.label = 'Templates';
                const templateOptions = Object.entries(templateNames).map(([id, name]) =>
                    new Option(name, 'template:' + id));
                templates.append(...templateOptions);

                const otherScreens = document.createElement('optgroup');
                otherScreens.label = 'Copy from another screen';
                const screenOptions = [];
                for (let index = 0; index < count; index++) {
                    if (index !== activeScreen) screenOptions.push(new Option('Screen ' + (index + 1), 'screen:' + index));
                }
                otherScreens.append(...screenOptions);

                source.replaceChildren(new Option('Choose a template or screen', ''), templates,
                    ...(screenOptions.length ? [otherScreens] : []));
                source.value = [...templateOptions, ...screenOptions].some(option => option.value === previous)
                    ? previous : '';
                byId('replace_screen').disabled = !source.value;
            }

            function renderLayoutList() {
                const list = byId('saved_layouts');
                const buttons = bank.items.map(item => {
                    const button = document.createElement('button');
                    button.type = 'button';
                    button.className = 'btn btn-secondary';
                    button.textContent = item.name;
                    button.dataset.layoutId = item.id;
                    button.addEventListener('click', () => {
                        if (mode.value !== 'custom' || item.id !== bank.active_id) selectLayout(item.id);
                    });
                    return button;
                });
                list.replaceChildren(...buttons);
            }

            function update() {
                const active = current();
                const layout = mode.value === 'custom' ? active : null;
                document.getElementById('display_custom_layout_option').textContent =
                    active ? 'Custom Layout · ' + active.name : 'Custom Layout';
                screen.classList.toggle('columns', automatic());
                byId('snap_group').hidden = automatic();
                byId('pick_layout').hidden = Boolean(layout) || !bank.items.length;
                for (const button of byId('saved_layouts').children)
                    button.setAttribute('aria-pressed', String(button.dataset.layoutId === layout?.id));
                for (const id of ['name_group', 'workspace', 'widget_tools', 'inspector', 'screen_settings'])
                    byId(id).hidden = !layout;
                for (const id of ['duplicate', 'delete', 'export']) byId(id).disabled = !layout;
                schedulePreview();
                if (!layout) return;
                byId('name').value = layout.name;
                byId('background').value = layout.background;
                screen.style.background = layout.background;
                renderScreens(layout);
                renderLayers();
                renderTargets();
                renderProperties();
            }

            function updateTargetArea() {
                const { width, height } = nativeSize;
                const square = currentScreen()?.arrangement === 'square';
                const side = Math.min(width, height);
                const x = square ? (width - side) * 50 / width : 0;
                const y = square ? (height - side) * 50 / height : 0;
                byId('targets').style.inset = y + '% ' + x + '%';
            }

            function setNativeSize(width, height, shape) {
                nativeSize = { width, height };
                screen.style.width = width + 'px';
                screen.style.aspectRatio = width + ' / ' + height;
                updateTargetArea();
                const clip = shape === 'circular' ? 'circle(closest-side)' :
                    shape === 'rounded-square' ? 'inset(0 round 3%)' : '';
                byId('preview_image').style.clipPath = clip;
                for (const { tile } of screenCards) {
                    tile.style.aspectRatio = width + ' / ' + height;
                    tile.style.clipPath = clip;
                }
            }

            function showSelectedPreview() {
                const result = screenCards[activeScreen].result;
                const image = byId('preview_image');
                image.hidden = !result;
                if (automatic()) {
                    const focusedWidget = screen.contains(document.activeElement)
                        ? document.activeElement.dataset.widget : undefined;
                    renderTargets();
                    if (focusedWidget !== undefined) {
                        const target = screen.querySelector('[data-widget="' + focusedWidget + '"]');
                        (target || screen).focus({ preventScroll: true });
                    }
                }
                if (!result) return;
                setNativeSize(result.width, result.height, result.shape);
                if (image.src !== result.image) image.src = result.image;
            }

            function customPreviewBody(config, layout, part) {
                const item = { id: 'preview', version: 1, name: 'Preview', background: layout.background,
                    arrangement: part.arrangement, elements: part.elements };
                return JSON.stringify({
                    display: { ...config.display, mode: 'custom' },
                    ...(part.arrangement === 'columns' ? { layout: config.layout, positioning: config.positioning } : {}),
                    paths: { image_background: config.paths.image_background },
                    custom_layouts: { active_id: item.id, items: [item] }
                });
            }

            function scheduleDragPreview() {
                drag.previewDirty = true;
                if (dragPreviewPending) return;
                dragPreviewPending = true;
                setTimeout(async () => {
                    const active = drag;
                    try {
                        if (!active?.previewDirty || !isLayoutEditorOpen()) return;
                        active.previewDirty = false;
                        if (!active.previewConfig) {
                            active.previewConfig = buildConfig({ preview: true });
                            active.previewConfig.display.orientation = 0;
                        }
                        const body = customPreviewBody(active.previewConfig, current(), currentScreen());
                        const result = await requestCairoPreview(body);
                        if (drag !== active || !isLayoutEditorOpen()) return;
                        const image = byId('preview_image');
                        image.src = result.image;
                        image.hidden = false;
                    } catch (error) {
                        if (drag === active) byId('preview_status').textContent = 'Live preview unavailable.';
                    } finally {
                        dragPreviewPending = false;
                        if (drag?.previewDirty && isLayoutEditorOpen()) scheduleDragPreview();
                    }
                }, 100);
            }

            function schedulePreview() {
                const generation = ++previewGeneration;
                clearTimeout(previewTimer);
                if (!current() || mode.value !== 'custom' || !isLayoutEditorOpen()) return;
                updateTargetArea();
                const status = byId('preview_status');
                previewTimer = setTimeout(async () => {
                    try {
                        const config = buildConfig({ preview: true });
                        const layout = current();
                        config.display.orientation = 0;
                        // Retain only the requests for the current set of screens.
                        const previous = previewRequests;
                        previewRequests = new Map();
                        const previews = await Promise.allSettled(layout.screens.map(part => {
                            const widgetsKey = JSON.stringify(part.elements);
                            const count = part.elements.length;
                            const useColumns = part.arrangement === 'columns';
                            const body = customPreviewBody(config, layout, part);
                            let request = previewRequests.get(body) || previous.get(body);
                            if (!request) {
                                status.textContent = 'Updating preview…';
                                request = requestCairoPreview(body).then(result => {
                                    if (!integer(result.width, 1, 4096) || !integer(result.height, 1, 4096))
                                        throw new Error('Invalid LCD dimensions');
                                    if (useColumns) {
                                        if (!Array.isArray(result.boxes) || result.boxes.length !== count ||
                                            !result.boxes.every(box => Array.isArray(box) && box.length === 4 &&
                                                box.every(value => Number.isFinite(value) && value >= 0 && value <= grid)))
                                            throw new Error('Invalid widget positions');
                                        return { ...result, widgetsKey,
                                            boxes: result.boxes.map(([x, y, w, h]) => ({ x, y, w, h })) };
                                    }
                                    return result;
                                }).catch(error => {
                                    if (previewRequests.get(body) === request) previewRequests.delete(body);
                                    throw error;
                                });
                            }
                            previewRequests.set(body, request);
                            return request;
                        }));
                        if (generation !== previewGeneration) return;
                        previews.forEach((preview, index) => {
                            const card = screenCards[index];
                            if (preview.status === 'rejected') {
                                clearScreenPreview(card);
                                return;
                            }
                            if (card.result === preview.value) return;
                            card.result = preview.value;
                            card.image.hidden = false;
                            card.image.src = card.result.image;
                        });
                        showSelectedPreview();
                        if (previews[activeScreen].status === 'rejected')
                            throw previews[activeScreen].reason;
                        status.textContent = nativeSize.width + ' × ' + nativeSize.height + ' px · Sample values';
                    } catch (error) {
                        if (generation !== previewGeneration) return;
                        byId('preview_image').hidden = true;
                        status.textContent = 'Cairo preview unavailable. ' + error.message;
                    }
                }, 260);
            }

            byId('add_screen').addEventListener('click', () => {
                const layout = current();
                if (drag || !layout || layout.screens.length >= screenLimit) return;
                layout.screens.push({ duration: defaultDuration, elements: [] });
                selectScreen(layout.screens.length - 1);
                screenCards[activeScreen].button.focus({ preventScroll: true });
            });

            byId('remove_screen').addEventListener('click', () => {
                const layout = current();
                if (drag || !layout || layout.screens.length <= 1) return;
                layout.screens.splice(activeScreen, 1);
                activeScreen = Math.min(activeScreen, layout.screens.length - 1);
                selected = -1;
                byId('screen_source').value = '';
                clearScreenPreviews();
                update();
                say('Screen removed from the draft. Apply to LCD to save the change.');
                screenCards[activeScreen].button.focus({ preventScroll: true });
            });
            byId('screen_source').addEventListener('change', event => {
                byId('replace_screen').disabled = !event.target.value;
            });
            byId('replace_screen').addEventListener('click', async () => {
                const layout = current();
                if (drag || !layout) return;
                const source = byId('screen_source');
                const choice = source.value;
                if (!choice) return;
                const [kind, id] = choice.split(':');
                const target = currentScreen();
                if (kind === 'template' && Object.hasOwn(templateNames, id)) {
                    try {
                        const replacement = await template(id);
                        if (drag || current() !== layout || layout.screens[activeScreen] !== target ||
                            source.value !== choice || !isLayoutEditorOpen()) return;
                        const templateScreen = replacement.screens?.[0] || replacement;
                        target.elements = templateScreen.elements;
                        if (templateScreen.arrangement) target.arrangement = templateScreen.arrangement;
                        else delete target.arrangement;
                    } catch (error) {
                        say('Could not load the template. ' + error.message);
                        return;
                    }
                } else if (kind === 'screen') {
                    const index = Number(id);
                    if (!integer(index, 0, layout.screens.length - 1) || index === activeScreen) return;
                    layout.screens[activeScreen] = cloneConfig(layout.screens[index]);
                } else {
                    return;
                }
                selected = -1;
                source.value = '';
                clearScreenPreview(screenCards[activeScreen]);
                showSelectedPreview();
                update();
                say('Screen replaced in the draft. Apply to LCD to save the change.');
                source.focus({ preventScroll: true });
            });
