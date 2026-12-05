        // ===== COOLERCONTROL CONTEXT =====
        const isInCoolerControl = window.parent !== window;

        function normalizePluginConfigPayload(raw) {
            const payload = typeof raw === 'string' ? JSON.parse(raw) : raw;
            const config = payload?.config ?? payload?.body ?? payload;
            if (!config || typeof config !== 'object' || Array.isArray(config))
                throw new Error('Invalid settings response');
            return config;
        }

        function waitForParentMessage(request, responseType, timeoutMs, timeoutValue) {
            return new Promise((resolve, reject) => {
                function handler(event) {
                    if (event.source !== window.parent || event.origin !== document.location.origin) return;
                    if (!event.data || event.data.type !== responseType) return;
                    window.removeEventListener('message', handler);
                    clearTimeout(timer);
                    resolve(event.data.body);
                }

                const timer = setTimeout(() => {
                    window.removeEventListener('message', handler);
                    if (timeoutValue instanceof Error) reject(timeoutValue);
                    else resolve(timeoutValue);
                }, timeoutMs);
                window.addEventListener('message', handler);

                try {
                    window.parent.postMessage(request, document.location.origin);
                } catch (error) {
                    window.removeEventListener('message', handler);
                    clearTimeout(timer);
                    reject(error);
                }
            });
        }

        async function ccGetPluginConfig() {
            if (isInCoolerControl) {
                const result = await waitForParentMessage({ type: 'loadConfig' }, 'config', 3000,
                    new Error('Config load timeout'));
                return normalizePluginConfigPayload(result);
            }

            const saved = localStorage.getItem('coolerdash_config');
            return saved === null ? {} : normalizePluginConfigPayload(saved);
        }

        async function ccSavePluginConfig(config, token = '') {
            if (!token) {
                // Keep a pending token until the daemon moves it to credentials.json.
                var current = await ccGetPluginConfig();
                token = current.daemon?.access_token;
            }
            if (typeof token === 'string' && token && token !== '***') {
                config.daemon.access_token = token;
            }

            if (isInCoolerControl) {
                // The SDK resolves its save promise even when the host reports failure.
                var result = await waitForParentMessage(
                    { type: 'saveConfig', body: config },
                    'configSaved',
                    5000,
                    new Error('Save timeout')
                );
                if (!result) throw new Error('Config save failed');
                return result;
            }

            localStorage.setItem('coolerdash_config', JSON.stringify(config));
            return config;
        }

        async function ccRestartPlugin() {
            if (isInCoolerControl) {
                return waitForParentMessage(
                    { type: 'restartPlugin' },
                    'pluginRestarted',
                    30000,
                    false
                );
            }

            return true;
        }

        function ccRunPluginScript(mainFunction) {
            if (isInCoolerControl && typeof runPluginScript === 'function') {
                return runPluginScript(mainFunction);
            }

            return mainFunction();
        }

        async function ccGetContext() {
            if (isInCoolerControl && typeof getContext === 'function') {
                return getContext();
            }

            return { mode: isInCoolerControl ? 'full_page' : 'modal' };
        }

        let configuredApiToken = '';

        function apiConnection() {
            return {
                address: document.getElementById('daemon_address').value.trim() || FACTORY_DEFAULTS.daemon.address,
                token: document.getElementById('daemon_access_token').value.trim() || configuredApiToken
            };
        }

        async function fetchCoolerControl(path, { address, token }) {
            const response = await fetch(address.replace(/\/+$/, '') + path, { headers: makeAuthHeaders(token) });
            if (!response.ok) throw new Error('CoolerControl HTTP ' + response.status);
            return response.json();
        }

        async function ccGetDevices(connection, refresh = false) {
            if (!isInCoolerControl) return fetchCoolerControl('/devices', connection);
            if (typeof getDevices === 'function') return getDevices(refresh);
            return waitForParentMessage({ type: 'devices' }, 'devices', 3000, new Error('Device request timed out'));
        }

        async function ccGetStatus(connection) {
            if (!isInCoolerControl) return fetchCoolerControl('/status', connection);
            if (typeof getStatus === 'function') return getStatus(true);
            return waitForParentMessage({ type: 'status' }, 'status', 3000, new Error('Status request timed out'));
        }

        // ===== AUTH HEADER HELPER =====
        function makeAuthHeaders(token) {
            var t = (token || '').trim();
            if (t && t !== '***') return { 'Authorization': 'Bearer ' + t };
            return {};
        }

        // Normalize getDevices() return value: cc-plugin-lib returns an Array directly,
        // while REST-shaped responses use { devices: [...] }.
        function normalizeDevices(raw) {
            if (!raw) return [];
            if (Array.isArray(raw)) return raw;
            if (Array.isArray(raw.devices)) return raw.devices;
            return [];
        }

        // Normalize getStatus() return value: cc-plugin-lib returns a Map, the REST API
        // returns { devices: [...] }. Both come back as the REST shape so callers read one.
        function normalizeStatus(raw) {
            if (!raw) return [];
            if (Array.isArray(raw)) return raw;
            if (raw instanceof Map) return statusFromMap(raw);
            if (Array.isArray(raw.devices)) return raw.devices;
            return [];
        }

        // cc-plugin-lib's getStatus() yields Map<uid, Map<name, {temp,rpm,duty,freq,watts}>>,
        // where every value is a preformatted string. The inner Map holds its entries in
        // internal slots, so it cannot be spread or Object.assign'd; it has to be walked.
        function statusFromMap(raw) {
            var devices = [];
            raw.forEach(function(sensors, uid) {
                var temps = [];
                var channels = [];
                if (sensors instanceof Map) {
                    sensors.forEach(function(values, name) {
                        if (values.temp !== undefined) {
                            temps.push({ name: name, temp: parseFloat(values.temp) });
                        }
                        var channel = { name: name };
                        var found = false;
                        ['rpm', 'duty', 'watts', 'freq'].forEach(function(field) {
                            if (values[field] === undefined) return;
                            channel[field] = parseFloat(values[field]);
                            found = true;
                        });
                        if (found) channels.push(channel);
                    });
                }
                devices.push({ uid: uid, status_history: [{ temps: temps, channels: channels }] });
            });
            return devices;
        }

        async function pluginFetchWithTimeout(path, options, message, timeoutMs = 6000) {
            let timeout;
            try {
                return await Promise.race([
                    pluginFetch(path, options),
                    new Promise((_, reject) => {
                        timeout = setTimeout(() => reject(new Error(message)), timeoutMs);
                    })
                ]);
            } finally {
                clearTimeout(timeout);
            }
        }
