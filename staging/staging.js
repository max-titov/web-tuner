import { createSeedLink, delayMs, windowMs } from './seedlink.js';
import { colorFields, layoutFields, normalizeLayout, renderSeismograph, testSignal } from './seismograph.js';
import { createQuakeReplay } from './quake-replay.js';

const previousLayoutKey = 'web-tuner-staging:seismograph:layout';
const layoutKey = previousLayoutKey + ':v2';
const canvas = document.querySelector('#display');
const draw = canvas.getContext('2d', { alpha: false });
const source = document.querySelector('#source');
const status = document.querySelector('#feed-status');
const params = new URLSearchParams(location.search);
const displayOnly = params.get('view') === 'display';
document.documentElement.classList.toggle('display-only', displayOnly);
if (params.get('replay') === 'nc75469611') source.value = 'replay';

function readLayout() {
  try {
    const current = localStorage.getItem(layoutKey);
    if (current !== null) return normalizeLayout(JSON.parse(current));
    const previous = JSON.parse(localStorage.getItem(previousLayoutKey));
    return normalizeLayout({ ...previous, waveX: 0, waveY: 120, peakY: 210 });
  } catch {
    return normalizeLayout();
  }
}

let layout = readLayout();
const feed = createSeedLink(setStatus);
const replay = createQuakeReplay(setStatus);
const updateControls = [];

function setStatus(text, state) {
  if (status.textContent !== text) status.textContent = text;
  status.dataset.state = state;
}

function render() {
  if (source.value === 'replay') {
    const { records, end } = replay.frame();
    renderSeismograph(draw, layout, records, end);
    return;
  }
  const test = source.value === 'test';
  renderSeismograph(draw, layout, test ? testSignal : feed.records,
    test ? windowMs : Date.now() - delayMs);
}

function applyLayout(next) {
  layout = normalizeLayout(next);
  try { localStorage.setItem(layoutKey, JSON.stringify(layout)); } catch {}
  for (const update of updateControls) update();
  render();
}

for (const field of layoutFields) {
  const row = document.createElement('label');
  row.className = 'slider';
  const label = document.createElement('span');
  label.textContent = field.label;
  const slider = document.createElement('input');
  slider.type = 'range';
  slider.id = field.key;
  slider.min = field.min;
  slider.max = field.max;
  slider.step = field.step ?? 1;
  const value = document.createElement('output');
  value.htmlFor = field.key;
  row.append(label, slider, value);
  document.querySelector(`#${field.group}-controls`).append(row);

  const update = () => {
    slider.value = layout[field.key];
    value.value = `${slider.value}${field.suffix ?? ' px'}`;
  };
  update();
  updateControls.push(update);
  slider.addEventListener('input', () => applyLayout({ ...layout, [field.key]: slider.valueAsNumber }));
}

for (const field of colorFields) {
  const row = document.createElement('label');
  row.className = 'color-control';
  const label = document.createElement('span');
  label.textContent = field.label;
  const input = document.createElement('input');
  input.type = 'color';
  input.id = field.key;
  row.append(label, input);
  document.querySelector('#color-controls').append(row);
  const update = () => { input.value = layout[field.key]; };
  update();
  updateControls.push(update);
  input.addEventListener('input', () => applyLayout({ ...layout, [field.key]: input.value }));
}

document.querySelector('#reset').addEventListener('click', () => applyLayout());
document.querySelector('#export').addEventListener('click', () => {
  const file = new Blob([JSON.stringify({ scene: 'seismograph', width: 240, height: 240, layout }, null, 2) + '\n'],
    { type: 'application/json' });
  const url = URL.createObjectURL(file);
  const download = document.createElement('a');
  download.href = url;
  download.download = 'seismograph-layout.json';
  download.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
});

function updateSource() {
  feed.setEnabled(!document.hidden && source.value === 'live');
  replay.setEnabled(source.value === 'replay');
  document.documentElement.classList.toggle('replay-active', source.value === 'replay');
  if (source.value === 'test') setStatus('Test signal', 'test');
  render();
}

source.addEventListener('change', updateSource);
document.addEventListener('visibilitychange', updateSource);
window.addEventListener('pagehide', () => feed.setEnabled(false));
window.addEventListener('pageshow', updateSource);
window.addEventListener('storage', event => {
  if (event.key === layoutKey || event.key === null) {
    layout = readLayout();
    for (const update of updateControls) update();
    render();
  }
});

updateSource();
setInterval(() => {
  if (!document.hidden && source.value !== 'test') render();
}, 40);
setInterval(() => {
  if (!document.hidden && source.value === 'live') feed.report();
}, 1000);
