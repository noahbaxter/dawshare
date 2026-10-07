import { getParameterNormalized, setParameterNormalized, onParameterChange, parameterDragStarted, parameterDragEnded, getNativeFunction } from './lib/juce-bridge.js';
import { initUpdateChecker } from './lib/update-checker.js';

const $ = id => document.getElementById(id);

// ---------------------------------------------------------------------------
// Stream gain
// ---------------------------------------------------------------------------

const gainSlider = $('gain-slider');
const gainValue = $('gain-value');

// Must match the AudioParameterFloat range in PluginProcessor.cpp.
const GAIN_MIN_DB = -60;
const GAIN_MAX_DB = 12;
const GAIN_UNITY_NORM = (0 - GAIN_MIN_DB) / (GAIN_MAX_DB - GAIN_MIN_DB);

function formatGainDb(normalized) {
    const db = GAIN_MIN_DB + normalized * (GAIN_MAX_DB - GAIN_MIN_DB);
    if (db <= GAIN_MIN_DB) return '-inf dB';
    return `${db >= 0 ? '+' : ''}${db.toFixed(1)} dB`;
}

function showGain(normalized) {
    gainSlider.value = normalized;
    gainValue.textContent = formatGainDb(normalized);
}

gainSlider.addEventListener('mousedown', () => parameterDragStarted('gain'));
gainSlider.addEventListener('mouseup', () => parameterDragEnded('gain'));
gainSlider.addEventListener('touchstart', () => parameterDragStarted('gain'));
gainSlider.addEventListener('touchend', () => parameterDragEnded('gain'));

gainSlider.addEventListener('input', () => {
    const normalized = parseFloat(gainSlider.value);
    setParameterNormalized('gain', normalized);
    gainValue.textContent = formatGainDb(normalized);
});

// Unity is the setting people come back to, and it is nowhere near a natural
// stopping point on the track: the range is 60dB of cut against 12 of boost,
// so 0dB sits at 83%. Wrapped in a drag gesture so the host records it as one
// automation move rather than a bare value change.
gainSlider.addEventListener('dblclick', () => {
    parameterDragStarted('gain');
    setParameterNormalized('gain', GAIN_UNITY_NORM);
    parameterDragEnded('gain');
    showGain(GAIN_UNITY_NORM);
});

onParameterChange('gain', () => showGain(getParameterNormalized('gain')));
showGain(getParameterNormalized('gain'));

// ---------------------------------------------------------------------------
// Streaming
// ---------------------------------------------------------------------------

const goLiveBtn = $('go-live');
const shareLink = $('share-link');
const copyBtn = $('copy');
const statusText = $('status-text');
const statusCount = $('status-count');
const lock = $('lock');
const dot = $('dot');
const password = $('password');
const liveHint = $('live-hint');
const settings = $('settings');
const monitor = $('monitor');
const audioInput = $('audio-input');
const audioOutput = $('audio-output');
const audioRate = $('audio-rate');
const audioBuffer = $('audio-buffer');
const container = document.querySelector('.container');
const meterBars = Array.from(document.querySelectorAll('#meter .meter__row i'));

const NO_LINK = shareLink.textContent;

let live = false;
let shareUrl = '';
let isStandalone = false;
let pollTimer = null;

// The bridge throws rather than returning null when a function is missing,
// which happens in a browser preview where there is no plugin behind the page.
const native = name => {
    try { return getNativeFunction(name); } catch { return null; }
};

// The window is fixed width and does not resize by hand, so the height has to
// follow the content. Measured after layout settles, then handed to C++.
function reportHeight() {
    const fn = native('setUiHeight');
    if (!fn) return;

    // The container, not the document: html and body carry min-height 100%,
    // which floors scrollHeight at the current window height, so the panel
    // could grow but never shrink.
    requestAnimationFrame(() => fn(Math.ceil(container.getBoundingClientRect().height)));
}

