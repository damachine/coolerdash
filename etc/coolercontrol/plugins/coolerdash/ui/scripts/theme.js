        let themeRefreshStarted = false;
        const themeOrigin = window.location.origin;

        // Register before the SDK so only its initial palette reply affects its request counter.
        window.addEventListener('message', event => {
            if (!themeRefreshStarted || !event.isTrusted || event.source !== window.parent ||
                event.origin !== themeOrigin || event.data?.type !== 'customStyle') return;
            event.stopImmediatePropagation();
            const style = document.documentElement.style;
            for (const [name, value] of Object.entries(event.data.body ?? {})) {
                if (/^--colors-[a-z-]+$/.test(name) && typeof value === 'string' &&
                    style.getPropertyValue(name) !== value) style.setProperty(name, value);
            }
        });

        function setupThemeSync() {
            if (!isInCoolerControl) return;
            themeRefreshStarted = true;
            const refresh = () => window.parent.postMessage({ type: 'customStyle' }, themeOrigin);
            let timer;
            function syncWhileVisible() {
                clearInterval(timer);
                if (document.hidden) return;
                refresh();
                timer = setInterval(refresh, 5000);
            }
            document.addEventListener('visibilitychange', syncWhileVisible);
            window.addEventListener('focus', () => {
                if (!document.hidden) refresh();
            });
            syncWhileVisible();
        }
