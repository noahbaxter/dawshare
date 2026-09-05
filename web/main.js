import { getParameterNormalized, setParameterNormalized, onParameterChange, parameterDragStarted, parameterDragEnded, getNativeFunction } from './lib/juce-bridge.js';
import { initUpdateChecker } from './lib/update-checker.js';

const gainSlider = document.getElementById('gain-slider');
const gainValue = document.getElementById('gain-value');

function formatGainDb(normalized) {
    if (normalized <= 0) return '-inf dB';
    const db = 20 * Math.log10(normalized * 2);
    return `${db >= 0 ? '+' : ''}${db.toFixed(1)} dB`;
}

function updateDisplay() {
    const norm = getParameterNormalized('gain');
    gainSlider.value = norm;
    gainValue.textContent = formatGainDb(norm);
}

gainSlider.addEventListener('mousedown', () => parameterDragStarted('gain'));
gainSlider.addEventListener('mouseup', () => parameterDragEnded('gain'));
gainSlider.addEventListener('touchstart', () => parameterDragStarted('gain'));
gainSlider.addEventListener('touchend', () => parameterDragEnded('gain'));

gainSlider.addEventListener('input', () => {
    const norm = parseFloat(gainSlider.value);
    setParameterNormalized('gain', norm);
    gainValue.textContent = formatGainDb(norm);
});

onParameterChange('gain', updateDisplay);
updateDisplay();

// ---------------------------------------------------------------------------
// Streaming
// ---------------------------------------------------------------------------

const goLiveBtn = document.getElementById('go-live');
const shareRow = document.getElementById('share');
const shareUrl = document.getElementById('share-url');
const copyBtn = document.getElementById('copy');
const statusText = document.getElementById('status-text');
const dot = document.getElementById('dot');
const controlPlane = document.getElementById('control-plane');
const bitrate = document.getElementById('bitrate');
const diag = document.getElementById('diag');

let live = false;
let pollTimer = null;

const native = name => {
    try { return getNativeFunction(name); } catch { return null; }
};

async function refreshStatus() {
    const fn = native('streamStatus');
    if (!fn) return;

    const s = await fn();
    const state = s.state || 'Offline';

    statusText.textContent = s.error ? s.error : state;
    dot.className = 'dot' + (state === 'Live' ? ' live' : (state === 'Failed' ? ' bad' : ''));

    live = state !== 'Offline' && state !== 'Failed';
    goLiveBtn.textContent = live ? 'Stop' : 'Go Live';
    goLiveBtn.classList.toggle('is-live', live);

    if (s.shareUrl) {
        shareUrl.value = s.shareUrl;
        shareRow.hidden = false;
    } else {
        shareRow.hidden = true;
    }

    // Dropped blocks are invisible from the sending side otherwise: without
    // this you cannot tell a listener's complaint from their own connection.
    diag.textContent = `${s.listeners || 0} listening · ${s.dropped || 0} dropped`;

    if (state === 'Failed') stopPolling();
}

function startPolling() {
    if (!pollTimer) pollTimer = setInterval(refreshStatus, 1000);
}

function stopPolling() {
    if (pollTimer) { clearInterval(pollTimer); pollTimer = null; }
}

goLiveBtn.addEventListener('click', async () => {
    if (live) {
        const stop = native('stopStream');
        if (stop) await stop();
        stopPolling();
        await refreshStatus();
        return;
    }

    const url = controlPlane.value.trim();
    if (!url) {
        statusText.textContent = 'Set a server URL in Settings';
        dot.className = 'dot bad';
        return;
    }

    const save = native('setControlPlane');
    if (save) await save(url);

    const go = native('goLive');
    if (go) await go(url, parseInt(bitrate.value, 10));

    startPolling();
    refreshStatus();
});

copyBtn.addEventListener('click', async () => {
    try {
        await navigator.clipboard.writeText(shareUrl.value);
    } catch {
        // Clipboard API is unavailable in some embedded WebViews; selecting the
        // text at least lets the user copy it by hand.
        shareUrl.select();
    }
    copyBtn.textContent = 'Copied';
    setTimeout(() => { copyBtn.textContent = 'Copy'; }, 1200);
});

(async () => {
    const load = native('getControlPlane');
    if (load) controlPlane.value = (await load()) || '';
    refreshStatus();
})();

// Disable the browser context menu for native feel
document.addEventListener('contextmenu', e => e.preventDefault());

// Update checker (C++ pushes window.onUpdateAvailable if newer version exists)
initUpdateChecker(getNativeFunction('openURL'));

// Tell C++ the UI mounted, cancelling the native fallback panel. This also
// triggers the version push and update check.
try { getNativeFunction('uiReady')(); } catch { /* no bridge, e.g. plain browser */ }
