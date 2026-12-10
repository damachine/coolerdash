        // ===== IMAGE IMPORT AND PREVIEWS =====
        var imageActionBusy = false;
        var selectedPreviewGeneration = { background: 0, shutdown: 0 };

        async function updateSelectedImagePreview(kind) {
            var generation = ++selectedPreviewGeneration[kind];
            var image = document.getElementById(kind + '_preview_image');
            var placeholder = document.getElementById(kind + '_preview_placeholder');
            var path = document.getElementById(kind + '_image_path').value.trim();
            if (kind === 'shutdown' && !path)
                path = FACTORY_DEFAULTS.paths.image_shutdown;
            image.hidden = true;
            image.removeAttribute('src');
            placeholder.hidden = false;
            if (!path) {
                placeholder.textContent = 'No background image selected';
                return;
            }
            if (!isInCoolerControl || typeof pluginFetch !== 'function') {
                placeholder.textContent = 'Image preview unavailable';
                return;
            }
            // CoolerControl's proxy accepts percent-encoded query values.
            const queryPath = encodeURIComponent(path).replace(/[!'()*]/g,
                char => '%' + char.charCodeAt(0).toString(16).toUpperCase());
            placeholder.textContent = 'Loading image preview…';
            // Reset restarts the plugin; the first proxy request can land during that restart.
            for (var attempt = 0; attempt < 4; attempt++) {
                if (attempt > 0) {
                    await new Promise(function (resolve) { setTimeout(resolve, 800 * attempt); });
                    if (generation !== selectedPreviewGeneration[kind]) return;
                }
                try {
                    var result = await pluginFetchWithTimeout('/background-preview?path=' + queryPath,
                        undefined, 'Preview timed out', 4000);
                    if (generation !== selectedPreviewGeneration[kind]) return;
                    if (!result || typeof result.image !== 'string' || result.image.length > 1500000 ||
                        !/^data:image\/png;base64,[A-Za-z0-9+/]+={0,2}$/.test(result.image)) {
                        throw new Error('Invalid preview image');
                    }
                    image.src = result.image;
                    image.hidden = false;
                    placeholder.hidden = true;
                    return;
                } catch (error) {
                    if (generation !== selectedPreviewGeneration[kind]) return;
                    if (attempt === 3)
                        placeholder.textContent = 'Image preview unavailable';
                }
            }
        }

        function setImageActionBusy(kind, busy, message) {
            imageActionBusy = busy;
            ['background_import_button', 'background_clear_button',
             'shutdown_import_button', 'shutdown_test_button'].forEach(function (id) {
                document.getElementById(id).disabled = busy;
            });
            if (message)
                document.getElementById(kind + '_image_status').textContent = message;
        }

        async function imageActionKey() {
            if (!isInCoolerControl || typeof pluginFetch !== 'function')
                throw new Error('Open CoolerDash in CoolerControl to use image actions.');
            var config = await ccGetPluginConfig();
            if (typeof config.image_action_key !== 'string' || !/^[0-9a-f]{32}$/.test(config.image_action_key))
                throw new Error('Image authorization is unavailable. Check that CoolerDash is running.');
            return config.image_action_key;
        }

        async function imagePost(path, key, data) {
            var result = await pluginFetch(path, {
                method: 'POST',
                headers: { 'Content-Type': 'application/json', 'Authorization': 'Bearer ' + key },
                body: JSON.stringify(data)
            });
            if (!result || result.error) throw new Error(result && result.error || 'Image action failed. Check that CoolerDash is running.');
            return result;
        }

        function imageChunkBase64(bytes) {
            var binary = '';
            for (var i = 0; i < bytes.length; i += 8192)
                binary += String.fromCharCode.apply(null, bytes.subarray(i, i + 8192));
            return btoa(binary);
        }

        async function uploadImage(file, endpoint) {
            if (file.size === 0 || file.size > 16 * 1024 * 1024)
                throw new Error('Choose an image of at most 16 MiB.');
            const key = await imageActionKey();
            const begin = await imagePost(endpoint, key, { op: 'begin', size: file.size });
            if (typeof begin.id !== 'string') throw new Error('Could not start image import');
            const id = begin.id;
            try {
                const chunkSize = 256 * 1024;
                for (let offset = 0; offset < file.size; offset += chunkSize) {
                    const bytes = new Uint8Array(await file.slice(offset, offset + chunkSize).arrayBuffer());
                    await imagePost(endpoint, key, { op: 'chunk', id, data: imageChunkBase64(bytes) });
                }
                return await imagePost(endpoint, key, { op: 'finish', id });
            } catch (error) {
                try { await imagePost(endpoint, key, { op: 'cancel', id }); }
                catch (_) { /* A completed or discarded upload has no temporary data to cancel. */ }
                throw error;
            }
        }

        function importBackgroundImage(input) {
            return importSelectedImage(input, 'background');
        }

        function importShutdownImage(input) {
            return importSelectedImage(input, 'shutdown');
        }

        async function importSelectedImage(input, kind) {
            var file = input.files && input.files[0];
            input.value = '';
            if (!file || imageActionBusy) return;
            var status = document.getElementById(kind + '_image_status');
            if (file.size === 0 || file.size > 16 * 1024 * 1024) {
                status.textContent = 'Choose an image of at most 16 MiB.';
                return;
            }
            setImageActionBusy(kind, true, 'Importing image…');
            var endpoint = kind === 'background' ? '/background-import' : '/shutdown-import';
            try {
                var result = await uploadImage(file, endpoint);
                if (typeof result.path !== 'string') throw new Error('Image import did not finish');
                document.getElementById(kind + '_image_path').value = result.path;
                updateSelectedImagePreview(kind);
                if (kind === 'background') refreshBackgroundPreview();
                setImageActionBusy(kind, false,
                    'Image imported. Select Apply to LCD to use it ' +
                    (kind === 'background' ? 'as the background.' : 'at shutdown.'));
            } catch (error) {
                setImageActionBusy(kind, false, 'Import failed: ' + error.message);
            }
        }

        function clearBackgroundImage() {
            if (imageActionBusy) return;
            document.getElementById('background_image_path').value = '';
            updateSelectedImagePreview('background');
            refreshBackgroundPreview();
            document.getElementById('background_image_status').textContent =
                'Background color selected. Select Apply to LCD to use it.';
        }

        async function testShutdownImage() {
            if (imageActionBusy) return;
            var path = document.getElementById('shutdown_image_path').value.trim();
            if (!path) {
                document.getElementById('shutdown_image_status').textContent = 'Select or import an image first.';
                return;
            }
            setImageActionBusy('shutdown', true, 'Sending image to LCD…');
            try {
                var key = await imageActionKey();
                var rotation = Number(document.getElementById('display_orientation').value);
                var result = await imagePost('/shutdown-test', key, { path: path, rotation: rotation });
                if (!result.shown) throw new Error('LCD did not accept the image');
                document.getElementById('shutdown_image_status').textContent = 'Showing on LCD for 5 seconds…';
                await new Promise(function (resolve) { setTimeout(resolve, 5200); });
                setImageActionBusy('shutdown', false, 'Preview complete. Normal dashboard is resuming.');
            } catch (error) {
                setImageActionBusy('shutdown', false, 'LCD test failed: ' + error.message);
            }
        }