async function refreshStatus() {
    const fn = native('streamStatus');
    if (!fn) return;

    const s = await fn();
    const state = s.state || 'Offline';

    statusText.textContent = s.error || state;
    dot.className = 'dot' + (state === 'Live' ? ' live' : (s.error ? ' bad' : ''));

    live = state !== 'Offline';
    goLiveBtn.textContent = live ? 'STOP' : 'START';
    goLiveBtn.classList.toggle('is-live', live);

    // The link is generated, never typed, so it is shown as something to click
    // or copy and nothing that looks editable.
    shareUrl = s.shareUrl || '';
    shareLink.textContent = shareUrl ? shareUrl.replace(/^https?:\/\//, '') : NO_LINK;
    shareLink.disabled = copyBtn.disabled = !shareUrl;

    // Dropped blocks are invisible from the sending side otherwise: without
    // this you cannot tell a listener's complaint from your own machine.
    statusCount.textContent = live
        ? `${s.listeners || 0} listening` + (s.dropped ? ` · ${s.dropped} dropped` : '')
        : '';

    const lockShown = live && !!s.locked;
    lock.toggleAttribute('hidden', !lockShown);

    // Read when the stream starts, so while it runs the field is locked to
    // what listeners are actually being asked for.
    if (password.disabled !== live) {
        password.disabled = live;
        liveHint.hidden = !live;
        reportHeight();
    }

    if (!live && pollTimer) { clearInterval(pollTimer); pollTimer = null; }
}

goLiveBtn.addEventListener('click', async () => {
    if (live) {
        const stop = native('stopStream');
        if (stop) await stop();
    } else {
        const go = native('goLive');
        if (go) await go(password.value);

        if (!pollTimer) pollTimer = setInterval(refreshStatus, 1000);
    }

    refreshStatus();
});

shareLink.addEventListener('click', () => {
    const open = native('openURL');
    if (open && shareUrl) open(shareUrl);
});

copyBtn.addEventListener('click', async () => {
    if (!shareUrl) return;

    const copy = native('copyText');
    if (copy) await copy(shareUrl);

    copyBtn.textContent = 'Copied';
    setTimeout(() => { copyBtn.textContent = 'Copy link'; }, 900);
});

// dBFS, floored at -60. Linear width would leave everything below -20dB
// crammed into the left few pixels, which is exactly the range you are
// squinting at when you suspect the stream is silent.
function meterWidth(peak) {
    if (!(peak > 0)) return 0;
    const db = 20 * Math.log10(peak);
    return db <= -60 ? 0 : Math.min(100, ((db + 60) / 60) * 100);
}

// Moves like a programme meter rather than tracking every sample peak: an
// eased rise over a few tens of milliseconds, then an even 9 dB a second
// fall. Raw peaks jump with each transient, and a bar that follows them
// exactly reads as flicker, not level.
const METER_RISE_SECONDS = 0.06;
const METER_FALL = 9 / 60 * 100;   // percent of the bar per second
const meterTargets = [0, 0];
const meterLevels = [0, 0];
let meterTime = 0;

// A peak at or over full scale is clipped when it is packed to 16 bits. The
// bar holds red for a moment after, because the peak that caused it is gone
// within one reading and the whole point is to notice and pull the gain down.
const CLIP_HOLD_MS = 1500;
const clippedAt = [-Infinity, -Infinity];

// Fetching and drawing are separate on purpose. Peaks arrive from C++ about
// thirty times a second; the bar is redrawn every screen frame in between, so
// its movement is smooth however unevenly the readings land.
async function pumpMeters() {
    const fn = native('meterLevels');
    if (!fn) return;

    const levels = await fn();

    for (let i = 0; i < meterTargets.length; i++) {
        meterTargets[i] = meterWidth(levels[i] || 0);
        if (levels[i] >= 1) clippedAt[i] = performance.now();
    }
}

function drawMeters(now) {
    const dt = Math.min(0.1, (now - meterTime) / 1000);
    meterTime = now;

    const rise = 1 - Math.exp(-dt / METER_RISE_SECONDS);

    meterBars.forEach((bar, i) => {
        const level = meterLevels[i], target = meterTargets[i];

        meterLevels[i] = target > level
            ? level + (target - level) * rise
            : Math.max(target, level - METER_FALL * dt);

        bar.style.width = meterLevels[i] + '%';
        bar.classList.toggle('clip', now - clippedAt[i] < CLIP_HOLD_MS);
    });

    requestAnimationFrame(drawMeters);
}

// ---------------------------------------------------------------------------
// Audio devices (standalone only)
// ---------------------------------------------------------------------------

function fillSelect(el, values, current, label) {
    el.replaceChildren(...values.map(value => {
        const option = document.createElement('option');
        option.value = String(value);
        option.textContent = label(value);
        return option;
    }));

    // Assigning a value the list does not contain leaves the select showing its
    // first entry, which would misreport what the device is doing. A device
    // that vanished while selected is still what the setup names.
    el.value = String(current ?? '');

    if (el.value !== String(current ?? '') && values.length) {
        const option = document.createElement('option');
        option.value = option.textContent = String(current);
        el.append(option);
        el.value = String(current);
    }
}

function renderAudioSetup(setup) {
    if (!setup) return;

    // Empty name is how JUCE spells "no device".
    const named = value => value || 'None';

    fillSelect(audioInput, ['', ...(setup.inputs || [])], setup.input, named);
    fillSelect(audioOutput, ['', ...(setup.outputs || [])], setup.output, named);
    fillSelect(audioRate, setup.sampleRates || [], setup.sampleRate, v => `${v} Hz`);
    fillSelect(audioBuffer, setup.bufferSizes || [], setup.bufferSize, v => `${v} samples`);

    reportHeight();
}

// Redrawn from what comes back, never from what was sent: switching device
// renegotiates rate and buffer, so the driver frequently settles somewhere
// other than where the previous device was.
async function applyAudioSetup(changes) {
    const apply = native('setAudioSetup');
    if (apply) renderAudioSetup(await apply(changes));
}

audioInput.addEventListener('change', () => applyAudioSetup({ input: audioInput.value }));
audioOutput.addEventListener('change', () => applyAudioSetup({ output: audioOutput.value }));
audioRate.addEventListener('change', () => applyAudioSetup({ sampleRate: Number(audioRate.value) }));
audioBuffer.addEventListener('change', () => applyAudioSetup({ bufferSize: Number(audioBuffer.value) }));

monitor.addEventListener('change', () => {
    const set = native('setMonitor');
    if (set) set(monitor.checked);
});

settings.addEventListener('toggle', async () => {
    reportHeight();

    // Read on every open rather than once at startup, because devices get
    // plugged in and unplugged while the app is running.
    if (settings.open && isStandalone) {
        const read = native('audioSetup');
        if (read) renderAudioSetup(await read());
    }
});

(async () => {
    const load = native('getSettings');
    if (load) {
        const saved = (await load()) || {};
        password.value = saved.password || '';
    }

    const monitorState = native('getMonitorState');
    if (monitorState) {
        const { standalone, monitor: on } = (await monitorState()) || {};
        isStandalone = !!standalone;

        if (isStandalone) {
            monitor.checked = !!on;
            document.querySelectorAll('.standalone').forEach(row => { row.hidden = false; });
        }
    }

    await refreshStatus();

    // The editor can be closed and reopened mid-broadcast.
    if (live) pollTimer = setInterval(refreshStatus, 1000);

    // Metering runs always, not only while live: seeing signal before you go
    // live is how you know the plugin is on the right bus.
    setInterval(pumpMeters, 33);
    requestAnimationFrame(drawMeters);
    reportHeight();
})();

document.addEventListener('contextmenu', e => e.preventDefault());

// Update checker (C++ pushes window.onUpdateAvailable if newer version exists)
initUpdateChecker(native('openURL'));

// Tell C++ the UI mounted, cancelling the native fallback panel. Must stay
// synchronous: see the timer comment in PluginEditor.cpp.
try { getNativeFunction('uiReady')(); } catch { /* no bridge, e.g. plain browser */ }
