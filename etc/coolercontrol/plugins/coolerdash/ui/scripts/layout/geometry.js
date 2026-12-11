            function pointAt(event) {
                const box = byId('targets').getBoundingClientRect();
                return {
                    x: Math.round((event.clientX - box.left) * grid / box.width),
                    y: Math.round((event.clientY - box.top) * grid / box.height)
                };
            }

            function moveElement(element, origin, dx, dy, resize) {
                const previous = resize && element === origin ? { ...origin } : origin;
                if (resize) {
                    element.w = clamp(origin.w + dx, 20, grid - origin.x);
                    element.h = clamp(origin.h + dy, 20, grid - origin.y);
                    scaleWidgetFont(element, previous);
                } else {
                    element.x = clamp(origin.x + dx, 0, grid - origin.w);
                    element.y = clamp(origin.y + dy, 0, grid - origin.h);
                }
            }

            function scaleWidgetFont(element, origin) {
                if (!typing(element.type) || !origin.size) return;
                const widthRatio = element.w / origin.w;
                const heightRatio = element.h / origin.h;
                const ratio = widthRatio === 1 ? heightRatio :
                    heightRatio === 1 ? widthRatio : Math.min(widthRatio, heightRatio);
                element.size = clamp(Math.round(origin.size * ratio), 8, 120);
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
                scaleWidgetFont(element, origin);
            }

            const snapTargets = byId('targets');
            const snapControl = byId('snap');

            function alignmentPoints(box, area) {
                const angle = (box.rotation || 0) * Math.PI / 180;
                const cos = Math.abs(Math.cos(angle)), sin = Math.abs(Math.sin(angle));
                const rx = (box.w * cos + box.h * sin * area.height / area.width) / 2;
                const ry = (box.h * cos + box.w * sin * area.width / area.height) / 2;
                const x = box.x + box.w / 2, y = box.y + box.h / 2;
                return { x: [x - rx, x, x + rx], y: [y - ry, y, y + ry] };
            }

            function findSnap(points, guides, tolerance, minimum, maximum) {
                let best;
                for (const guide of guides) {
                    for (const point of points) {
                        const distance = guide - point;
                        if (Math.abs(distance) <= tolerance && distance >= minimum && distance <= maximum &&
                            (!best || Math.abs(distance) < Math.abs(best.distance)))
                            best = { guide, distance };
                    }
                }
                return best;
            }

            function setSnapGuide(axis, position) {
                snapTargets.style.setProperty('--snap-' + axis + '-guide', position === undefined ? '' : '""');
                snapTargets.style.setProperty('--snap-' + axis, position === undefined ? '' : position / 10 + '%');
            }

            function snapWidget(element, { area, guides }) {
                const points = alignmentPoints(element, area);
                const x = findSnap(points.x, guides.x, 6 * grid / area.width, -element.x, grid - element.w - element.x);
                const y = findSnap(points.y, guides.y, 6 * grid / area.height, -element.y, grid - element.h - element.y);
                if (x) element.x += Math.round(x.distance);
                if (y) element.y += Math.round(y.distance);
                setSnapGuide('x', x?.guide);
                setSnapGuide('y', y?.guide);
            }

            screen.addEventListener('pointerdown', event => {
                const target = event.target.closest('[data-widget]');
                if (automatic() || drag || event.button !== 0 || !target) return;
                const previous = snapTargets.querySelector('.selected');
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
                drag.guides = { x: [0, grid / 2, grid], y: [0, grid / 2, grid] };
                if (!drag.rotate && !drag.resize) {
                    screenElements().forEach((element, index) => {
                        if (index === selected) return;
                        const points = alignmentPoints(element, area);
                        drag.guides.x.push(...points.x);
                        drag.guides.y.push(...points.y);
                    });
                }
                ++previewGeneration;
                clearTimeout(previewTimer);
                screen.setPointerCapture(event.pointerId);
                if (previous !== target) {
                    if (previous) selectTarget(previous, false);
                    selectTarget(target, true);
                }
                showCoordinates(origin);
                event.preventDefault();
            });
            window.addEventListener('pointermove', event => {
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
                    if (!drag.resize && snapControl.checked)
                        snapWidget(widget(), drag);
                }
                positionTarget(screen.querySelector('.selected'), widget());
                showCoordinates(widget());
                scheduleDragPreview();
            });
            function endDrag(event) {
                if (drag?.pointer !== event.pointerId) return;
                if (event.type !== 'pointerup') Object.assign(widget(), drag.origin);
                drag = null;
                setSnapGuide('x');
                setSnapGuide('y');
                update();
                screen.querySelector('.selected')?.focus({ preventScroll: true });
            }
            for (const event of ['pointerup', 'pointercancel'])
                window.addEventListener(event, endDrag);
            screen.addEventListener('lostpointercapture', event => {
                if (!event.buttons) endDrag(event);
            });
