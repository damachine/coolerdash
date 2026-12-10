        function setupAccentContrast() {
            if (CSS.supports('color', 'contrast-color(black)')) return;
            const root = document.documentElement;
            const update = () => {
                const channels = getComputedStyle(root).getPropertyValue('--accent').trim().split(/\s+/).map(Number);
                if (channels.length !== 3 || channels.some(value => !Number.isFinite(value))) return;
                const [r, g, b] = channels.map(value => {
                    const srgb = value / 255;
                    return srgb <= 0.04045 ? srgb / 12.92 : ((srgb + 0.055) / 1.055) ** 2.4;
                });
                const luminance = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                const text = luminance > 0.179 ? 'black' : 'white';
                if (root.style.getPropertyValue('--action-text') !== text)
                    root.style.setProperty('--action-text', text);
            };
            update();
            new MutationObserver(update).observe(root, { attributes: true, attributeFilter: ['style'] });
        }

        // ===== INITIALIZATION =====
        setupAccentContrast();
        setupSettingHelp();
        ccRunPluginScript(async function() {
            try {
                var ctx = await ccGetContext();
                if (ctx.mode === 'modal') {
                    document.body.style.maxWidth = '600px';
                    document.body.style.margin = '0 auto';
                }

                DEFAULT_CONFIG = await loadDefaultConfig();
                var config = await ccGetPluginConfig();

                if (!config || Object.keys(config).length === 0) {
                    config = cloneConfig(DEFAULT_CONFIG);
                } else {
                    config = mergeConfigWithDefaults(config, DEFAULT_CONFIG || FACTORY_DEFAULTS);
                }

                populateForm(config);
                settingsReady = true;
                setupThemeSync();
                document.getElementById('apply_config').disabled = false;
                document.getElementById('restore_defaults').disabled = false;
                setConfigActionStatus('');
                loadSystemFonts();

                configuredApiToken = config.daemon?.access_token || '';
                const connection = apiConnection();
                const devices = ccGetDevices(connection);
                fetchDeviceInfo(devices);
                fetchSystemInfo(connection, devices);
                discoverSensors(connection, devices);
            } catch (error) {
                console.error("Init failed:", error);
                setConfigActionStatus('Could not load settings. Reload this page to try again.');
            }
        });
