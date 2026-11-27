const importedDefault = { zoom: 2.2, x: 76, y: 6 };
const stream = 'https://watch.hdrelay.io/live/cam_pier39_1779299143961_low/video1_stream.m3u8';
const cropKey = 'web-tuner-staging:sea-lions:crop';
const defaultKey = 'web-tuner-staging:sea-lions:default-crop';
const size = 240;
const frameWidth = 320;
const frameHeight = 180;

const camera = document.querySelector('#camera-view');
const video = camera.querySelector('video');
const status = document.querySelector('#feed-status');
const displayLink = document.querySelector('#display-link');
const feedback = document.querySelector('#crop-feedback');
const fields = { zoom: document.querySelector('#zoom'), x: document.querySelector('#x'), y: document.querySelector('#y') };
const outputs = Object.fromEntries(Object.keys(fields).map(key => [key, document.querySelector(`output[for="${key}"]`)]));
const displayOnly = new URLSearchParams(location.search).get('view') === 'display';
document.documentElement.classList.toggle('display-only', displayOnly);

const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

function parseCrop(raw) {
  if (!raw) return null;
  const fragment = raw.slice(raw.lastIndexOf('#') + 1).trim();
  const parts = fragment.split(',');
  if (parts.length !== 3 || !parts.every(part => part.trim() && Number.isFinite(Number(part)))) return null;
  const [zoom, x, y] = parts.map(Number);
  return { zoom: clamp(zoom, 1.35, 5), x: clamp(x, 0, 100), y: clamp(y, 0, 100) };
}

function readCrop(key) {
  try { return parseCrop(localStorage.getItem(key)); } catch { return null; }
}

function serialize({ zoom, x, y }) {
  return `${zoom.toFixed(2)},${Math.round(x)},${Math.round(y)}`;
}

function saveCrop(key, value) {
  try { localStorage.setItem(key, serialize(value)); } catch {}
}

function defaultCrop() {
  return readCrop(defaultKey) || { ...importedDefault };
}

const sharedCrop = parseCrop(location.hash);
let crop = sharedCrop || readCrop(cropKey) || defaultCrop();

function range() {
  const visible = size / crop.zoom;
  return { x: frameWidth - visible, y: frameHeight - visible };
}

function render() {
  const space = range();
  video.style.width = `${frameWidth * crop.zoom / size * 100}%`;
  video.style.left = `${-space.x * crop.x * crop.zoom / size}%`;
  video.style.top = `${-space.y * crop.y * crop.zoom / size}%`;
  for (const key of Object.keys(fields)) {
    fields[key].value = crop[key];
    outputs[key].value = key === 'zoom' ? `${crop.zoom.toFixed(2)}×` : `${Math.round(crop[key])}%`;
  }
  displayLink.hash = serialize(crop);
}

function updateCrop(next) {
  crop = next;
  saveCrop(cropKey, crop);
  render();
}

for (const [key, field] of Object.entries(fields)) {
  field.addEventListener('input', () => updateCrop({ ...crop, [key]: field.valueAsNumber }));
}

document.querySelector('#reset-crop').addEventListener('click', () => {
  updateCrop(defaultCrop());
  feedback.textContent = '';
});
document.querySelector('#save-default').addEventListener('click', () => {
  saveCrop(defaultKey, crop);
  saveCrop(cropKey, crop);
  feedback.textContent = 'Default crop saved.';
});
document.querySelector('#import').addEventListener('submit', event => {
  event.preventDefault();
  const input = document.querySelector('#crop-link');
  const next = parseCrop(input.value);
  if (!next) {
    feedback.textContent = 'Enter a display-only link or three comma-separated values.';
    return;
  }
  updateCrop(next);
  input.value = '';
  feedback.textContent = 'Crop imported.';
});

if (!displayOnly) {
  let drag;
  camera.addEventListener('pointerdown', event => {
    if (event.button !== 0 || drag) return;
    drag = { id: event.pointerId, x: crop.x, y: crop.y, left: event.clientX, top: event.clientY };
    camera.setPointerCapture(event.pointerId);
  });
  camera.addEventListener('pointermove', event => {
    if (drag?.id !== event.pointerId) return;
    const space = range();
    const scale = camera.getBoundingClientRect().width / size * crop.zoom;
    const pan = (from, delta, distance) => clamp(from - 100 * delta / (distance * scale), 0, 100);
    crop.x = pan(drag.x, event.clientX - drag.left, space.x);
    crop.y = pan(drag.y, event.clientY - drag.top, space.y);
    render();
  });
  camera.addEventListener('lostpointercapture', () => {
    drag = null;
    saveCrop(cropKey, crop);
  });
}

window.addEventListener('storage', event => {
  if (!sharedCrop && (event.key === cropKey || event.key === defaultKey || event.key === null)) {
    crop = readCrop(cropKey) || defaultCrop();
    render();
  }
});

let hls;
let retryTimer;
let retryDelay = 2000;
let stopped = false;

function setStatus(text, state) {
  status.textContent = text;
  status.dataset.state = state;
}

function startVideo() {
  hls?.destroy();
  hls = undefined;
  if (video.canPlayType('application/vnd.apple.mpegurl')) {
    video.src = stream;
  } else if (window.Hls?.isSupported()) {
    hls = new Hls();
    hls.on(Hls.Events.ERROR, (_, error) => { if (error.fatal) retry(); });
    hls.loadSource(stream);
    hls.attachMedia(video);
  } else {
    setStatus('Video unsupported', 'stale');
  }
}

function retry() {
  if (stopped || retryTimer !== undefined) return;
  setStatus('Reconnecting to Pier 39', 'stale');
  retryTimer = setTimeout(() => {
    retryTimer = undefined;
    startVideo();
  }, retryDelay);
  retryDelay = Math.min(20000, retryDelay * 2);
}

video.addEventListener('playing', () => {
  clearTimeout(retryTimer);
  retryTimer = undefined;
  retryDelay = 2000;
  setStatus('Pier 39 live', 'live');
});
video.addEventListener('error', retry);
window.addEventListener('pagehide', () => {
  stopped = true;
  clearTimeout(retryTimer);
  retryTimer = undefined;
  hls?.destroy();
});
window.addEventListener('pageshow', event => {
  if (event.persisted) {
    stopped = false;
    startVideo();
  }
});

render();
startVideo();
