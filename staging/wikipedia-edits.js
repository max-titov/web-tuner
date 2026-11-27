import { useDisplayMode } from './daily.js';

useDisplayMode();

const wiki = 'https://en.wikipedia.org';
const streamUrl = 'https://stream.wikimedia.org/v2/stream/recentchange';
const minimumInterval = 6500;
const display = document.querySelector('#display');
const image = document.querySelector('#article-image');
const title = document.querySelector('#article-title');
const articleLink = document.querySelector('#article-source');
const imageLink = document.querySelector('#image-source');
const status = document.querySelector('#feed-status');
const pending = new Map();
let stream;
let streamOnline = false;
let lookupTimer;
let nextLookup = 0;
let lookupRunning = false;
let recentRunning = false;
let current;

function setStatus(text, state) {
  status.textContent = text;
  status.dataset.state = state;
}

async function queryWikipedia(parameters) {
  const query = new URLSearchParams({ action: 'query', format: 'json', formatversion: 2, origin: '*', ...parameters });
  const response = await fetch(wiki + '/w/api.php?' + query, { signal: AbortSignal.timeout(10000) });
  if (!response.ok) throw new Error('Wikipedia request failed');
  const data = await response.json();
  if (!data.query) throw new Error('Wikipedia returned no query results');
  return data.query;
}

function newestFirst(a, b) {
  return b.time - a.time || b.revision - a.revision;
}

function enqueue(changes) {
  if (document.hidden) return;
  for (const change of changes) {
    if (typeof change.title !== 'string' || !change.title || !(change.revision > 0 && change.time > 0)) continue;
    if (current && newestFirst(change, current) >= 0) continue;
    const alreadyQueued = pending.get(change.title);
    if (!alreadyQueued || newestFirst(change, alreadyQueued) < 0) pending.set(change.title, change);
  }
  const sorted = [...pending.values()].sort(newestFirst);
  for (const change of sorted.slice(16)) pending.delete(change.title);
  scheduleLookup();
}

function scheduleLookup() {
  if (lookupTimer !== undefined || lookupRunning || !pending.size || document.hidden) return;
  lookupTimer = setTimeout(() => {
    lookupTimer = undefined;
    void lookupImages();
  }, Math.max(0, nextLookup - Date.now()));
}

function thumbnailUrl(value) {
  try {
    const url = new URL(value);
    if (url.protocol === 'https:' && ['thumb.wikimedia.org', 'upload.wikimedia.org'].includes(url.hostname)) {
      return url.href;
    }
  } catch {}
  return '';
}

function render(change, page, src) {
  current = change;
  image.src = src;
  image.alt = '';
  image.hidden = false;
  title.textContent = page.title;
  title.dataset.long = String(page.title.length > 42);
  display.dataset.revision = String(change.revision);
  articleLink.href = wiki + '/?curid=' + page.pageid;
  articleLink.hidden = false;
  imageLink.hidden = !page.pageimage;
  if (page.pageimage) imageLink.href = wiki + '/wiki/File:' + encodeURIComponent(page.pageimage);
  setStatus(streamOnline ? 'English Wikipedia · live' : 'English Wikipedia · recent edits', 'live');
}

async function lookupImages() {
  if (document.hidden || !pending.size) return;
  lookupRunning = true;
  nextLookup = Date.now() + minimumInterval;
  const batch = [...pending.values()].sort(newestFirst);
  pending.clear();

  try {
    const data = await queryWikipedia({
      prop: 'pageimages', piprop: 'thumbnail|name', pithumbsize: 480, pilicense: 'free',
      // RecentChange events carry titles and revision IDs, but no page IDs.
      titles: batch.map(change => change.title).join('|'),
    });
    const pages = new Map(data.pages.map(page => [page.title, page]));
    const normalized = new Map((data.normalized || []).map(entry => [entry.from, entry.to]));
    for (const change of batch) {
      if (document.hidden || (current && newestFirst(change, current) >= 0)) break;
      const page = pages.get(normalized.get(change.title) || change.title);
      const src = thumbnailUrl(page?.thumbnail?.source);
      if (!src) continue;
      const preview = new Image();
      preview.src = src;
      try { await preview.decode(); } catch { continue; }
      if (!document.hidden) render(change, page, src);
      break;
    }
  } catch {
    setStatus('Waiting for article images…', 'waiting');
    enqueue(batch);
  } finally {
    lookupRunning = false;
    scheduleLookup();
  }
}

async function loadRecent() {
  if (document.hidden || recentRunning) return;
  recentRunning = true;
  try {
    const data = await queryWikipedia({
      list: 'recentchanges', rcnamespace: 0, rctype: 'edit', rcshow: '!bot|!redirect',
      rclimit: 16, rcprop: 'title|ids|timestamp',
    });
    enqueue(data.recentchanges.map(change => ({
      title: change.title, revision: change.revid, time: Date.parse(change.timestamp),
    })));
  } catch {
    if (!streamOnline) setStatus('Waiting for Wikipedia…', 'waiting');
  } finally {
    recentRunning = false;
  }
}

function start() {
  if (document.hidden || stream) return;
  void loadRecent();
  if (!('EventSource' in window)) return;
  stream = new EventSource(streamUrl);
  stream.onopen = () => {
    streamOnline = true;
    if (current) setStatus('English Wikipedia · live', 'live');
  };
  stream.onerror = () => {
    streamOnline = false;
    setStatus(current ? 'Reconnecting to live edits…' : 'Waiting for Wikipedia…', 'waiting');
    void loadRecent();
  };
  stream.onmessage = event => {
    let change;
    try { change = JSON.parse(event.data); } catch { return; }
    if (change.server_name !== 'en.wikipedia.org' || change.namespace !== 0 || change.type !== 'edit' ||
        change.bot || change.meta?.domain === 'canary') return;
    enqueue([{ title: change.title, revision: change.revision?.new, time: change.timestamp * 1000 }]);
  };
}

function stop() {
  stream?.close();
  stream = undefined;
  streamOnline = false;
  clearTimeout(lookupTimer);
  lookupTimer = undefined;
  pending.clear();
}

document.addEventListener('visibilitychange', () => document.hidden ? stop() : start());
window.addEventListener('pagehide', stop);
window.addEventListener('pageshow', event => { if (event.persisted) start(); });
setInterval(() => { if (!streamOnline || !current) void loadRecent(); }, 20000);
start();
