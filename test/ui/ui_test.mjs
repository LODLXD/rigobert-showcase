// Test der Weboberflaeche in einem echten Chrome (DevTools-Protokoll) gegen den
// Mock-Server (docker/webui-preview/mock_server.py). Aufruf: test/ui/run_ui_test.sh
// Klickt die wichtigsten Ablaeufe durch, prueft die Anzeige und speichert
// Screenshots nach test/ui/out/.
import { spawn } from 'node:child_process';
import { existsSync, mkdirSync, writeFileSync } from 'node:fs';
const CANDIDATES = [process.env.CHROME, '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  '/usr/bin/google-chrome', '/usr/bin/google-chrome-stable', '/usr/bin/chromium', '/usr/bin/chromium-browser'];
const CHROME = CANDIDATES.find(p => p && existsSync(p));
if (!CHROME) { console.error('Chrome nicht gefunden (Umgebungsvariable CHROME setzen)'); process.exit(2); }
const URL = process.argv[2], OUT = process.argv[3];
mkdirSync(OUT, { recursive: true });
const chrome = spawn(CHROME, ['--headless=new', '--disable-gpu', '--no-sandbox', '--disable-dev-shm-usage', '--no-first-run',
  '--remote-debugging-address=127.0.0.1', '--remote-debugging-port=9333', '--user-data-dir=' + OUT + '/chrome-profile', 'about:blank'],
  { stdio: ['ignore', 'ignore', 'pipe'] });
let chromeErr = '';
chrome.stderr.on('data', d => { chromeErr = (chromeErr + d).slice(-4000); });
const sleep = ms => new Promise(r => setTimeout(r, ms));
let ws, id = 0; const pending = new Map(); const problems = [];
async function connect() {
  for (let i = 0; i < 150; i++) {   // bis 30 s: auf CI-Rechnern startet Chrome langsamer
    try { const t = await (await fetch('http://127.0.0.1:9333/json')).json(); const p = t.find(x => x.type === 'page'); if (p) return p.webSocketDebuggerUrl; } catch {}
    await sleep(200);
  }
  console.error('Chrome (' + CHROME + ') meldet:\n' + chromeErr);
  throw new Error('Chrome nicht erreichbar');
}
function send(method, params = {}) { return new Promise(res => { const i = ++id; pending.set(i, res); ws.send(JSON.stringify({ id: i, method, params })); }); }
async function evalJs(expr) { const r = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true }); return r.result?.result?.value; }
let fails = 0;
function check(c, msg) { console.log((c ? '  ok    ' : '  FEHLER ') + msg); if (!c) fails++; }
async function shot(name, width) {
  await send('Emulation.setDeviceMetricsOverride', { width, height: 1400, deviceScaleFactor: 1, mobile: width < 500 });
  await sleep(400);
  const r = await send('Page.captureScreenshot', { format: 'png', captureBeyondViewport: true });
  writeFileSync(OUT + '/' + name + '.png', Buffer.from(r.result.data, 'base64'));
}
async function waitFor(expr, ms, desc) { const end = Date.now() + ms; while (Date.now() < end) { if (await evalJs(expr)) return true; await sleep(250); } console.log('        (Zeitlimit: ' + desc + ')'); return false; }
async function post(path, body) { return evalJs(`fetch('${path}',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(${JSON.stringify(body)})}).then(r=>r.status)`); }
const $ = s => `document.querySelector('${s}')`;

