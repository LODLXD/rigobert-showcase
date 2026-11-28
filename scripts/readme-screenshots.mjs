// Takes the README screenshot of the web UI in headless Chrome (DevTools
// protocol). Called by scripts/readme-screenshots.sh, which starts the mock
// server first. Refuses to run against anything but the local mock.
import { spawn } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const CANDIDATES = [process.env.CHROME, '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  '/usr/bin/google-chrome', '/usr/bin/google-chrome-stable', '/usr/bin/chromium', '/usr/bin/chromium-browser'];
const CHROME = CANDIDATES.find((p) => p && existsSync(p));
if (!CHROME) { console.error('Chrome not found (set CHROME)'); process.exit(2); }

const [URL, OUT] = process.argv.slice(2);
if (!/^http:\/\/127\.0\.0\.1:\d+\/$/.test(URL ?? '')) { console.error('Only the local mock server is allowed'); process.exit(2); }
mkdirSync(OUT, { recursive: true });

const profile = mkdtempSync(join(tmpdir(), 'rigobert-shot-'));
const PORT = 9334;
const chrome = spawn(CHROME, ['--headless=new', '--disable-gpu', '--no-sandbox', '--no-first-run', '--hide-scrollbars',
  `--remote-debugging-port=${PORT}`, `--user-data-dir=${profile}`, 'about:blank'], { stdio: 'ignore' });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

let wsUrl;
for (let i = 0; i < 150 && !wsUrl; i++) {
  try { wsUrl = (await (await fetch(`http://127.0.0.1:${PORT}/json`)).json()).find((t) => t.type === 'page')?.webSocketDebuggerUrl; } catch {}
  if (!wsUrl) await sleep(200);
}
if (!wsUrl) { chrome.kill(); throw new Error('Chrome not reachable'); }

const ws = new WebSocket(wsUrl);
await new Promise((r) => { ws.onopen = r; });
let id = 0; const pending = new Map();
ws.onmessage = (ev) => { const m = JSON.parse(ev.data); if (m.id && pending.has(m.id)) { pending.get(m.id)(m.result); pending.delete(m.id); } };
const send = (method, params = {}) => new Promise((res) => { const i = ++id; pending.set(i, res); ws.send(JSON.stringify({ id: i, method, params })); });
const evalJs = async (expression) => (await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }))?.result?.value;

try {
  await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 560, height: 900, deviceScaleFactor: 2, mobile: false });
  await send('Page.navigate', { url: URL });
  for (let i = 0; i < 40 && !(await evalJs(`/Version \\d/.test(document.getElementById('versionSummary')?.textContent ?? '')`)); i++) await sleep(250);
  await sleep(800);
  // Crop to the visible content plus a margin, so the page background does not dominate.
  const height = await evalJs(`Math.ceil(Math.max(...[...document.body.children].filter((e) => e.offsetParent !== null).map((e) => e.getBoundingClientRect().bottom)) + 48)`);
  const r = await send('Page.captureScreenshot', { format: 'png', clip: { x: 0, y: 0, width: 560, height, scale: 1 } });
  writeFileSync(join(OUT, 'weboberflaeche.png'), Buffer.from(r.data, 'base64'));
  console.log(`Saved ${join(OUT, 'weboberflaeche.png')}`);
} finally {
  ws.close(); chrome.kill(); await sleep(300); rmSync(profile, { recursive: true, force: true });
}
