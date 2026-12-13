        // ===== SENSOR DISCOVERY =====
        let sensorDiscoveryGeneration = 0;
        const channelReadings = [['rpm', 'RPM'], ['duty', 'Duty'], ['watts', 'Watts'], ['freq', 'Freq']];

        function setSensorDiscoveryStatus(state, message) {
            const status = document.getElementById('sensor-discovery-status');
            const refresh = document.getElementById('sensor-discovery-refresh');
            status.hidden = false;
            status.dataset.state = state;
            document.getElementById('sensor-discovery-message').textContent = message;
            refresh.disabled = state === 'loading';
            refresh.textContent = state === 'error' || state === 'warn' ? 'Retry discovery' : 'Refresh';
        }

        async function discoverSensors(connection, devicesRequest) {
            const generation = ++sensorDiscoveryGeneration;
            setSensorDiscoveryStatus('loading', 'Discovering sensors…');
            try {
                const [devices, status] = await Promise.all([devicesRequest, ccGetStatus(connection)]);
                if (generation !== sensorDiscoveryGeneration) return;
                const names = new Map(normalizeDevices(devices).map(device => [device.uid, device.name]));
                const sensors = [];
                for (const device of normalizeStatus(status)) {
                    const uid = device.uid;
                    if (!uid) continue;
                    const deviceName = names.get(uid) || uid;
                    const latest = Array.isArray(device.status_history) && device.status_history.at(-1);
                    if (!latest) continue;

                    const add = (name, category) => sensors.push({
                        id: uid + ':' + name, label: deviceName + ' — ' + name,
                        device: deviceName, name, category
                    });
                    for (const { name, temp } of latest.temps || []) {
                        if (typeof temp === 'number' && temp > -50 && temp < 200) add(name, 'temp');
                    }
                    for (const channel of latest.channels || []) {
                        for (const [category, label] of channelReadings) {
                            if (channel[category] !== undefined) add(channel.name + ' ' + label, category);
                        }
                    }
                }

                discoveredSensors = sensors;
                updateSensorSlotOptions();
                customLayouts.refreshSensorOptions();
                layoutTuning.sync();
                renderSensorConfigs({ sensors: currentSensorConfig }, true);
                if (sensors.length === 0) {
                    setSensorDiscoveryStatus('warn', 'CoolerControl returned no additional sensor readings. Standard sensors are still available.');
                } else {
                    setSensorDiscoveryStatus('ok', sensors.length + ' sensors discovered from CoolerControl.');
                }
            } catch (error) {
                if (generation !== sensorDiscoveryGeneration) return;
                console.warn('Sensor discovery failed:', error);
                setSensorDiscoveryStatus('error', 'Sensor discovery failed. Check the CoolerControl connection and try again.');
            }
        }

        function retrySensorDiscovery() {
            const connection = apiConnection();
            return discoverSensors(connection, ccGetDevices(connection, true));
        }

        function updateSensorSlotOptions() {
            const byDevice = new Map();
            for (const sensor of discoveredSensors) {
                if (!byDevice.has(sensor.device)) byDevice.set(sensor.device, []);
                byDevice.get(sensor.device).push(sensor);
            }
            for (const sensors of byDevice.values())
                sensors.sort((a, b) => a.name.localeCompare(b.name));

            for (const select of document.querySelectorAll('.sensor-slot-select')) {
                const selected = select.value;
                // Keep the first optgroup with the built-in choices.
                for (const group of [...select.querySelectorAll('optgroup')].slice(1)) group.remove();
                for (const option of select.querySelectorAll(':scope > option')) option.remove();
                for (const [name, sensors] of byDevice) {
                    const group = document.createElement('optgroup');
                    group.label = name;
                    group.append(...sensors.map(sensor => new Option(sensor.name, sensor.id)));
                    select.append(group);
                }
                if (selected) setSensorSlotValue(select, selected);
            }
            updateSensorSlotLabels(document.getElementById('display_mode').value);
        }

        function setSensorSlotValue(select, value) {
            if (value && !Array.from(select.options).some(option => option.value === value)) {
                select.prepend(new Option(value.slice(value.indexOf(':') + 1), value));
            }
            select.value = value;
        }

        const sensorRanges = [
            [/RPM|rpm/, [500, 1000, 1500, 3000]],
            [/Duty|duty/, [25, 50, 75, 100]],
            [/Watts|watts/, [50, 100, 200, 500]],
            [/Freq|freq/, [1000, 2000, 3000, 6000]],
        ];
        const standardSensorNames = { cpu: 'CPU', gpu: 'GPU', liquid: 'Liquid' };

        function getDefaultSensorConfig(sensorId) {
            const standard = FACTORY_DEFAULTS.sensors;
            if (Object.hasOwn(standard, sensorId)) return cloneConfig(standard[sensorId]);

            const defaults = cloneConfig(standard.gpu);
            const range = sensorRanges.find(([pattern]) => pattern.test(sensorId))?.[1];
            if (range) [defaults.threshold_1, defaults.threshold_2, defaults.threshold_3, defaults.max_scale] = range;
            return defaults;
        }

        function getSensorDisplayName(sensorId) {
            if (Object.hasOwn(standardSensorNames, sensorId)) return standardSensorNames[sensorId];
            return discoveredSensors.find(sensor => sensor.id === sensorId)?.label ?? sensorId;
        }

        function sensorElementKey(sensorId) {
            return sensorId.replace(/[^a-zA-Z0-9]/g, char => '_' + char.charCodeAt(0).toString(16) + '_');
        }
