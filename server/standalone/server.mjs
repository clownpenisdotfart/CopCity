// Runs the copcity.net website and the drone data API on your own server.
// Plain HTTP; put a web server with HTTPS (Caddy, nginx, ...) in front.
import http from 'node:http';
import { readFileSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import worker from '../src/index.js';
import { openD1 } from './d1.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const MAX_BODY = 512 * 1024;  // the API itself has a lower limit
const DAY_MS = 86400000;
const TYPES = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8',
  '.png': 'image/png', '.svg': 'image/svg+xml', '.ico': 'image/x-icon', '.json': 'application/json',
  '.txt': 'text/plain; charset=utf-8', '.xml': 'application/xml; charset=utf-8',
};

function readBody(req) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    let size = 0;
    req.on('data', c => {
      size += c.length;
      if (size <= MAX_BODY) chunks.push(c);
      else chunks.length = 0;  // keep draining, but hold nothing
    });
    req.on('end', () => resolve(size > MAX_BODY ? null : Buffer.concat(chunks)));
    req.on('error', reject);
  });
}

export function createApp({ dbFile, siteDir = path.join(here, '../../docs'), env = {}, cartoKey = '',
  matomoUrl = '', matomoSiteId = '' }) {
  const db = openD1(dbFile, readFileSync(path.join(here, '../schema.sql'), 'utf8'));
  const workerEnv = { ...env, DB: db };
  const root = path.resolve(siteDir);

  async function api(req, res, url) {
    const body = req.method === 'GET' || req.method === 'HEAD' ? undefined : await readBody(req);
    if (body === null) return send(res, 413, 'application/json', '{"error":"too large"}');
    const headers = {};
    for (const h of ['authorization', 'content-type']) if (req.headers[h]) headers[h] = req.headers[h];
    const r = await worker.fetch(new Request(url, { method: req.method, headers, body }), workerEnv);
    res.writeHead(r.status, Object.fromEntries(r.headers));
    res.end(Buffer.from(await r.arrayBuffer()));
  }

  async function site(req, res, url) {
    if (req.method !== 'GET' && req.method !== 'HEAD') return send(res, 405, 'text/plain', 'Method not allowed');
    let name;
    try {
      name = decodeURIComponent(url.pathname);
    } catch {
      return send(res, 400, 'text/plain', 'Bad request');
    }
    if (name.endsWith('/')) name += 'index.html';
    // The page and the API share an address here, so the map needs no other host.
    if (name === '/config.js') {
      return send(res, 200, TYPES['.js'],
        Object.entries({ API: '', CARTO_KEY: cartoKey, MATOMO_URL: matomoUrl, MATOMO_SITE_ID: matomoSiteId })
          .map(([k, v]) => `window.DRONELOG_${k} = ${JSON.stringify(v)};\n`).join(''));
    }
    const type = TYPES[path.extname(name)];
    const file = path.join(root, name);
    if (!type || name.includes('\0') || name.includes('/.') || !file.startsWith(root + path.sep)) {
      return send(res, 404, 'text/plain', 'Not found');
    }
    try {
      send(res, 200, type, await readFile(file));
    } catch {
      send(res, 404, 'text/plain', 'Not found');
    }
  }

  function send(res, status, type, body) {
    res.writeHead(status, {
      'content-type': type,
      'cache-control': status === 200 ? 'public, max-age=300' : 'no-store',
      'x-content-type-options': 'nosniff',
    });
    res.end(body);  // node drops the body for HEAD
  }

  const server = http.createServer(async (req, res) => {
    try {
      const url = new URL(req.url, 'http://localhost');
      await (url.pathname.startsWith('/api/') ? api : site)(req, res, url);
    } catch (e) {
      console.error(e);
      if (!res.headersSent) send(res, 500, 'application/json', '{"error":"server error"}');
      else res.destroy();
    }
  });

  const cleanup = () => worker.scheduled({}, workerEnv).catch(e => console.error('cleanup failed', e));
  cleanup();
  const timer = setInterval(cleanup, DAY_MS);
  timer.unref();
  return {
    server,
    db,
    close: () => new Promise(done => {
      clearInterval(timer);
      server.close(() => { db.close(); done(); });
      server.closeAllConnections();
    }),
  };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const { PORT = '8787', HOST = '127.0.0.1', DB_FILE = 'drone-log.db', NODE_TOKENS = '{}', RETENTION_DAYS = '365',
    ALLOWED_ORIGIN = 'https://copcity.net', CARTO_KEY = '',
    MATOMO_URL = '', MATOMO_SITE_ID = '' } = process.env;
  let tokens;
  try {
    tokens = JSON.parse(NODE_TOKENS || '{}');
  } catch {
    console.error('NODE_TOKENS is not valid JSON. Expected {"token": "station-name"}.');
    process.exit(1);
  }
  if (!(Number(RETENTION_DAYS) > 0)) {
    console.error('RETENTION_DAYS must be a number above 0.');
    process.exit(1);
  }
  if (MATOMO_URL && !/^https:\/\/\S+$/.test(MATOMO_URL.trim())) {
    console.error('MATOMO_URL must start with https://, or be left empty.');
    process.exit(1);
  }
  const app = createApp({ dbFile: DB_FILE, cartoKey: CARTO_KEY.trim(), matomoUrl: MATOMO_URL.trim(),
    matomoSiteId: MATOMO_SITE_ID.trim(), env: { NODE_TOKENS: JSON.stringify(tokens), RETENTION_DAYS, ALLOWED_ORIGIN } });
  app.server.listen(Number(PORT), HOST, () =>
    console.log(`drone-log on http://${HOST}:${PORT}, ${Object.keys(tokens).length} station token(s)`));
  for (const sig of ['SIGINT', 'SIGTERM']) process.on(sig, () => app.close().then(() => process.exit(0)));
}
