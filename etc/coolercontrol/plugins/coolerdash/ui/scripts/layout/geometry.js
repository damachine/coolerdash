            function pointAt(event) {
                const box = byId('targets').getBoundingClientRect();
                return {
                    x: Math.round((event.clientX - box.left) * grid / box.width),
                    y: Math.round((event.clientY - box.top) * grid / box.height)
                };
            }

            function moveElement(element, origin, dx, dy) {
                element.x = clamp(origin.x + dx, 0, grid - origin.w);
                element.y = clamp(origin.y + dy, 0, grid - origin.h);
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

            const resizeHandles = {
                n: [0, -1], ne: [1, -1], e: [1, 0], se: [1, 1],
                s: [0, 1], sw: [-1, 1], w: [-1, 0], nw: [-1, -1]
            };

            function resizeWidget(element, origin, dx, dy, handle, area) {
                const [horizontal, vertical] = resizeHandles[handle];
                const angle = area ? (origin.rotation || 0) * Math.PI / 180 : 0;
                const cos = Math.cos(angle), sin = Math.sin(angle);
                const aspect = area ? area.height / area.width : 1;
                const localX = dx * cos + dy * aspect * sin;
                const localY = dy * cos - dx / aspect * sin;
                const maxWidth = angle ? grid : (horizontal < 0 ? origin.x + origin.w : grid - origin.x);
                const maxHeight = angle ? grid : (vertical < 0 ? origin.y + origin.h : grid - origin.y);
                const w = clamp(Math.round(origin.w + horizontal * localX), 20, maxWidth);
                const h = clamp(Math.round(origin.h + vertical * localY), 20, maxHeight);
                // Move the center with the dragged edges to keep the opposite side anchored.
                const dw = w - origin.w, dh = h - origin.h;
                const centerX = (horizontal * cos * dw - vertical * sin * dh * aspect) / 2;
                const centerY = (vertical * cos * dh + horizontal * sin * dw / aspect) / 2;
                const x = clamp(Math.round(origin.x + centerX - dw / 2), 0, grid - w);
                const y = clamp(Math.round(origin.y + centerY - dh / 2), 0, grid - h);
                Object.assign(element, { x, y, w, h });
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
                    resize: event.target.dataset.resize };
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
                } else if (drag.resize) {
                    resizeWidget(widget(), drag.origin, dx, dy, drag.resize, drag.area);
                } else {
                    moveElement(widget(), drag.origin, dx, dy);
                    if (snapControl.checked) snapWidget(widget(), drag);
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
