const STORAGE_LAST_PROMPT = 'dawshare-update-last-prompt';
const PROMPT_COOLDOWN_MS = 7 * 24 * 60 * 60 * 1000; // 7 days

let openURLNative = null;

export function initUpdateChecker(openURLFn) {
  openURLNative = openURLFn;

  // Called from C++ with the version and download URL from the update manifest.
  window.onUpdateAvailable = (version, url) => {
    showUpdateIndicator(version, url);
    maybeShowPrompt(version, url);
  };
}

function showUpdateIndicator(version, url) {
  const indicator = document.getElementById('update-indicator');
  if (!indicator) return;

  indicator.style.display = 'inline-flex';
  indicator.title = `v${version} available`;
  indicator.addEventListener('click', () => showUpdatePrompt(version, url));
}

function maybeShowPrompt(version, url) {
  const lastPrompt = parseInt(localStorage.getItem(STORAGE_LAST_PROMPT) || '0', 10);
  if (Date.now() - lastPrompt < PROMPT_COOLDOWN_MS) return;

  showUpdatePrompt(version, url);
}

function showUpdatePrompt(version, url) {
  const overlay = document.getElementById('update-prompt-overlay');
  if (!overlay) return;

  overlay.querySelector('.update-prompt__version').textContent = `v${version}`;
  overlay.style.display = 'flex';

  const yesBtn = overlay.querySelector('.update-prompt__yes');
  const noBtn = overlay.querySelector('.update-prompt__no');

  const cleanup = () => {
    overlay.style.display = 'none';
    yesBtn.removeEventListener('click', onYes);
    noBtn.removeEventListener('click', onNo);
  };

  const onYes = () => {
    cleanup();
    localStorage.setItem(STORAGE_LAST_PROMPT, String(Date.now()));
    if (openURLNative && url) openURLNative(url);
  };

  const onNo = () => {
    cleanup();
    localStorage.setItem(STORAGE_LAST_PROMPT, String(Date.now()));
  };

  yesBtn.addEventListener('click', onYes);
  noBtn.addEventListener('click', onNo);
}
