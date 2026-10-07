// Opens a share link in real browser engines, presses Listen, and checks that
// the page plays the test tone cleanly. Run through scripts/browser-test.sh.
//
//   node listen.mjs <share url> [--seconds 15] [--password pw]
//                   [--browsers chromium,firefox,webkit]
//
// Silent by construction: every connection to the speakers is rerouted
// through a zero-gain node before the page loads. The measurements come from
// the page's own analysers, which sit ahead of that and still see the signal.

import { chromium, firefox, webkit } from 'playwright';

const args = process.argv.slice(2);
const url = args[0];
const option = (name, fallback) => {
  const at = args.indexOf(name);
  return at > 0 ? args[at + 1] : fallback;
};

const seconds = Number(option('--seconds', '15'));
const password = option('--password', '');
const wanted = option('--browsers', 'chromium,firefox,webkit').split(',');

// publish_host sends 440 Hz at 0.5. The frequency is read off zero crossings
// in a 1024 sample window, which resolves to about 47 Hz.
const TONE_HZ = 440, TONE_PEAK = 0.5;

const engines = { chromium, firefox, webkit };

const silence = () => {
  const connect = AudioNode.prototype.connect;

  AudioNode.prototype.connect = function (target, ...rest) {
    if (target instanceof AudioDestinationNode) {
      const mute = this.context.createGain();
      mute.gain.value = 0;
      connect.call(this, mute);
      return connect.call(mute, target);
    }

    return connect.call(this, target, ...rest);
  };
};

const probe = () => {
  const status = document.getElementById('statusText').textContent;
  if (!analysers.length) return { status };

  const data = new Float32Array(analysers[0].fftSize);
  analysers[0].getFloatTimeDomainData(data);

  let peak = 0, crossings = 0;
  for (let i = 0; i < data.length; i++) {
    peak = Math.max(peak, Math.abs(data[i]));
    if (i && data[i - 1] < 0 && data[i] >= 0) crossings++;
  }

  return {
    status,
    peak,
    hz: crossings * ctx.sampleRate / data.length,
    bufferedMs: Math.round(stats.fill / 48),
    dropouts: stats.dropouts,
  };
};

// Moves the slider the way a person would, then listens downstream of it.
const volumeProbe = async ([db, boost]) => {
  const slider = document.getElementById('volume');
  slider.value = db;
  slider.dispatchEvent(new Event('input'));

  const select = document.getElementById('boost');
  select.value = String(boost);
  select.dispatchEvent(new Event('change'));

  window.volumeTap ??= (() => {
    const tap = ctx.createAnalyser();
    tap.fftSize = 2048;
    volume.connect(tap);
    return tap;
  })();

  await new Promise(resolve => setTimeout(resolve, 400));

  const data = new Float32Array(window.volumeTap.fftSize);
  window.volumeTap.getFloatTimeDomainData(data);
  return data.reduce((peak, sample) => Math.max(peak, Math.abs(sample)), 0);
};

async function run(name) {
  const browser = await engines[name].launch({
    headless: true,
    args: name === 'chromium' ? ['--mute-audio', '--autoplay-policy=no-user-gesture-required'] : [],
  });

  const problems = [];

  try {
    const page = await browser.newPage();
    page.on('pageerror', error => problems.push(`page error: ${error.message}`));
    await page.addInitScript(silence);
    await page.goto(url);
    await page.click('#play');

    if (password) {
      await page.waitForSelector('#password:not([hidden])', { timeout: 10000 });
      await page.fill('#password', password);
      await page.press('#password', 'Enter');
    }

    // The first two seconds are the buffer filling and are not judged.
    await page.waitForTimeout(2000);

    const samples = [];
    for (let i = 0; i < seconds; i++) {
      await page.waitForTimeout(1000);
      samples.push(await page.evaluate(probe));
    }

    const live = samples.filter(s => s.status === 'Live');
    const last = samples.at(-1);

    if (live.length < seconds - 1) problems.push(`live for only ${live.length} of ${seconds}s (last status: ${last.status})`);
    if (last.dropouts) problems.push(`${last.dropouts} dropouts`);
    if (live.some(s => Math.abs(s.peak - TONE_PEAK) > 0.02)) problems.push(`peak off: ${live.map(s => s.peak.toFixed(3)).join(' ')}`);
    if (live.some(s => Math.abs(s.hz - TONE_HZ) > 50)) problems.push(`frequency off: ${live.map(s => Math.round(s.hz)).join(' ')}`);

    // Volume, measured on the audio after the slider and not on the slider.
    for (const [db, boost] of [[-12, 0], [-12, 6], [0, 6], [-40, 12]]) {
      const expected = db <= -40 ? 0 : TONE_PEAK * 10 ** ((db + boost) / 20);
      const peak = await page.evaluate(volumeProbe, [db, boost]);
      if (Math.abs(peak - expected) > 0.02) problems.push(`volume ${db} dB boost ${boost}: peak ${peak.toFixed(3)}, expected ${expected.toFixed(3)}`);
    }

    // The slider alone must not be able to go above what was sent.
    const top = await page.evaluate(() => {
      const slider = document.getElementById('volume');
      slider.value = 12;
      return Number(slider.value);
    });
    if (top > 0) problems.push(`slider reaches +${top} dB without boost`);

    const buffered = live.map(s => s.bufferedMs);
    console.log(`${problems.length ? 'FAIL' : 'PASS'} ${name.padEnd(8)} ${browser.version().padEnd(14)}`
      + ` live ${live.length}/${seconds}s, dropouts ${last.dropouts ?? '-'},`
      + ` buffer ${Math.min(...buffered)}-${Math.max(...buffered)} ms`);
  } catch (error) {
    problems.push(error.message.split('\n')[0]);
    console.log(`FAIL ${name.padEnd(8)}`);
  } finally {
    await browser.close();
  }

  for (const problem of problems) console.log(`     ${problem}`);
  return problems.length === 0;
}

let ok = true;
for (const name of wanted) ok = (await run(name)) && ok;
process.exit(ok ? 0 : 1);
