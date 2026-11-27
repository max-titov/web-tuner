import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';

import app from './src/worker.js';

const html = await readFile(new URL('./src/index.html', import.meta.url), 'utf8');

const server = createServer(async (incoming, outgoing) => {
  try {
    const request = new Request(new URL(incoming.url, 'http://127.0.0.1:8807'), { method: incoming.method });
    const response = await app.fetch(request, html);
    outgoing.writeHead(response.status, Object.fromEntries(response.headers));
    outgoing.end(Buffer.from(await response.arrayBuffer()));
  } catch (error) {
    console.error(error.message);
    if (!outgoing.headersSent) outgoing.writeHead(502);
    outgoing.end();
  }
});
server.listen(8807, '127.0.0.1', () => console.log('Web Tuner grid at http://127.0.0.1:8807/'));
