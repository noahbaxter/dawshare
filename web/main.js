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
const sessionPassword = document.getElementById('session-password');
const diag = document.getElementById('diag');

let live = false;
let pollTimer = null;
let listenerCount = 0;
let meterTimer = null;

const meterBars = Array.from(document.querySelectorAll('#meter .meter__row i'));

// dBFS, floored at -60. Linear width would leave everything below -20dB
// crammed into the left few pixels, which is exactly the range you are
// squinting at when you suspect the stream is silent.
function meterWidth(peak) {
    if (!(peak > 0)) return 0;
    const db = 20 * Math.log10(peak);
    if (db <= -60) return 0;
    return Math.min(100, ((db + 60) / 60) * 100);
}

async function pumpMeters() {
    const fn = native('meterLevels');
    if (!fn) return;

    const levels = await fn();
    for (let i = 0; i < meterBars.length; i++) {
        const target = meterWidth(levels[i] || 0);
        const current = parseFloat(meterBars[i].style.width) || 0;
        // Instant attack, eased release, so a transient is visible but the bar
        // does not flicker.
        meterBars[i].style.width = (target >= current ? target : current * 0.75) + '%';
        meterBars[i].classList.toggle('is-clipping', (levels[i] || 0) >= 0.999);
    }
}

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
    diag.textContent = `${listenerCount} listening · ${s.dropped || 0} dropped`;

    // The count comes from the SFU via the control plane, fetched here rather
    // than in C++ so a slow HTTP call can never stall the encoder thread.
    refreshListeners(s.shareUrl);

    if (state === 'Failed') stopPolling();
}

async function refreshListeners(shareUrl) {
    if (!shareUrl) { listenerCount = 0; return; }

    const id = shareUrl.split('/').pop();
    const base = controlPlane.value.trim().replace(/\/$/, '');
    if (!id || !base) return;

    try {
        const res = await fetch(`${base}/api/session/${id}/listeners`);
        if (res.ok) listenerCount = (await res.json()).count || 0;
    } catch {
        // A failed tally is not worth surfacing as a stream error.
    }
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
    if (go) await go(url, parseInt(bitrate.value, 10), sessionPassword.value.trim());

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
    // Metering runs always, not only while live: seeing signal before you go
    // live is how you know the plugin is on the right bus.
    meterTimer = setInterval(pumpMeters, 50);
})();

// Disable the browser context menu for native feel
document.addEventListener('contextmenu', e => e.preventDefault());

// Update checker (C++ pushes window.onUpdateAvailable if newer version exists)
initUpdateChecker(getNativeFunction('openURL'));

// Tell C++ the UI mounted, cancelling the native fallback panel. This also
// triggers the version push and update check.
try { getNativeFunction('uiReady')(); } catch { /* no bridge, e.g. plain browser */ }
