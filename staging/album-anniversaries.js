import { loadAlbumCatalog } from './album-catalog.js';
import { localDay, useDisplayMode, watchLocalDay } from './daily.js';

useDisplayMode();

const settingsKey = 'web-tuner-staging:album-anniversaries:settings';
const dateFormat = new Intl.DateTimeFormat('en', { month: 'short', day: 'numeric', year: 'numeric', timeZone: 'UTC' });
const dayFormat = new Intl.DateTimeFormat('en', { month: 'short', day: 'numeric', timeZone: 'UTC' });
const byId = id => document.getElementById(id);
const display = byId('display');
const status = byId('feed-status');
const message = byId('display-message');
const cover = byId('cover');
const coverFallback = byId('cover-fallback');
const secondsInput = byId('seconds');
const alignment = byId('alignment');
const pause = byId('pause');
const retry = byId('retry');
const coverCache = new Map();
const layoutDefaults = { textX: 120, textY: 185, titleSize: 16, detailSize: 12, coverSize: 152, coverY: 30 };
const fields = [
  { key: 'textX', label: 'Horizontal', group: 'text', property: '--text-x', unit: '%', min: 40, max: 200 },
  { key: 'textY', label: 'Vertical', group: 'text', property: '--text-y', unit: '%', min: 30, max: 208 },
  { key: 'titleSize', label: 'Title size', group: 'text', property: '--title-size', unit: 'cqw', min: 10, max: 28 },
  { key: 'detailSize', label: 'Artist / year', group: 'text', property: '--detail-size', unit: 'cqw', min: 8, max: 20 },
  { key: 'coverSize', label: 'Size', group: 'cover', property: '--cover-size', unit: '%', min: 64, max: 170 },
  { key: 'coverY', label: 'Vertical', group: 'cover', property: '--cover-y', unit: '%', min: 0, max: 160 },
];
const playbackControls = [byId('previous'), byId('next'), pause];
let settings = readSettings();
let albums = [];
let index = 0;
let paused = false;
let rotation;
let requestId = 0;
let refreshRetry;
let year = new Date().getFullYear();

function numberInRange(value, min, max, fallback) {
  return Number.isFinite(value) ? Math.max(min, Math.min(max, Math.round(value))) : fallback;
}

function readSettings() {
  try { return normalizeSettings(JSON.parse(localStorage.getItem(settingsKey))); }
  catch { return normalizeSettings(); }
}

function normalizeSettings(value) {
  const normalized = {
    seconds: numberInRange(value?.seconds, 3, 60, 60),
    align: ['left', 'center', 'right'].includes(value?.align) ? value.align : 'center',
  };
  for (const field of fields) {
    normalized[field.key] = numberInRange(value?.[field.key], field.min, field.max, layoutDefaults[field.key]);
  }
  return normalized;
}

const layoutControls = fields.map(field => {
  const row = document.createElement('label');
  row.className = 'slider';
  row.textContent = field.label;
  const slider = document.createElement('input');
  slider.type = 'range';
  slider.id = field.key;
  slider.min = field.min;
  slider.max = field.max;
  const output = document.createElement('output');
  output.htmlFor = field.key;
  row.append(slider, output);
  byId(field.group + '-controls').append(row);
  slider.addEventListener('input', () => updateSettings({ ...settings, [field.key]: slider.valueAsNumber }));
  return { field, slider, output };
});

function showSettings() {
  secondsInput.value = settings.seconds;
  byId('seconds-value').value = settings.seconds + ' s';
  alignment.value = settings.align;
  display.style.setProperty('--album-align', settings.align);
  for (const { field, slider, output } of layoutControls) {
    const value = settings[field.key];
    slider.value = value;
    output.value = value + ' px';
    display.style.setProperty(field.property, value / 2.4 + field.unit);
  }
}

function updateSettings(next, save = true) {
  const previousSeconds = settings.seconds;
  settings = normalizeSettings(next);
  if (save) {
    try { localStorage.setItem(settingsKey, JSON.stringify(settings)); } catch {}
  }
  showSettings();
  if (settings.seconds !== previousSeconds) scheduleRotation();
}

function setStatus(text, state) {
  status.textContent = text;
  status.dataset.state = state;
}

function showMessage(text, state) {
  message.textContent = text;
  message.hidden = false;
  setStatus(text, state);
}

