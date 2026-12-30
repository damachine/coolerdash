            const grid = 1000;
            const elementLimit = 24;
            const screenLimit = 5;
            const thresholdLimit = 3;
            const readingLimit = 1000000;
            const defaultDuration = 6;
            const fileLimit = screenLimit * 32 * 1024;
            const standard = { cpu: 'CPU Temperature', gpu: 'GPU Temperature', liquid: 'Liquid Temperature' };
            const channelLabels = { duty: 'Load / Duty', freq: 'Frequency', watts: 'Power', rpm: 'Fan / Pump Speed' };
            const sources = {
                ...standard, 'cpu-load': 'CPU Load', 'gpu-load': 'GPU Load',
                'cpu-power': 'CPU Power', 'gpu-power': 'GPU Power', power: 'CPU + GPU Power',
                'ram-used': 'RAM Used', 'ram-load': 'RAM Load', 'liquid-pump-duty': 'Liquid Pump Duty',
                'liquid-pump-rpm': 'Liquid Pump Speed'
            };
            const templateNames = {
                dual: 'Dual', split: 'Split', circle: 'Circle (Bars)',
                'circle-rings': 'Circle (Rings)', terminal: 'TTY (Terminal)'
            };
            const reservedNames = new Set(Object.values(templateNames).map(name => name.toLowerCase()));
            const widgetTypes = {
                value: { label: 'Sensor Value', font: true, source: true },
                text: { label: 'Text', font: true },
                clock: { label: 'Clock', font: true },
                date: { label: 'Date', font: true },
                image: { label: 'Image' }, icon: { label: 'Icon' },
                bar: { label: 'Bar', source: true, range: true },
                ring: { label: 'Ring', source: true, range: true },
                chart: { label: 'Sensor Chart', source: true, range: true },
                frame: { label: 'Frame' }
            };
            const icons = { chip: 'Chip', fan: 'Fan', droplet: 'Droplet', power: 'Power' };
            const imageId = value => typeof value === 'string' && value.length === 32 && /^[0-9a-f]{32}$/.test(value);
            const labels = Object.fromEntries(Object.entries(widgetTypes).map(([key, type]) => [key, type.label]));
            const textAlignments = { auto: 'Automatic', left: 'Left', center: 'Center', right: 'Right' };
            const ringFields = [
                { key: 'ring_thickness', title: 'Thickness at 240 px (0 = auto)', min: 0, max: 120, initial: 0 },
                { key: 'ring_start', title: 'Start angle from top (° clockwise)', min: 0, max: 359, initial: 0 },
                { key: 'ring_sweep', title: 'Arc length (°)', min: 1, max: 360, initial: 360 },
                { key: 'segments', title: 'Segments', min: 1, max: 24, initial: 1 }
            ];
            const chartLineWidth = { min: 0.5, max: 12, step: 'any', defaultValue: 2 };
            const encoder = new TextEncoder();
            const clamp = (value, low, high) => Math.max(low, Math.min(high, value));
            const integer = (value, low, high) => Number.isInteger(value) && value >= low && value <= high;
            const color = value => typeof value === 'string' && /^#[0-9a-f]{6}$/i.test(value);
            const string = (value, max) => typeof value === 'string' &&
                !/[\u0000-\u001f\u007f\uD800-\uDFFF]/u.test(value) && encoder.encode(value).length <= max;
            const bound = type => widgetTypes[type]?.source;
            const gauge = type => widgetTypes[type]?.range;
            const colorGauge = type => type === 'bar' || type === 'ring';
            const typing = type => widgetTypes[type]?.font;
            const portable = source => Object.hasOwn(sources, source);
            const dynamic = source => /^[^:]+:.+$/.test(source);
            const channelSource = source => !source || Object.hasOwn(standard, source) || dynamic(source);

            function cleanThresholds(input) {
                if (!Array.isArray(input) || input.length > thresholdLimit)
                    throw new Error('A widget can have up to three color thresholds.');
                let previous = -Infinity;
                return input.map(threshold => {
                    const value = threshold?.value;
                    if (!Number.isFinite(value) || Math.abs(value) > readingLimit)
                        throw new Error('Enter a threshold between −1,000,000 and 1,000,000.');
                    if (value <= previous)
                        throw new Error('Thresholds must be distinct and in ascending order.');
                    if (!color(threshold.color)) throw new Error('Invalid threshold color.');
                    previous = value;
                    return { value, color: threshold.color };
                });
            }

            function cleanElement(input) {
                if (!input || !Object.hasOwn(labels, input.type) ||
                    !integer(input.x, 0, grid) || !integer(input.y, 0, grid) ||
                    !integer(input.w, 20, grid - input.x) || !integer(input.h, 20, grid - input.y) ||
                    !color(input.color))
                    throw new Error('Invalid widget type, position, size, or color.');
                const { type, x, y, w, h } = input;
                const result = { type, x, y, w, h, color: input.color };
                if (input.rotation !== undefined) {
                    if (!integer(input.rotation, 0, 359))
                        throw new Error('Enter a rotation from 0 to 359 degrees.');
                    if (input.rotation) result.rotation = input.rotation;
                }
                if (type === 'image' && input.image !== undefined) {
                    if (!imageId(input.image)) throw new Error('Invalid local image reference.');
                    result.image = input.image;
                }
                if ((type === 'image' || type === 'ring') && input.opacity !== undefined) {
                    if (!Number.isFinite(input.opacity) || input.opacity < 0 || input.opacity > 1)
                        throw new Error('Opacity must be a number from 0 to 1.');
                    result.opacity = input.opacity;
                }
                if (type === 'icon') {
                    if (typeof input.icon !== 'string' || !Object.hasOwn(icons, input.icon))
                        throw new Error('Invalid icon.');
                    result.icon = input.icon;
                }
                if (input.column !== undefined) {
                    if (!integer(input.column, type === 'frame' ? -1 : 0, 1))
                        throw new Error('Invalid widget column.');
                    result.column = input.column;
                }
                if (input.grow !== undefined) {
                    if (typeof input.grow !== 'boolean') throw new Error('Invalid widget height setting.');
                    if (input.grow) result.grow = true;
                }
                if (type === 'frame' && input.fill_opacity !== undefined) {
                    if (!Number.isFinite(input.fill_opacity) || input.fill_opacity < 0 || input.fill_opacity > 1)
                        throw new Error('Fill opacity must be a number from 0 to 1.');
                    if (input.fill_opacity > 0) result.fill_opacity = input.fill_opacity;
                }
                if (typing(type)) {
                    if ((input.size !== 0 && !integer(input.size, 8, 120)) || !isFontFamily(input.font))
                        throw new Error('Invalid widget font or size.');
                    Object.assign(result, { size: input.size, font: input.font.trim() });
                    if (input.weight !== undefined && input.weight !== 'normal' && input.weight !== 'bold')
                        throw new Error('Invalid font weight.');
                    if (input.weight === 'bold') result.weight = input.weight;
                    if (input.align !== undefined) {
                        if (typeof input.align !== 'string' || !Object.hasOwn(textAlignments, input.align))
                            throw new Error('Invalid text alignment.');
                        if (input.align !== 'auto') result.align = input.align;
                    }
                    if (type === 'text' || type === 'value') {
                        if (!string(input.text, 96)) throw new Error('Invalid widget text.');
                        result.text = input.text;
                    }
                }
                if (bound(type)) {
                    if (!string(input.source, 255) ||
                        (input.source && !portable(input.source) && !dynamic(input.source)))
                        throw new Error('Invalid sensor source.');
                    result.source = input.source;
                    if (input.channel !== undefined && input.channel !== '') {
                        if (!Object.hasOwn(channelLabels, input.channel) || !channelSource(input.source))
                            throw new Error('Invalid sensor channel.');
                        result.channel = input.channel;
                    }
                }
                if (gauge(type)) {
                    if (!Number.isFinite(input.min) || !Number.isFinite(input.max) ||
                        input.min < -1000000 || input.max > 1000000 || input.min >= input.max)
                        throw new Error('Set a maximum greater than the minimum.');
                    Object.assign(result, { min: input.min, max: input.max });
                }
                if (type === 'chart' && input.line_width !== undefined) {
                    const { min, max } = chartLineWidth;
                    if (!Number.isFinite(input.line_width) || input.line_width < min || input.line_width > max)
                        throw new Error(`Line thickness must be between ${min} and ${max} px.`);
                    result.line_width = input.line_width;
                }
                if (bound(type) && input.thresholds !== undefined) {
                    const thresholds = cleanThresholds(input.thresholds);
                    if (thresholds.length) result.thresholds = thresholds;
                }
                if (type === 'bar') {
                    if (!integer(input.segments, 1, 24)) throw new Error('Invalid number of bar segments.');
                    result.segments = input.segments;
                }
                if (type === 'ring') {
                    for (const { key, title, min, max, initial } of ringFields) {
                        const value = input[key] === undefined ? initial : input[key];
                        if (!integer(value, min, max))
                            throw new Error(title + ' requires a whole number from ' + min + ' to ' + max + '.');
                        result[key] = value;
                    }
                }
                return result;
            }

            function cleanLayout(input) {
                if (!input || ![1, 2].includes(input.version) || !string(input.name, 64) ||
                    !input.name.trim() || !color(input.background))
                    throw new Error('Expected a layout with version 1 or 2, a name and a background color.');
                const screens = input.version === 1 ? [{
                    elements: input.elements, duration: input.duration, arrangement: input.arrangement
                }] : input.screens;
                const fallbackDuration = input.version === 1 || input.switch_interval === undefined
                    ? defaultDuration : input.switch_interval;
                if (!Array.isArray(screens) || !integer(screens.length, 1, screenLimit))
                    throw new Error('A layout needs one to ' + screenLimit + ' screens.');
                if (!integer(fallbackDuration, 1, 60))
                    throw new Error('Set the screen duration to 1–60 seconds.');
                return {
                    version: 2, name: input.name.trim(), background: input.background,
                    screens: screens.map(screen => {
                        if (!Array.isArray(screen?.elements) || screen.elements.length > elementLimit)
                            throw new Error('Each screen can contain up to 24 widgets.');
                        const duration = screen.duration === undefined ? fallbackDuration : screen.duration;
                        if (!integer(duration, 1, 60))
                            throw new Error('Set the screen duration to 1–60 seconds.');
                        const { arrangement } = screen;
                        if (arrangement !== undefined && !['free', 'square', 'columns'].includes(arrangement))
                            throw new Error('Invalid screen arrangement.');
                        return { duration, elements: screen.elements.map(cleanElement),
                            ...(arrangement && arrangement !== 'free' ? { arrangement } : {}) };
                    })
                };
            }

            function serializeLayout(layout) {
                const { screens, ...details } = layout;
                return screens.length === 1 && screens[0].duration === defaultDuration && !screens[0].arrangement
                    ? { ...details, version: 1, elements: screens[0].elements }
                    : { ...details, screens };
            }

            function make(type, x, y, w, h, settings) {
                const element = { type, x, y, w, h, color: '#e9f1ff' };
                if (typing(type)) Object.assign(element, { size: 0, font: FACTORY_DEFAULTS.font.face });
                if (type === 'value' || type === 'text') element.text = type === 'text' ? 'Text' : '';
                if (type === 'icon') element.icon = 'chip';
                if (bound(type)) element.source = 'cpu';
                if (gauge(type)) Object.assign(element, { min: 0, max: 100, color: '#64dacc' });
                if (type === 'bar') element.segments = 1;
                if (type === 'ring')
                    for (const { key, initial } of ringFields) element[key] = initial;
                return Object.assign(element, settings);
            }
