const { createServer } = require('node:http');
const { isIPv4 } = require('node:net');
const { readFileSync } = require('node:fs');
const { join } = require('node:path');
const { setTimeout: sleep } = require('node:timers/promises');
const { chromium } = require('playwright');
const { PNG } = require('pngjs');

const host = process.argv[2];
const port = Number(process.argv[3] ?? 8806);
if (!isIPv4(host) || host === '0.0.0.0' || !Number.isInteger(port) || port < 1024 || port > 65535) {
  console.error('Usage: node relay.cjs <Mac LAN IPv4 address> [port]');
  process.exit(2);
}

const settings = JSON.parse(readFileSync(join(__dirname, 'scenes.json'), 'utf8'));
const staging = 'http://127.0.0.1:' + (process.env.STAGING_PORT || 8805);
const captureUrl = staging + '/web-tuner-capture';
const size = 240;
const scenes = [
  { name: 'seismograph', url: staging + '/?view=display', refreshMs: 245 },
  { name: 'sea-lions', url: staging + '/sea-lions.html?view=display#' + settings.seaLionsCrop.join(','), refreshMs: 245, video: true },
  { name: 'picture-of-the-day', url: staging + '/picture-of-the-day.html?view=display', refreshMs: 2000 },
  { name: 'album-anniversaries', url: staging + '/album-anniversaries.html?view=display', refreshMs: 1000 },
  { name: 'wikipedia-edits', url: staging + '/wikipedia-edits.html?view=display', refreshMs: 1000 },
];
const frames = new Map();
let browser;
let stopping = false;
let latestPreview;

function reply(response, status, type, body, extra = {}) {
  const bytes = Buffer.isBuffer(body) ? body : Buffer.from(body);
  response.writeHead(status, {
    'Content-Type': type,
    'Content-Length': bytes.length,
    'Cache-Control': 'no-store',
    ...extra,
  });
  response.end(bytes);
}

const server = createServer((request, response) => {
  if (request.headers.host !== `${host}:${port}`) {
    return reply(response, 421, 'text/plain', 'Use the relay LAN address.');
  }
  if (request.method !== 'GET') return reply(response, 405, 'text/plain', 'Method not allowed.');
  if (request.url === '/preview.png' && latestPreview) {
    return reply(response, 200, 'image/png', latestPreview);
  }
  const scene = scenes.find(item => request.url === `/${item.name}.rgb565`);
  if (!scene) return reply(response, 404, 'text/plain', 'Not found.');

  const frame = frames.get(scene.name);
  if (!frame || Date.now() - frame.seenAt > 4000) {
    return reply(response, 503, 'text/plain', 'Waiting for the live feed.');
  }
  if (request.headers['if-none-match'] === frame.tag) {
    response.writeHead(304, { ETag: frame.tag, 'Cache-Control': 'no-store' });
    return response.end();
  }
  const client = request.socket.remoteAddress;
  if (scene.lastClient !== client) {
    console.log(`Sent ${scene.name} to ${client}`);
    scene.lastClient = client;
  }
  return reply(response, 200, 'application/octet-stream', frame.pixels, { ETag: frame.tag });
});

function toRGB565(image, column) {
  const pixels = Buffer.allocUnsafe(size * size * 2);
  for (let y = 0; y < size; y++) {
    for (let x = 0; x < size; x++) {
      const offset = (y * image.width + x + column * size) * 4;
      const r = image.data[offset] >> 3;
      const g = image.data[offset + 1] >> 2;
      const b = image.data[offset + 2] >> 3;
      pixels.writeUInt16LE((r << 11) | (g << 5) | b, (y * size + x) * 2);
    }
  }
  return pixels;
}

async function capture() {
  browser = await chromium.launch({
    channel: 'chrome',
    args: ['--autoplay-policy=no-user-gesture-required', '--disable-background-timer-throttling'],
  });
  const page = await browser.newPage({ viewport: { width: size * scenes.length, height: size }, deviceScaleFactor: 1 });
  await page.addInitScript(layout => {
    localStorage.setItem('web-tuner-staging:seismograph:layout:v2', JSON.stringify(layout));
  }, settings.seismograph);
  await page.route(captureUrl, route => route.fulfill({
    contentType: 'text/html; charset=utf-8',
    body: `<!doctype html><meta charset="utf-8">
      <style>html,body{margin:0;background:#000}body{display:flex}
      iframe{width:240px;height:240px;flex:none;border:0}</style>
      ${scenes.map(({ name, url }) => `<iframe name="${name}" src="${url}" allow="autoplay"></iframe>`).join('')}`,
  }));
  await page.goto(captureUrl, { waitUntil: 'domcontentloaded', timeout: 10000 });

  const lastVideoTime = new Map();
  let lastReady = Date.now();
  while (!stopping) {
    const status = await Promise.all(scenes.map(({ name }) => {
      const frame = page.frame({ name });
      return frame?.evaluate(() => {
        const live = document.querySelector('#feed-status')?.dataset.state === 'live';
        const video = document.querySelector('video');
        return { live, videoTime: video && video.videoWidth && video.readyState >= 2 ? video.currentTime : null };
      }).catch(() => null);
    }));
    const time = Date.now();
    const due = scenes.flatMap((scene, i) => {
      const info = status[i];
      if (!info?.live) return [];
      if (scene.video) {
        if (typeof info.videoTime !== 'number' || info.videoTime === lastVideoTime.get(scene.name)) return [];
        lastVideoTime.set(scene.name, info.videoTime);
      }
      lastReady = time;
      const frame = frames.get(scene.name);
      if (frame) frame.seenAt = time;
      return !frame || time - frame.capturedAt >= scene.refreshMs ? [i] : [];
    });

    if (due.length) {
      const png = await page.screenshot({ timeout: 3000 });
      const image = PNG.sync.read(png);
      if (image.width !== size * scenes.length || image.height !== size) throw new Error('Unexpected capture dimensions');
      latestPreview = png;
      for (const i of due) {
        const { name } = scenes[i];
        const pixels = toRGB565(image, i);
        const previous = frames.get(name);
        const tag = previous?.pixels.equals(pixels) ? previous.tag : `"${name}-${time}"`;
        if (!previous) console.log(`Live source: ${name}`);
        frames.set(name, { seenAt: time, capturedAt: time, pixels, tag });
      }
    } else if (time - lastReady > 25000) {
      throw new Error('All scene feeds stopped advancing');
    }
    await sleep(245);
  }
}

async function run() {
  while (!stopping) {
    try {
      await capture();
    } catch (error) {
      if (!stopping) console.error(`Capture interrupted: ${error.message.split('\n', 1)[0]}`);
    } finally {
      frames.clear();
      latestPreview = undefined;
      if (browser) await browser.close().catch(() => {});
      browser = null;
    }
    if (!stopping) await sleep(2500);
  }
}

function stop() {
  if (stopping) return;
  stopping = true;
  server.close();
  browser?.close().catch(() => {});
}
process.on('SIGINT', stop);
process.on('SIGTERM', stop);
server.on('error', error => { console.error(error.message); process.exitCode = 1; stop(); });
server.listen(port, host, () => {
  console.log(`Web Tuner relay: http://${host}:${port}`);
  run();
});