async function loadAlbums(day) {
  const id = ++requestId;
  clearTimeout(refreshRetry);
  const today = new Date(day + 'T12:00:00Z');
  year = today.getUTCFullYear();
  byId('release-day').textContent = 'Released ' + dayFormat.format(today);
  albums = [];
  coverCache.clear();
  for (const button of playbackControls) button.disabled = true;
  retry.hidden = true;
  byId('album-art').hidden = byId('album-text').hidden = byId('album-details').hidden = true;
  scheduleRotation();
  showMessage('Finding albums…', 'waiting');

  try {
    const rows = await loadAlbumCatalog(day.slice(5), year);
    if (id !== requestId) return;
    if (!rows.length) {
      showMessage('No dated albums found', 'waiting');
      retry.hidden = false;
      return;
    }
    albums = rows.filter(album => album.cover);
    if (!albums.length) albums = rows;
    index = 0;
    for (const button of playbackControls) button.disabled = albums.length < 2;
    showAlbum();
  } catch {
    if (id !== requestId) return;
    showMessage('Album catalog unavailable', 'stale');
    retry.hidden = false;
    refreshRetry = setTimeout(() => { if (!document.hidden) void loadAlbums(localDay()); }, 60000);
  }
}

function prepareCover(url) {
  if (!url) return Promise.resolve(false);
  if (!coverCache.has(url)) {
    const image = new Image();
    image.src = url;
    coverCache.set(url, image.decode().then(() => true, () => false));
  }
  return coverCache.get(url);
}

async function showCover(album) {
  cover.hidden = true;
  cover.removeAttribute('src');
  coverFallback.hidden = false;
  coverFallback.textContent = album.cover ? 'Loading cover…' : 'No cover';
  const available = await prepareCover(album.cover);
  if (albums[index] !== album) return;
  coverFallback.hidden = available;
  coverFallback.textContent = 'No cover';
  if (available) {
    cover.alt = 'Cover of ' + album.title;
    cover.src = album.cover;
    cover.hidden = false;
  }
  byId('art-source').hidden = !available;
  if (available) byId('art-source').href = album.cover;
}

function showAlbum() {
  const album = albums[index];
  const releaseYear = Number(album.date.slice(0, 4));
  const yearsAgo = year - releaseYear;
  const artist = album.artist || 'Artist unlisted';
  const fullDate = dateFormat.format(new Date(album.date + 'T12:00:00Z'));

  message.hidden = true;
  byId('details-title').textContent = byId('album-title').textContent = album.title;
  byId('details-artist').textContent = byId('album-artist').textContent = artist;
  const date = byId('album-year');
  date.textContent = releaseYear;
  date.dateTime = album.date;
  byId('details-date').textContent = fullDate + ' · ' + yearsAgo + (yearsAgo === 1 ? ' year ago' : ' years ago');
  byId('album-source').href = album.link;
  byId('art-source').hidden = true;
  byId('album-art').hidden = byId('album-text').hidden = byId('album-details').hidden = false;
  setStatus((index + 1) + ' of ' + albums.length + (albums.length === 1 ? ' album' : ' albums'), 'live');
  void showCover(album);
  void prepareCover(albums[(index + 1) % albums.length].cover);
  scheduleRotation();
}

function move(delta) {
  if (albums.length < 2) return;
  index = (index + delta + albums.length) % albums.length;
  showAlbum();
}

function scheduleRotation() {
  clearTimeout(rotation);
  if (document.hidden || paused || albums.length < 2) return;
  rotation = setTimeout(() => move(1), settings.seconds * 1000);
}

secondsInput.addEventListener('input', () => updateSettings({ ...settings, seconds: secondsInput.valueAsNumber }));
alignment.addEventListener('change', () => updateSettings({ ...settings, align: alignment.value }));
byId('reset').addEventListener('click', () => updateSettings({ ...settings, ...layoutDefaults, align: 'center' }));
byId('previous').addEventListener('click', () => move(-1));
byId('next').addEventListener('click', () => move(1));
pause.addEventListener('click', () => {
  paused = !paused;
  pause.textContent = paused ? 'Resume' : 'Pause';
  scheduleRotation();
});
retry.addEventListener('click', () => void loadAlbums(localDay()));
document.addEventListener('visibilitychange', scheduleRotation);
window.addEventListener('storage', event => {
  if (event.key === settingsKey) updateSettings(readSettings(), false);
});
showSettings();
watchLocalDay(loadAlbums);
