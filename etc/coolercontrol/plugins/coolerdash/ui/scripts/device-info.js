        function splitPatternList(patternList) {
            if (!patternList) return [];
            return String(patternList)
                .split(/[\n,;]+/)
                .map(function(item) { return item.trim().toLowerCase(); })
                .filter(function(item) { return item.length > 0; });
        }

        function ciContains(haystack, needle) {
            if (!needle) return false;
            return String(haystack || '').toLowerCase().indexOf(String(needle).toLowerCase()) !== -1;
        }

        function getDetectionSettings(config) {
            var section = (config && config.device_detection) || {};
            return {
                mode: section.mode || 'strict',
                allowlist: splitPatternList(section.allowlist || ''),
                blocklist: splitPatternList(section.blocklist || '')
            };
        }

        function candidateMatchesPatterns(candidate, patterns) {
            if (!patterns || patterns.length === 0) return false;
            var name = (candidate.name || '').toLowerCase();
            var type = String(candidate.d_type || candidate.type || '').toLowerCase();
            var uid = String(candidate.uid || '').toLowerCase();
            for (var i = 0; i < patterns.length; i++) {
                var pattern = patterns[i];
                if (name.indexOf(pattern) !== -1 || type.indexOf(pattern) !== -1 || uid.indexOf(pattern) !== -1) {
                    return true;
                }
            }
            return false;
        }

        function looksLikeMainboardCandidate(name) {
            var lowered = String(name || '').toLowerCase();
            var markers = ['mainboard', 'motherboard', 'chipset', 'vrm', 'z690', 'z790', 'b650', 'b660', 'x670', 'x870', 'x570', 'b550'];
            for (var i = 0; i < markers.length; i++) {
                if (lowered.indexOf(markers[i]) !== -1) return true;
            }
            return false;
        }

        function getDeviceChannels(device) {
            var channels = device && device.info && device.info.channels;
            if (channels instanceof Map) return Object.fromEntries(channels);
            return channels || {};
        }

        function findDeviceLcd(device) {
            var channels = getDeviceChannels(device);
            var names = new Set(['lcd', 'display', 'screen', ...Object.keys(channels)]);
            var fallback = '';
            for (var name of names) {
                var info = channels[name]?.lcd_info;
                if (!(info?.screen_width > 0)) continue;
                if (info.screen_height > 0) return { name: name, info: info };
                if (!fallback) fallback = name;
            }
            return { name: fallback || 'lcd', info: null };
        }

        function scoreDetectedDevice(device, detectionSettings) {
            if (!device || !device.uid) return -1000;
            var lcdInfo = findDeviceLcd(device).info;

            if (candidateMatchesPatterns(device, detectionSettings.blocklist)) return -1000;
            if (candidateMatchesPatterns(device, detectionSettings.allowlist)) {
                return 1000 + ((lcdInfo ? (lcdInfo.screen_width || 0) * (lcdInfo.screen_height || 0) : 0));
            }

            var score = 0;
            var type = String(device.d_type || device.type || '');
            var name = String(device.name || '');

            // Device type: Liquidctl = AIO cooler driver, others penalised
            // ServicePlugin = software daemon (CC v4.3.0+), never LCD hardware
            if (type === 'Liquidctl') score += 30;
            else if (type === 'Hwmon' || type === 'CustomSensors' || type === 'CPU' || type === 'GPU' || type === 'ServicePlugin') score -= 40;
            else if (type) score += 8;

            // Capability signals (independent of brand): has an 'lcd' channel key
            var channels = getDeviceChannels(device);
            if (Object.prototype.hasOwnProperty.call(channels, 'lcd')) score += 30;

            // Has liquidctl firmware info → confirmed AIO cooler
            if (device.lc_info && device.lc_info.driver_type) score += 15;

            // Generic name hints only (no brand names)
            if (ciContains(name, 'lcd') || ciContains(name, 'display') ||
                ciContains(name, 'screen') || ciContains(name, 'aio')) {
                score += 12;
            }

            if (looksLikeMainboardCandidate(name)) score -= 80;

            // lcd_info dimensions (present after REST enrichment)
            if (lcdInfo) {
                score += 20; // has a real lcd_info → definitive LCD hardware
                if (lcdInfo.screen_width === lcdInfo.screen_height) score += 6;
                else score += 3;
                if (lcdInfo.screen_width >= 240 && lcdInfo.screen_height >= 240) score += 4;
            }

            if (detectionSettings.mode === 'relaxed') return Math.max(score, 0);
            if (detectionSettings.mode === 'balanced') return score >= 0 ? score : -1;
            if (looksLikeMainboardCandidate(name)) return -1;
            return score >= 20 ? score : -1;
        }

        function findBestDetectedDevice(devices, config) {
            var detectionSettings = getDetectionSettings(config);
            var best = null;
            var bestScore = -1001;
            for (var i = 0; i < devices.length; i++) {
                var score = scoreDetectedDevice(devices[i], detectionSettings);
                if (score > bestScore) {
                    bestScore = score;
                    best = devices[i];
                }
            }
            return (bestScore >= 0) ? best : null;
        }

        // ===== DEVICE DETECTION =====
        let deviceInfoGeneration = 0;

        async function fetchDeviceInfo(devicesRequest) {
            const generation = ++deviceInfoGeneration;
            var loadingEl = document.getElementById('device-loading');
            var contentEl = document.getElementById('device-panel-content');
            const displayStatus = document.getElementById('display_device_status');

            loadingEl.style.display = 'block';
            contentEl.style.display = 'none';
            displayStatus.textContent = 'Detecting LCD…';

            try {
                const devices = normalizeDevices(await devicesRequest);
                if (generation !== deviceInfoGeneration) return;

                // Read detection settings directly from DOM to avoid buildConfig() dependency.
                var modeEl = document.querySelector('[name="device_detection.mode"]');
                var allowEl = document.querySelector('[name="device_detection.allowlist"]');
                var blockEl = document.querySelector('[name="device_detection.blocklist"]');
                var detectionCfg = {
                    device_detection: {
                        mode: modeEl ? modeEl.value : 'strict',
                        allowlist: allowEl ? allowEl.value : '',
                        blocklist: blockEl ? blockEl.value : ''
                    }
                };
                var found = findBestDetectedDevice(devices, detectionCfg);

                loadingEl.style.display = 'none';

                if (found) {
                    var name = found.name || 'Unknown Device';
                    var uid = found.uid || '\u2014';
                    document.getElementById('device-name').textContent = name;
                    document.getElementById('device-uid').textContent = uid;

                    let cachedDeviceInfo = null;
                    if (isInCoolerControl && typeof pluginFetch === 'function') {
                        cachedDeviceInfo = await pluginFetchWithTimeout('/device-info', undefined,
                            'Device details timed out', 2000).catch(error => {
                            console.warn('Cached device details unavailable:', error);
                            return null;
                        });
                    }
                    if (generation !== deviceInfoGeneration) return;
                    if (!cachedDeviceInfo || cachedDeviceInfo.device_uid !== found.uid) {
                        cachedDeviceInfo = null;
                    }

                    if (cachedDeviceInfo && cachedDeviceInfo.device_name) {
                        name = cachedDeviceInfo.device_name;
                        document.getElementById('device-name').textContent = name;
                    }

                    var firmware = (found.lc_info && found.lc_info.firmware_version) ||
                        (cachedDeviceInfo && cachedDeviceInfo.firmware_version) || '\u2014';
                    document.getElementById('device-firmware').textContent = firmware;

                    var liquidctlVer = (found.info && found.info.driver_info && found.info.driver_info.version) || '\u2014';
                    document.getElementById('device-liquidctl').textContent = liquidctlVer;

                    var lcd = findDeviceLcd(found);
                    var lcdInfo = lcd.info;
                    var width = lcdInfo ? (lcdInfo.screen_width || 0) : 0;
                    var height = lcdInfo ? (lcdInfo.screen_height || 0) : 0;

                    // Prefer CoolerDash's cache before falling back to configured dimensions.
                    if (width === 0 || height === 0) {
                        width = (cachedDeviceInfo && cachedDeviceInfo.screen_width) || 0;
                        height = (cachedDeviceInfo && cachedDeviceInfo.screen_height) || 0;
                    }
                    if (width === 0 || height === 0) {
                        var cfgW = parseInt((document.querySelector('[name="display.width"]') || {}).value, 10) || 0;
                        var cfgH = parseInt((document.querySelector('[name="display.height"]') || {}).value, 10) || 0;
                        if (cfgW > 0 && cfgH > 0) { width = cfgW; height = cfgH; }
                    }

                    var resEl = document.getElementById('device-resolution');
                    if (width > 0 && height > 0) {
                        resEl.textContent = width + ' \u00D7 ' + height + ' px';
                    } else {
                        resEl.textContent = 'Not available';
                    }

                    document.getElementById('device-shape').textContent =
                        (cachedDeviceInfo && cachedDeviceInfo.display_shape) || 'Not available';
                    document.getElementById('device-profile').textContent =
                        (cachedDeviceInfo && cachedDeviceInfo.display_profile) || 'Not available';
                    document.getElementById('device-channel').textContent =
                        (cachedDeviceInfo && cachedDeviceInfo.lcd_channel) || lcd.name || 'lcd';
                    setModePreviewShape((cachedDeviceInfo && cachedDeviceInfo.display_shape) ||
                        ((width > 240 || height > 240) ? 'circular' : 'rectangular'));

                    document.getElementById('device-status').innerHTML =
                        '<span class="device-status connected"><span class="device-status-dot"></span> Connected</span>';
                    const backgroundNotice = cachedDeviceInfo && cachedDeviceInfo.background_notice;
                    displayStatus.textContent = backgroundNotice ? name + ' · ' + backgroundNotice : name;
                    contentEl.style.display = 'block';
                } else {
                    document.getElementById('device-name').textContent = '\u2014';
                    document.getElementById('device-uid').textContent = '\u2014';
                    document.getElementById('device-resolution').textContent = '\u2014';
                    document.getElementById('device-shape').textContent = '\u2014';
                    document.getElementById('device-profile').textContent = '\u2014';
                    document.getElementById('device-channel').textContent = '\u2014';
                    document.getElementById('device-firmware').textContent = '\u2014';
                    document.getElementById('device-liquidctl').textContent = '\u2014';
                    document.getElementById('device-status').innerHTML =
                        '<span class="device-status disconnected"><span class="device-status-dot"></span> No LCD device found</span>';
                    displayStatus.textContent = 'No LCD found. Check LCD detection in Settings.';
                    contentEl.style.display = 'block';
                }
            } catch (error) {
                if (generation !== deviceInfoGeneration) return;
                console.warn('Device detection failed:', error);
                loadingEl.style.display = 'none';
                var statusEl = document.getElementById('device-status');
                if (statusEl) statusEl.innerHTML =
                    '<span class="device-status error"><span class="device-status-dot"></span> Detection failed: ' + escapeHtml(error?.message || String(error)) + '</span>';
                displayStatus.textContent = 'LCD detection failed. See Settings for details.';
                contentEl.style.display = 'block';
            }
        }

        function refreshDeviceInfo() {
            return fetchDeviceInfo(ccGetDevices(apiConnection(), true)).then(refreshBackgroundPreview);
        }

        function parseReleaseVersion(value) {
            var match = String(value || '').match(/^v?(\d+(?:\.\d+){0,7})/i);
            if (!match) return null;
            return match[1].split('.').map(function(part) {
                return parseInt(part, 10);
            });
        }

        function compareReleaseVersions(left, right) {
            var leftParts = parseReleaseVersion(left);
            var rightParts = parseReleaseVersion(right);
            if (!leftParts || !rightParts) return null;
            var count = Math.max(leftParts.length, rightParts.length);
            for (var i = 0; i < count; i++) {
                var leftPart = leftParts[i] || 0;
                var rightPart = rightParts[i] || 0;
                if (leftPart !== rightPart) return leftPart < rightPart ? -1 : 1;
            }
            return 0;
        }

        function renderUpdateStatus(current, latest) {
            var el = document.getElementById('update-status');
            if (!el) return;

            var releasesUrl = 'https://github.com/damachine/coolerdash/releases';
            var latestTag = String(latest || '');
            if (!/^v?\d+(?:\.\d+){0,7}$/i.test(latestTag)) {
                el.innerHTML = '<a href="' + releasesUrl + '" target="_blank" rel="noopener noreferrer">Check releases</a>';
                return;
            }

            if (latestTag.charAt(0).toLowerCase() !== 'v') latestTag = 'v' + latestTag;
            var comparison = compareReleaseVersions(current, latestTag);
            var releaseUrl = releasesUrl + '/tag/' + encodeURIComponent(latestTag);
            if (comparison !== null && comparison < 0) {
                el.innerHTML = '<strong style="color:rgb(var(--warning))">' + escapeHtml(latestTag) + ' available</strong> &mdash; '
                    + '<a href="' + releaseUrl + '" target="_blank" rel="noopener noreferrer">View release</a>';
            } else {
                el.innerHTML = '<span style="color:rgb(var(--success))">' + escapeHtml(latestTag) + ' \u2713 up to date</span> &mdash; '
                    + '<a href="' + releaseUrl + '" target="_blank" rel="noopener noreferrer">Release</a>';
            }
        }

        async function loadCachedReleaseStatus() {
            if (typeof pluginFetch !== 'function') return null;
            var lastStatus = null;
            for (var attempt = 0; attempt < 10; attempt++) {
                var status = await pluginFetchWithTimeout('/status', undefined,
                    'Release status timed out', 2000).catch(() => null);
                if (status) {
                    lastStatus = status;
                    if (status.latest) return status;
                }
                if (attempt < 9) await new Promise(resolve => setTimeout(resolve, 750));
            }
            return lastStatus;
        }

        async function checkForUpdate() {
            const el = document.getElementById('update-status');
            const current = '{{VERSION}}';
            const releasesUrl = 'https://github.com/damachine/coolerdash/releases';
            try {
                if (isInCoolerControl) {
                    const cached = await loadCachedReleaseStatus();
                    if (cached?.platform) {
                        document.getElementById('runtime-platform').textContent = cached.platform;
                    }
                    if (cached?.latest) return renderUpdateStatus(cached.installed || current, cached.latest);
                } else {
                    const res = await fetch('https://api.github.com/repos/damachine/coolerdash/releases/latest', {
                        headers: { 'Accept': 'application/vnd.github+json', 'X-GitHub-Api-Version': '2022-11-28' }
                    });
                    if (!res.ok) throw new Error('HTTP ' + res.status);
                    const data = await res.json();
                    return renderUpdateStatus(current, data.tag_name);
                }
            } catch (error) {
                console.warn('Release status unavailable:', error);
            }
            el.innerHTML = '<a href="' + releasesUrl + '" target="_blank" rel="noopener noreferrer">Check releases</a>';
        }

        async function fetchSystemInfo(connection, devicesRequest) {
            checkForUpdate();
            try {
                // /health fetch isolated so a failure doesn't block the kernel lookup below.
                var healthFetched = false;
                if (!isInCoolerControl) {
                    try {
                        var health = await fetchCoolerControl('/health', connection);
                        var ccVersion = health.details?.version;
                        if (ccVersion) document.getElementById('sys-cc-version').textContent = ccVersion;
                        healthFetched = Boolean(ccVersion);
                    } catch (healthErr) {
                        console.warn('Health fetch failed:', healthErr);
                    }
                }

                // Use cc-plugin-lib to bypass the CoolerControl iframe sandbox.
                // CC version: device with drv_type='CoolerControl' carries driver_info.version = CC version.
                // Kernel version: device with drv_type='Kernel' carries driver_info.version.
                const devices = normalizeDevices(await devicesRequest);
                var kernel = '';
                var ccVer = '';
                for (var i = 0; i < devices.length; i++) {
                    var drvType = devices[i].info && devices[i].info.driver_info && devices[i].info.driver_info.drv_type;
                    var ver = devices[i].info && devices[i].info.driver_info && devices[i].info.driver_info.version;
                    if (drvType === 'Kernel' && ver && !kernel) {
                        kernel = ver;
                    }
                    if (drvType === 'CoolerControl' && ver && !ccVer) {
                        ccVer = ver;
                    }
                    if (kernel && ccVer) break;
                }
                if (kernel) {
                    document.getElementById('sys-kernel').textContent = kernel;
                }
                if (ccVer && !healthFetched) {
                    document.getElementById('sys-cc-version').textContent = ccVer;
                }
            } catch (error) {
                console.warn('System info fetch failed:', error);
            }
        }
