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

// Disable the browser context menu for native feel
document.addEventListener('contextmenu', e => e.preventDefault());

// Update checker (C++ pushes window.onUpdateAvailable if newer version exists)
initUpdateChecker(getNativeFunction('openURL'));

// Tell C++ the UI mounted, cancelling the native fallback panel. This also
// triggers the version push and update check.
try { getNativeFunction('uiReady')(); } catch { /* no bridge, e.g. plain browser */ }
