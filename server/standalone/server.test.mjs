import { after, before, test } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { createApp } from './server.mjs';

const dir = mkdtempSync(path.join(tmpdir(), 'dronelog-'));
const dbFile = path.join(dir, 'test.db');
const opts = { dbFile, cartoKey: 'a"b', matomoUrl: 'https://stats.example/', matomoSiteId: '3', env: { NODE_TOKENS: '{"testtoken":"test-node"}', RETENTION_DAYS: '365', ALLOWED_ORIGIN: 'https://copcity.net' } };
let app, base;

async function start() {
  app = createApp(opts);
  await new Promise(r => app.server.listen(0, '127.0.0.1', r));
  base = `http://127.0.0.1:${app.server.address().port}`;
}
const upload = (body, token = 'testtoken') => fetch(base + '/api/ingest', {
  method: 'POST', headers: { authorization: `Bearer ${token}` }, body: typeof body === 'string' ? body : JSON.stringify(body),
});
const track = { up_ms: 59000, id: 'TEST1', transport: 'ble', rssi: -60, ua_type: 'rotor', status: 'airborne',
  lat: 44.05, lon: -121.31, alt_geo: 1100, height: 40, speed: 5, dir: 90, op_lat: 1.234567, op_lon: 7.654321 };

before(start);
after(async () => { await app.close(); rmSync(dir, { recursive: true }); });

test('rejects a wrong station token', async () => {
  assert.equal((await upload({ uptime_ms: 1, tracks: [] }, 'nope')).status, 401);
});

test('stores a track, shows it live, and never keeps operator location', async () => {
  const r = await upload({ uptime_ms: 60000, tracks: [track, { ...track, lat: null }] });
  assert.deepEqual(await r.json(), { ok: true, stored: 1 });
  const res = await fetch(base + '/api/live?minutes=30');
  assert.equal(res.headers.get('access-control-allow-origin'), 'https://copcity.net');
  const text = await res.text();
  assert.doesNotMatch(text, /1\.234567|7\.654321/);
  const live = JSON.parse(text);
  assert.equal(live.drones[0].id, 'TEST1');
  assert.equal(live.nodes[0].name, 'test-node');
  const row = await app.db.prepare('SELECT * FROM tracks').first();
  assert.ok(!Object.values(row).includes(1.234567));
  const stats = await (await fetch(base + '/api/stats')).json();
  assert.equal(stats.totals.drones, 1);
  assert.equal(stats.hotspots.length, 1);
});

test('a failed batch stores nothing', async () => {
  const ins = app.db.prepare('INSERT INTO nodes (name, last_seen) VALUES (?, ?)');
  await assert.rejects(app.db.batch([ins.bind('half', 1), ins.bind('half', 2)]));
  assert.equal(await app.db.prepare("SELECT name FROM nodes WHERE name = 'half'").first(), null);
});

test('refuses oversized and malformed uploads', async () => {
  assert.equal((await upload('x'.repeat(300 * 1024))).status, 413);
  assert.equal((await upload('x'.repeat(700 * 1024))).status, 413);
  assert.equal((await upload('{')).status, 400);
});

test('serves the website and points the map at this server', async () => {
  const page = await fetch(base + '/');
  assert.equal(page.status, 200);
  assert.match(page.headers.get('content-type'), /text\/html/);
  const config = await (await fetch(base + '/config.js')).text();
  assert.match(config, /DRONELOG_API = ""/);
  assert.match(config, /DRONELOG_CARTO_KEY = "a\\"b";/);
  assert.match(config, /MATOMO_URL = "https:\/\/stats\.example\/";\nwindow\.DRONELOG_MATOMO_SITE_ID = "3";/);
  assert.equal((await fetch(base + '/logs.html')).status, 200);
  assert.equal((await fetch(base + '/vendor/leaflet/leaflet.js')).status, 200);
  assert.equal((await fetch(base + '/robots.txt')).status, 200);
  assert.match((await fetch(base + '/sitemap.xml')).headers.get('content-type'), /xml/);
  assert.equal((await fetch(base + '/missing.html')).status, 404);
});

test('does not serve files outside the website folder', async () => {
  // Raw requests, because fetch() tidies up ".." itself.
  for (const p of ['/../server/package.json', '/%2e%2e/server/package.json', '/..%2fserver%2fpackage.json', '/.git/x.json', '/%00.html']) {
    const status = await new Promise((ok, bad) => http.get(base, { path: p }, r => { r.resume(); ok(r.statusCode); }).on('error', bad));
    assert.equal(status, 404, p);
  }
});

test('data survives a restart, and old rows are cleaned up', async () => {
  await app.db.prepare('INSERT INTO tracks (ts, node, drone, lat, lon) VALUES (?, ?, ?, ?, ?)')
    .bind(Date.now() - 400 * 86400000, 'test-node', 'OLD', 44, -121).run();
  await app.close();
  await start();
  const { results } = await app.db.prepare('SELECT DISTINCT drone FROM tracks').all();
  assert.deepEqual(results.map(r => r.drone), ['TEST1']);
});
