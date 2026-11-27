import { localDay, useDisplayMode, watchLocalDay } from './daily.js';

useDisplayMode();

const photo = document.querySelector('#photo');
const message = document.querySelector('#display-message');
const status = document.querySelector('#feed-status');
const title = document.querySelector('#photo-title');
const credit = document.querySelector('#photo-credit');
const source = document.querySelector('#photo-source');
const license = document.querySelector('#photo-license');
const retry = document.querySelector('#retry');
let activeRequest;

function sourceUrl(value, hosts) {
  try {
    const url = new URL(value);
    return url.protocol === 'https:' && hosts.includes(url.hostname) ? url.href : '';
  } catch {
    return '';
  }
}

function setLink(element, url) {
  element.hidden = !url;
  if (url) element.href = url;
  else element.removeAttribute('href');
}

function setStatus(text, state) {
  status.textContent = text;
  status.dataset.state = state;
}

async function loadPhoto(day) {
  activeRequest?.abort();
  const request = new AbortController();
  activeRequest = request;
  photo.hidden = true;
  photo.removeAttribute('src');
  message.hidden = false;
  message.textContent = 'Loading picture…';
  title.textContent = 'Picture of the Day';
  credit.textContent = '';
  setLink(source, '');
  setLink(license, '');
  retry.hidden = true;
  setStatus('Loading picture…', 'waiting');

  try {
    const url = 'https://en.wikipedia.org/api/rest_v1/feed/featured/' + day.replaceAll('-', '/');
    const response = await fetch(url, { signal: AbortSignal.any([request.signal, AbortSignal.timeout(12000)]) });
    if (!response.ok) throw new Error('Picture feed unavailable');
    const { image } = await response.json();
    if (request.signal.aborted) return;

    const imageUrl = sourceUrl(image?.thumbnail?.source, ['thumb.wikimedia.org', 'upload.wikimedia.org']);
    if (!imageUrl) {
      const text = 'No picture listed for today';
      message.textContent = text;
      setStatus(text, 'waiting');
      retry.hidden = false;
      return;
    }

    const filename = image.title?.replace(/^File:/i, '').replace(/\.[a-z0-9]+$/i, '').replaceAll('_', ' ');
    const caption = image.structured?.captions?.en || image.description?.text || filename || 'Picture of the Day';
    title.textContent = caption;
    credit.textContent = image.artist?.text || image.artist?.name || '';
    license.textContent = image.license?.type || '';
    setLink(source, sourceUrl(image.file_page, ['commons.wikimedia.org']));
    setLink(license, sourceUrl(image.license?.url, ['creativecommons.org', 'www.gnu.org', 'gnu.org']));

    photo.alt = caption;
    photo.src = imageUrl;
    await photo.decode();
    if (request.signal.aborted) return;
    photo.hidden = false;
    message.hidden = true;
    setStatus('Today · Wikimedia Commons', 'live');
  } catch {
    if (request.signal.aborted) return;
    message.textContent = 'Picture unavailable';
    setStatus('Picture unavailable', 'stale');
    retry.hidden = false;
  }
}

retry.addEventListener('click', () => void loadPhoto(localDay()));
watchLocalDay(loadPhoto);