ws = new WebSocket(await connect());
await new Promise(r => ws.onopen = r);
ws.onmessage = ev => { const m = JSON.parse(ev.data); if (m.id && pending.has(m.id)) { pending.get(m.id)({ result: m.result }); pending.delete(m.id); }
  if (m.method === 'Runtime.exceptionThrown') problems.push('Exception: ' + m.params.exceptionDetails.text + ' ' + (m.params.exceptionDetails.exception?.description || ''));
  if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') problems.push('console.error: ' + m.params.args.map(a => a.value || a.description).join(' ')); };
await send('Runtime.enable'); await send('Page.enable');
await send('Page.navigate', { url: URL });
await waitFor(`/Version \\d/.test(${$('#versionSummary')}.textContent)`, 8000, 'Seite geladen');

console.log('Startzustand (Automatik)');
check(await evalJs(`${$('#btnModeAuto')}.getAttribute('aria-pressed')`) === 'true', 'Automatik ist aktiv markiert');
check(await evalJs(`${$('#btnModeManual')}.textContent`) === 'Handbetrieb', 'Umschalter heisst "Handbetrieb"');
check(await evalJs(`${$('#faultBanner')}.hidden && ${$('#infoBanner')}.hidden`), 'keine Banner');
check(await evalJs(`${$('#btnHome')}.hidden`), 'Referenzfahrt-Button versteckt');
check(await evalJs(`${$('#btnOpen')}.disabled && ${$('#btnClose')}.disabled && !${$('#btnStop')}.disabled`), 'Automatik: Auf/Zu gesperrt, nur STOP bedienbar');
check(await evalJs(`!${$('#autoHint')}.hidden`), 'Automatik: Hinweis zur Sperre sichtbar');
check(await post('/command', { cmd: 'open' }) === 409, 'Automatik: Oeffnen-Befehl wird auch von der Klappe abgelehnt (409)');
await shot('01-auto-desktop', 480); await shot('01-auto-mobil', 390);

console.log('STOP schaltet auf Handbetrieb');
await evalJs(`${$('#btnStop')}.click()`);
check(await waitFor(`${$('#btnModeManual')}.getAttribute('aria-pressed')==='true'`, 4000, 'Handbetrieb'), 'STOP im Stillstand -> Handbetrieb');
check(await evalJs(`!${$('#btnOpen')}.disabled && !${$('#btnClose')}.disabled && ${$('#autoHint')}.hidden`), 'Handbetrieb: Auf/Zu freigegeben');
check(await evalJs(`${$('#pill')}.textContent`) === 'Handbetrieb', 'Pille zeigt "Handbetrieb"');
await evalJs(`${$('#btnOpen')}.click()`);
check(await waitFor(`${$('#statusHeadline')}.textContent==='Geöffnet'`, 8000, 'offen'), 'Oeffnen per Button -> "Geöffnet"');

console.log('Einstellungen');
await evalJs(`${$('#btnSettingsToggle')}.click()`);
await sleep(300);
check(await evalJs(`${$('#cruiseSps')}.value==='500' && ${$('#rampMs')}.value==='50' && ${$('#maxRuntime')}.value==='60'`), 'Felder zeigen 500 / 50 / 60');
check(await evalJs(`${$('#breakaway')}.value==='3'`), 'Losbrech-Zeit zeigt 3 s');
check(await evalJs(`!${$('#keepEnergized')}.checked`), '"Motor bestromt lassen" ist aus (Standby)');
await evalJs(`${$('#maxRuntime')}.value='4'; ${$('#btnSaveSettings')}.click()`);
check(await waitFor(`${$('#saveFeedback')}.textContent.includes('zwischen 5 und 600')`, 3000, 'Fehlertext'), 'Laufzeit 4 s wird abgelehnt');
await evalJs(`${$('#maxRuntime')}.value='5'; ${$('#breakaway')}.value='6'; ${$('#btnSaveSettings')}.click()`);
check(await waitFor(`${$('#saveFeedback')}.textContent.includes('kleiner als die maximale Laufzeit')`, 3000, 'Fehlertext'), 'Losbrech-Zeit >= Laufzeit wird abgelehnt');
await evalJs(`${$('#maxRuntime')}.value='5'; ${$('#breakaway')}.value=''; ${$('#btnSaveSettings')}.click()`);
check(await waitFor(`${$('#saveFeedback')}.textContent.includes('gültige Losbrech-Zeit')`, 3000, 'Fehlertext'), 'leere/ungueltige Losbrech-Zeit wird abgelehnt statt still ersetzt');
await evalJs(`${$('#maxRuntime')}.value='5'; ${$('#breakaway')}.value='1.5'; ${$('#btnSaveSettings')}.click()`);
check(await waitFor(`${$('#saveFeedback')}.textContent==='Gespeichert.'`, 3000, 'gespeichert'), 'Laufzeit 5 s und Losbrech-Zeit 1,5 s gespeichert');
check(await evalJs(`fetch('/config').then(r=>r.json()).then(c=>c.breakawayMs===1500 && c.maxRuntimeS===5)`), 'Klappe hat 1500 ms / 5 s uebernommen');
await shot('02-einstellungen', 480);
await evalJs(`${$('#btnSettingsToggle')}.click()`);

console.log('Fehler E1: Blockade an Startposition');
await post('/_mock', { jam: true });
await evalJs(`${$('#btnClose')}.click()`);
check(await waitFor(`!${$('#faultBanner')}.hidden`, 8000, 'Fehler'), 'Fehler-Banner erscheint');
check(await evalJs(`${$('#faultTitle')}.textContent`) === 'Fehler E1: Blockade an Startposition', 'Titel "Fehler E1: Blockade an Startposition"');
check(await evalJs(`${$('#pill')}.textContent`) === 'Fehler E1', 'Pille zeigt "Fehler E1"');
check(await evalJs(`${$('#btnOpen')}.disabled && ${$('#btnClose')}.disabled && ${$('#btnModeAuto')}.disabled && !${$('#btnStop')}.disabled`), 'Auf/Zu und Automatik gesperrt, STOP bedienbar');
await evalJs(`${$('#btnOpen')}.disabled=false; ${$('#btnOpen')}.click()`);
check(await waitFor(`${$('#cmdFeedback')}.textContent.includes('Fehler aktiv')`, 3000, 'Ablehnung'), 'Befehl trotzdem gesendet -> Klappe lehnt mit Begruendung ab');
await evalJs(`${$('#btnStop')}.click()`);
await sleep(600);
check(await evalJs(`!${$('#faultBanner')}.hidden`), 'STOP hebt den Fehler nicht auf');
await shot('03-fehler-e1', 480);
await post('/_mock', { jam: false });
await evalJs(`${$('#btnAck')}.click()`);
check(await waitFor(`${$('#faultBanner')}.hidden && ${$('#btnModeManual')}.getAttribute('aria-pressed')==='true'`, 4000, 'quittiert'), 'Quittieren -> Banner weg, Handbetrieb');

console.log('Fehler E2: Zielposition nicht erreicht');
await post('/_mock', { stall: 700 });
await evalJs(`${$('#btnClose')}.click()`);
check(await waitFor(`!${$('#faultBanner')}.hidden`, 10000, 'Fehler'), 'Fehler-Banner erscheint nach der maximalen Laufzeit');
check(await evalJs(`${$('#faultTitle')}.textContent`) === 'Fehler E2: Zielposition nicht in der vorgegebenen Zeit erreicht', 'Titel nennt E2');
await shot('03-fehler-e2', 480);
await post('/_mock', { stall: -1 });
await evalJs(`${$('#btnAck')}.click()`);
check(await waitFor(`${$('#faultBanner')}.hidden`, 4000, 'quittiert'), 'quittiert');

console.log('Unbekannte Position / Referenzfahrt');
await post('/_mock', { boot_unknown: true });
check(await waitFor(`!${$('#infoBanner')}.hidden && !${$('#btnHome')}.hidden`, 4000, 'Hinweis'), 'Hinweis + Button "Referenzfahrt starten"');
check(await waitFor(`${$('#infoText')}.textContent.includes('zwischen den Endschaltern')`, 4000, 'Text'), 'Hinweis erklaert den Rueckfall');
check(await evalJs(`${$('#btnModeAuto')}.disabled`), 'Automatik gesperrt, solange Position unbekannt');
await shot('04-referenzfahrt', 480); await shot('04-referenzfahrt-mobil', 390);
await evalJs(`${$('#btnHome')}.click()`);
check(await waitFor(`${$('#statusHeadline')}.textContent==='Geöffnet' && !${$('#btnModeAuto')}.disabled`, 8000, 'referenziert'), 'Referenzfahrt -> offen, Automatik freigegeben');
await evalJs(`${$('#btnModeAuto')}.click()`);
check(await waitFor(`${$('#btnModeAuto')}.getAttribute('aria-pressed')==='true'`, 4000, 'auto'), 'Automatik wieder an');
check(await waitFor(`fetch('/log').then(r=>r.json()).then(l=>l.entries.some(e=>e.e===18))`, 4000, 'Abgleich'), 'Soll-Ist-Abgleich beim Einschalten der Automatik protokolliert');

console.log('Diagnose');
await evalJs(`${$('#diagnose')}.open=true`);
check(await waitFor(`document.querySelectorAll('#logBody tr').length>10`, 4000, 'Log'), 'Protokoll-Tabelle gefuellt');
check(await evalJs(`/\\d\\d\\.\\d\\d\\.\\d{4} \\d\\d:\\d\\d:\\d\\d\\.\\d{3}/.test(document.querySelector('#logBody td').textContent)`), 'Zeitstempel mit Datum und Millisekunden');
check(await evalJs(`[...document.querySelectorAll('#logBody td')].some(td=>td.textContent==='Soll-Ist-Abgleich')`), 'Soll-Ist-Abgleich in Klartext');
check(await evalJs(`[...document.querySelectorAll('#logBody td')].some(td=>td.textContent.includes('E1 – Blockade an Startposition'))`), 'Fehler E1 im Protokoll');
check(await evalJs(`[...document.querySelectorAll('#logBody td')].some(td=>td.textContent.includes('Losbrech-Zeit überschritten'))`), 'Stopp-Grund Losbrech-Zeit im Protokoll');
check(await evalJs(`[...document.querySelectorAll('#logBody td')].some(td=>td.textContent==='Handbetrieb (STOP gedrückt)')`), 'Moduswechsel durch STOP im Protokoll');
check(await evalJs(`[...document.querySelectorAll('#logBody tr.log-error')].length>0`), 'Fehler rot markiert');
check(await evalJs(`${$('#statLed')}.textContent`) === 'leuchtet dauerhaft (GPIO 5)', 'Diagnose zeigt das Muster der System-LED an GPIO 5');
check(await evalJs(`${$('#statBreakaway')}.textContent!=='–'`), 'Diagnose zeigt die letzte Losbrechzeit');
check(await evalJs(`buildCsv(lastLog).split('\\n')[0].startsWith('Nr;Datum/Uhrzeit')`), 'CSV-Export erzeugt Kopfzeile');
await shot('05-diagnose', 480);

console.log(problems.length ? 'Browser-Fehler:\n  ' + problems.join('\n  ') : '  ok    keine JavaScript-Fehler in der Konsole');
if (problems.length) fails++;
chrome.kill(); ws.close();
console.log(fails ? `${fails} FEHLER` : 'Oberflaeche: alle Pruefungen bestanden');
process.exit(fails ? 1 : 0);
