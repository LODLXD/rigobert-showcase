const doorFrame = document.getElementById('frame');
const arrowTrack = document.getElementById('arrowTrack');
const pill = document.getElementById('pill');
const statusHeadline = document.getElementById('statusHeadline');
const statusSub = document.getElementById('statusSub');
const dotClosed = document.getElementById('dotClosed');
const dotOpen = document.getElementById('dotOpen');

const btnOpen = document.getElementById('btnOpen');
const btnClose = document.getElementById('btnClose');
const btnStop = document.getElementById('btnStop');
const cmdFeedback = document.getElementById('cmdFeedback');

const btnModeAuto = document.getElementById('btnModeAuto');
const btnModeManual = document.getElementById('btnModeManual');
const faultBanner = document.getElementById('faultBanner');
const faultTitle = document.getElementById('faultTitle');
const faultText = document.getElementById('faultText');
const autoHint = document.getElementById('autoHint');
const btnAck = document.getElementById('btnAck');
const infoBanner = document.getElementById('infoBanner');
const infoText = document.getElementById('infoText');
const btnHome = document.getElementById('btnHome');

const btnSettingsToggle = document.getElementById('btnSettingsToggle');
const settingsPanel = document.getElementById('settingsPanel');

const locationInput = document.getElementById('locationInput');
const cityList = document.getElementById('cityList');
const latitudeInput = document.getElementById('latitude');
const longitudeInput = document.getElementById('longitude');
const openOffsetInput = document.getElementById('openOffset');
const closeOffsetInput = document.getElementById('closeOffset');
const cruiseSpsInput = document.getElementById('cruiseSps');
const rampMsInput = document.getElementById('rampMs');
const maxRuntimeInput = document.getElementById('maxRuntime');
const breakawayInput = document.getElementById('breakaway');
const invertDirectionInput = document.getElementById('invertDirection');
const keepEnergizedInput = document.getElementById('keepEnergized');
const softLandingInput = document.getElementById('softLanding');
const travelInfo = document.getElementById('travelInfo');
const btnSaveSettings = document.getElementById('btnSaveSettings');
const saveFeedback = document.getElementById('saveFeedback');

const diagnose = document.getElementById('diagnose');
const statOpens = document.getElementById('statOpens');
const statCloses = document.getElementById('statCloses');
const statSteps = document.getElementById('statSteps');
const statLastMove = document.getElementById('statLastMove');
const statTravel = document.getElementById('statTravel');
const statUptime = document.getElementById('statUptime');
const statBreakaway = document.getElementById('statBreakaway');
const statLed = document.getElementById('statLed');
const btnLogRefresh = document.getElementById('btnLogRefresh');
const btnLogCsv = document.getElementById('btnLogCsv');
const logMeta = document.getElementById('logMeta');
const logBody = document.getElementById('logBody');

const versionSummary = document.getElementById('versionSummary');
const versionList = document.getElementById('versionList');

let versionShown = false;
let lastStatus = null;
let lastLog = null;

// Kurzer, manuell gepflegter Versionsverlauf fuers Footer. Reihenfolge:
// neueste zuerst. Die aktuelle Version selbst kommt vom ESP32 (/status),
// damit im Zweifel die tatsaechlich laufende Firmware-Version angezeigt wird.
const VERSION_HISTORY = [
  { version: '2.2.1', note: 'Standard-Standort ist jetzt Stuttgart (Stadtmitte); Projekt als öffentliches Repo neu aufgesetzt' },
  { version: '2.2.0', note: 'Eine einzige System-LED an GPIO 5: Automatik dauerhaft an, Handbetrieb kurz aufblitzen, Fehler langsam blinken' },
  { version: '2.1.0', note: 'Handbetrieb statt Manuell, Fehler-Modus mit Fehlercodes E1–E4, zweistufiger Schutz (Losbrech-Zeit + maximale Laufzeit), Status-LED als eigener Task, Auf/Zu in Automatik gesperrt, STOP schaltet auf Handbetrieb, sofortiger Soll-Ist-Abgleich' },
  { version: '2.0.0', note: 'Betriebsmodi Automatik/Manuell/Störung mit Quittieren, Referenzfahrt, Selbstkorrektur nach Neustart, Laufzeit-Überwachung in Sekunden, Watchdog, Diagnose-Protokoll (500 Einträge) und Zähler' },
  { version: '1.6.0', note: 'Sicherheit: Steuerung nur per POST (kein Auslösen aus fremden Webseiten), Token wird nicht mehr ausgeliefert, Zeitplan wiederholt nach Störung' },
  { version: '1.5.0', note: 'Motor leiser: Schritte per Hardware-Timer, Anlauframpe, einstellbare Reisegeschwindigkeit, sanftes Anhalten' },
  { version: '1.4.1', note: 'Zuverlässigkeit: STOP wirkt sofort, kein Auf-/Zufahren nach Neustart, Einstellungen bleiben bei Updates erhalten, Endschalter entprellt' },
  { version: '1.4.0', note: 'Motor-Standby: Treiber nach Fahrt stromlos (spart Strom, weniger Wärme), abschaltbar' },
  { version: '1.3.0', note: 'PowerLED, Motor-Einstellungen (Geschwindigkeit, Sicherheits-Schritte, Drehrichtung), Versionsverlauf' },
  { version: '1.2.0', note: 'Kritische Fixes (Zeitplan-Befehle, WLAN-Boot), optionales API-Token, Status-/Störungs-LED vorbereitet' },
  { version: '1.1.0', note: 'WLAN-Heimnetz, automatischer Zeitplan nach Sonnenauf-/untergang, neues Webinterface' },
  { version: '1.0.0', note: 'Erste Version: manuelle Steuerung, Endschalter, Sicherheitsabschaltung' },
];

// Fehlercodes (wie main/control_logic.c, ctrl_fault_code)
const FAULTS = {
  breakaway: { code: 'E1', title: 'Blockade an Startposition',
    text: 'Der Endschalter an der Startposition wurde in der Losbrech-Zeit nicht frei – die Klappe hat sich nicht gelöst (festgefroren, verklemmt, Motor dreht durch).' },
  timeout: { code: 'E2', title: 'Zielposition nicht in der vorgegebenen Zeit erreicht',
    text: 'Die Klappe ist losgefahren, hat den Ziel-Endschalter aber nicht in der maximalen Laufzeit erreicht (klemmt unterwegs, Endschalter oder Verkabelung prüfen).' },
  endstops: { code: 'E3', title: 'Beide Endschalter gleichzeitig betätigt',
    text: 'Oben und unten melden gleichzeitig – Endschalter und Verkabelung prüfen.' },
  driver: { code: 'E4', title: 'Motortreiber',
    text: 'Der Motortreiber konnte nicht gestartet werden.' },
};

const LED_PATTERNS = { on: 'leuchtet dauerhaft', flash: 'blitzt kurz auf (alle 1,6 s)', blink: 'blinkt langsam (0,5 s an/aus)' };

// ---------------------------------------------------------------------------
// Optionales API-Token: wird NICHT vom Geraet ausgeliefert, sondern einmalig im
// Browser eingegeben und hier gemerkt (localStorage - kann in privaten Fenstern
// fehlen, dann wird eben jedes Mal gefragt).
// ---------------------------------------------------------------------------
const TOKEN_STORAGE_KEY = 'rigobert-token';

function loadToken() {
  try {
    return localStorage.getItem(TOKEN_STORAGE_KEY) || '';
  } catch (e) {
    return '';
  }
}

function storeToken(token) {
  try {
    if (token) {
      localStorage.setItem(TOKEN_STORAGE_KEY, token);
    } else {
      localStorage.removeItem(TOKEN_STORAGE_KEY);
    }
  } catch (e) {
    // ignorieren
  }
}

// fetch mit Token-Header. Antwortet die Klappe mit 401, wird einmal nach dem
// Token gefragt und die Anfrage wiederholt.
async function authFetch(url, options) {
  const opts = Object.assign({}, options);
  opts.headers = Object.assign({}, opts.headers);

  const known = loadToken();
  if (known) {
    opts.headers['X-Auth-Token'] = known;
  }

  let res = await fetch(url, opts);
  if (res.status === 401) {
    const entered = window.prompt('Für diese Klappe ist ein Zugangs-Token eingerichtet. Bitte eingeben:');
    if (entered && entered.trim()) {
      opts.headers['X-Auth-Token'] = entered.trim();
      res = await fetch(url, opts);
      storeToken(res.status === 401 ? '' : entered.trim());
    }
  }
  return res;
}

// POST mit JSON. Liefert { ok, status, text } - text ist die Begruendung der
// Klappe bei Ablehnung (z. B. "Fehler aktiv - bitte zuerst quittieren").
async function postJson(url, payload) {
  const res = await authFetch(url, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload),
  });
  let text = '';
  if (!res.ok) {
    text = await res.text().catch(function () { return ''; });
  }
  return { ok: res.ok, status: res.status, text: text };
}

// Die Klappe antwortet ohne Umlaute (ae/oe/ue) - fuer die Anzeige zurueckwandeln.
function prettyText(text) {
  return String(text || '')
    .replace(/moeglich/g, 'möglich').replace(/faehrt/g, 'fährt').replace(/betaetigt/g, 'betätigt')
    .replace(/Oeffnen/g, 'Öffnen').replace(/Schliessen/g, 'Schließen').replace(/ausserhalb/g, 'außerhalb')
    .replace(/Laengengrad/g, 'Längengrad').replace(/ueltig/g, 'ültig');
}

function errorMessage(result) {
  if (result.status === 401) return 'Token fehlt oder ist falsch.';
  if (result.status === 503) return 'Die Klappe ist gerade beschäftigt – bitte gleich noch einmal.';
  if (result.text) return prettyText(result.text);
  return 'Fehlgeschlagen (' + result.status + ').';
}

let cmdFeedbackTimer = null;

function showCommandFeedback(text) {
  cmdFeedback.textContent = text;
  clearTimeout(cmdFeedbackTimer);
  cmdFeedbackTimer = setTimeout(function () { cmdFeedback.textContent = ''; }, 5000);
}

// Befehle gehen als POST mit JSON-Inhalt raus: so kann eine fremde Webseite sie
// nicht im Hintergrund ausloesen (der Browser verlangt dafuer eine Freigabe, die
// die Klappe nie erteilt).
async function sendCommand(cmd) {
  try {
    const result = await postJson('/command', { cmd: cmd });
    if (result.ok) {
      cmdFeedback.textContent = '';
    } else {
      showCommandFeedback(errorMessage(result));
    }
    refreshStatus();
  } catch (err) {
    console.error('Command error', err);
    showCommandFeedback('Keine Verbindung zur Klappe.');
  }
}

async function setMode(mode) {
  try {
    const result = await postJson('/mode', { mode: mode });
    if (result.ok) {
      cmdFeedback.textContent = '';
    } else {
      showCommandFeedback(errorMessage(result));
    }
    refreshStatus();
  } catch (err) {
    console.error('Mode error', err);
    showCommandFeedback('Keine Verbindung zur Klappe.');
  }
}

// Staedte-Auswahl statt roher Koordinaten - deckt die meisten deutschsprachigen
// Standorte gut genug ab (Sonnenauf-/untergang aendert sich ueber wenige
// Kilometer kaum). Wer nicht dabei ist, kann unten manuell Koordinaten eintragen.
const CITY_COORDS = {
  'Berlin': [52.5200, 13.4050], 'Hamburg': [53.5511, 9.9937], 'München': [48.1351, 11.5820],
  'Köln': [50.9375, 6.9603], 'Frankfurt am Main': [50.1109, 8.6821], 'Stuttgart': [48.7758, 9.1829],
  'Düsseldorf': [51.2277, 6.7735], 'Leipzig': [51.3397, 12.3731], 'Dortmund': [51.5136, 7.4653],
  'Essen': [51.4556, 7.0116], 'Bremen': [53.0793, 8.8017], 'Dresden': [51.0504, 13.7373],
  'Hannover': [52.3759, 9.7320], 'Nürnberg': [49.4521, 11.0767], 'Duisburg': [51.4344, 6.7623],
  'Bochum': [51.4818, 7.2162], 'Wuppertal': [51.2562, 7.1508], 'Bielefeld': [52.0302, 8.5325],
  'Bonn': [50.7374, 7.0982], 'Münster': [51.9607, 7.6261], 'Karlsruhe': [49.0069, 8.4037],
  'Mannheim': [49.4875, 8.4660], 'Augsburg': [48.3705, 10.8978], 'Wiesbaden': [50.0782, 8.2398],
  'Mönchengladbach': [51.1805, 6.4428], 'Gelsenkirchen': [51.5177, 7.0857], 'Braunschweig': [52.2689, 10.5268],
  'Chemnitz': [50.8278, 12.9214], 'Kiel': [54.3233, 10.1228], 'Aachen': [50.7753, 6.0839],
  'Halle (Saale)': [51.4964, 11.9683], 'Magdeburg': [52.1205, 11.6276], 'Freiburg im Breisgau': [47.9990, 7.8421],
  'Krefeld': [51.3388, 6.5853], 'Lübeck': [53.8655, 10.6866], 'Oberhausen': [51.4963, 6.8638],
  'Erfurt': [50.9848, 11.0299], 'Mainz': [49.9929, 8.2473], 'Rostock': [54.0887, 12.1400],
  'Kassel': [51.3127, 9.4797], 'Saarbrücken': [49.2402, 6.9969], 'Potsdam': [52.3906, 13.0645],
  'Ludwigshafen am Rhein': [49.4741, 8.4325], 'Oldenburg': [53.1435, 8.2146], 'Osnabrück': [52.2799, 8.0472],
  'Leverkusen': [51.0459, 6.9891], 'Heidelberg': [49.3988, 8.6724], 'Darmstadt': [49.8728, 8.6512],
  'Regensburg': [49.0134, 12.1016], 'Würzburg': [49.7913, 9.9534], 'Ingolstadt': [48.7665, 11.4257],
  'Wolfsburg': [52.4227, 10.7865], 'Ulm': [48.4011, 9.9876], 'Heilbronn': [49.1427, 9.2109],
  'Göttingen': [51.5413, 9.9158], 'Trier': [49.7499, 6.6371], 'Koblenz': [50.3569, 7.5890],
  'Jena': [50.9271, 11.5892], 'Flensburg': [54.7937, 9.4464], 'Passau': [48.5665, 13.4312],
  'Wien': [48.2082, 16.3738], 'Graz': [47.0707, 15.4395], 'Linz': [48.3069, 14.2858],
  'Salzburg': [47.8095, 13.0550], 'Innsbruck': [47.2692, 11.4041],
  'Zürich': [47.3769, 8.5417], 'Bern': [46.9480, 7.4474], 'Basel': [47.5596, 7.5886],
  'Genf': [46.2044, 6.1432], 'Luzern': [47.0502, 8.3093],
};

function populateCityList() {
  Object.keys(CITY_COORDS).sort().forEach(function (name) {
    const option = document.createElement('option');
    option.value = name;
    cityList.appendChild(option);
  });
}

// Findet die Stadt, deren gespeicherte Koordinaten am naechsten an lat/lon
// liegen (fuer die Anzeige nach dem Laden), oder null bei zu grosser Abweichung.
function findNearestCity(lat, lon) {
  let best = null;
  let bestDist = Infinity;
  for (const [name, coords] of Object.entries(CITY_COORDS)) {
    const dist = Math.hypot(coords[0] - lat, coords[1] - lon);
    if (dist < bestDist) {
      bestDist = dist;
      best = name;
    }
  }
  return bestDist <= 0.05 ? best : null; // ~5km Toleranz
}

// Grossschreibung tolerant behandeln
function lookupCity(name) {
  const trimmed = name.trim();
  if (CITY_COORDS[trimmed]) return CITY_COORDS[trimmed];
  const lower = trimmed.toLowerCase();
  const key = Object.keys(CITY_COORDS).find(function (k) { return k.toLowerCase() === lower; });
  return key ? CITY_COORDS[key] : null;
}

// ---------------------------------------------------------------------------
// Statusanzeige
// ---------------------------------------------------------------------------

// Waehrend "opening"/"closing" schon die Zielposition setzen, damit die Tuer
// einmal langsam in die richtige Richtung faehrt statt hin und her zu wippen.
function applyFrameState(state, position) {
  doorFrame.classList.remove('state-open', 'state-closed');
  const target = state === 'opening' ? 'open'
               : state === 'closing' ? 'closed'
               : position;
  doorFrame.classList.add(target === 'open' ? 'state-open' : 'state-closed');
}

function applyArrow(state) {
  arrowTrack.classList.remove('visible', 'arrow-open', 'arrow-close');
  if (state === 'opening') {
    arrowTrack.classList.add('visible', 'arrow-open');
  } else if (state === 'closing') {
    arrowTrack.classList.add('visible', 'arrow-close');
  }
}

function applyPill(data) {
  let text;
  let ready = false;
  if (data.state === 'opening') {
    text = 'öffnet…';
  } else if (data.state === 'closing') {
    text = 'schließt…';
  } else if (data.mode === 'fault') {
    text = data.faultCode ? 'Fehler ' + data.faultCode : 'Fehler';
  } else if (data.retryPending) {
    text = 'Neuer Versuch…';
  } else {
    text = data.mode === 'auto' ? 'Automatik' : 'Handbetrieb';
    ready = true;
  }
  pill.textContent = text;
  pill.classList.toggle('ready', ready);
}

function applyStatusHero(data) {
  if (data.state === 'opening') {
    statusHeadline.textContent = 'Öffnet gerade…';
  } else if (data.state === 'closing') {
    statusHeadline.textContent = 'Schließt gerade…';
  } else if (data.position === 'open') {
    statusHeadline.textContent = 'Geöffnet';
  } else if (data.position === 'closed') {
    statusHeadline.textContent = 'Geschlossen';
  } else {
    statusHeadline.textContent = 'Position unbekannt';
  }

  if (data.mode === 'fault') {
    statusSub.textContent = 'Fehler ' + (data.faultCode || '') + ' – Klappe gesperrt';
  } else if (data.mode !== 'auto') {
    statusSub.textContent = 'Handbetrieb – Zeitplan ist aus';
  } else if (data.autoWaitingForTime) {
    statusSub.textContent = 'Automatik – Soll-Ist-Abgleich wartet auf die Uhrzeit (Internet/NTP)…';
  } else if (data.nextOpen && data.nextClose) {
    statusSub.textContent = 'Automatik · heute: öffnet ' + data.nextOpen + ' Uhr · schließt ' + data.nextClose + ' Uhr';
  } else {
    statusSub.textContent = 'Automatik – Uhrzeit wird synchronisiert…';
  }
}

function applyMode(data) {
  const moving = data.state === 'opening' || data.state === 'closing';
  btnModeAuto.setAttribute('aria-pressed', String(data.mode === 'auto'));
  btnModeManual.setAttribute('aria-pressed', String(data.mode === 'manual'));
  btnModeAuto.disabled = data.mode === 'fault' || (data.mode !== 'auto' && !data.canAuto);
  btnModeManual.disabled = data.mode === 'fault';
  btnModeAuto.title = btnModeAuto.disabled && data.mode !== 'fault'
    ? 'Erst möglich, wenn die Position bekannt ist (Referenzfahrt)' : '';

  // Auf/Zu nur im Handbetrieb; in Automatik und bei Fehler gesperrt. STOP bleibt immer bedienbar.
  const handBetrieb = data.mode === 'manual';
  btnOpen.disabled = moving || !handBetrieb;
  btnClose.disabled = moving || !handBetrieb;
  const lockTitle = data.mode === 'auto' ? 'Gesperrt: Automatik aktiv – erst auf Handbetrieb umschalten'
                  : data.mode === 'fault' ? 'Gesperrt: Fehler – bitte quittieren' : '';
  btnOpen.title = lockTitle || 'Öffnen';
  btnClose.title = lockTitle || 'Schließen';
  autoHint.hidden = data.mode !== 'auto';
}

function applyBanners(data) {
  const moving = data.state === 'opening' || data.state === 'closing';

  faultBanner.hidden = data.mode !== 'fault';
  if (data.mode === 'fault') {
    const f = FAULTS[data.fault];
    faultTitle.textContent = f ? 'Fehler ' + f.code + ': ' + f.title : 'Fehler' + (data.faultCode ? ' ' + data.faultCode : '');
    faultText.textContent = f ? f.text : (data.faultText || 'Unbekannter Fehler.');
  }

  let info = '';
  let showHome = false;
  if (data.mode === 'manual' && data.position === 'unknown' && !moving) {
    info = data.fellBack
      ? 'Die Klappe stand beim Einschalten zwischen den Endschaltern. Aus Sicherheitsgründen fährt sie nicht von selbst los. Bitte Referenzfahrt starten und danach Automatik wieder einschalten.'
      : 'Position unbekannt. Für den Automatik-Modus bitte eine Referenzfahrt starten (die Klappe fährt nach oben bis zum Endschalter).';
    showHome = true;
  } else if (data.mode === 'manual' && data.fellBack) {
    info = 'Vor dem Neustart war Automatik aktiv – bitte wieder einschalten, wenn gewünscht.';
  } else if (data.retryPending) {
    const min = Math.max(1, Math.round((data.retryInS || 0) / 60));
    info = 'Die Klappe hat ihr Ziel nicht erreicht. Neuer Versuch ' + data.retriesUsed + '/' + data.retryMax +
           ' in etwa ' + min + ' Min. Danach geht sie in den Fehler-Modus.';
  }
  infoBanner.hidden = !info;
  infoText.textContent = info;
  btnHome.hidden = !showHome;
  btnHome.disabled = moving;
}

function formatDuration(ms) {
  if (!ms) return '–';
  return (ms / 1000).toLocaleString('de-DE', { minimumFractionDigits: 1, maximumFractionDigits: 1 }) + ' s';
}

function formatUptime(s) {
  if (s == null) return '–';
  const d = Math.floor(s / 86400);
  const h = Math.floor((s % 86400) / 3600);
  const m = Math.floor((s % 3600) / 60);
  if (d > 0) return d + ' d ' + h + ' h';
  if (h > 0) return h + ' h ' + m + ' min';
  return m + ' min';
}

function applyStats(data) {
  const c = data.counters || {};
  statOpens.textContent = (c.opens ?? 0).toLocaleString('de-DE');
  statCloses.textContent = (c.closes ?? 0).toLocaleString('de-DE');
  statSteps.textContent = (c.steps ?? 0).toLocaleString('de-DE');
  statLastMove.textContent = formatDuration(data.lastMoveMs);
  statTravel.textContent = data.travelSteps ? data.travelSteps.toLocaleString('de-DE') + ' Schritte' : 'noch nicht';
  statUptime.textContent = formatUptime(data.uptimeS);
  statBreakaway.textContent = data.lastBreakawayMs ? formatDurationMs(data.lastBreakawayMs) : '–';
  const led = data.led || {};
  statLed.textContent = led.gpio >= 0 ? (LED_PATTERNS[led.pattern] || led.pattern) + ' (GPIO ' + led.gpio + ')' : 'keine';
}

function formatDurationMs(ms) {
  return (ms / 1000).toLocaleString('de-DE', { minimumFractionDigits: 2, maximumFractionDigits: 2 }) + ' s';
}

// Versionsverlauf im Footer einmalig befuellen, sobald die laufende Version
// vom ESP32 bekannt ist.
function applyVersion(version) {
  if (versionShown || !version) return;
  versionShown = true;
  versionSummary.textContent = 'Version ' + version;
  VERSION_HISTORY.forEach(function (entry) {
    const li = document.createElement('li');
    li.textContent = entry.version + ' – ' + entry.note;
    versionList.appendChild(li);
  });
}

async function refreshStatus() {
  try {
    const res = await fetch('/status');
    if (!res.ok) return;
    const data = await res.json();
    data.state = data.state || 'idle';
    data.position = data.position || 'unknown';
    lastStatus = data;

    dotClosed.classList.toggle('active', !!data.closed);
    dotOpen.classList.toggle('active', !!data.open);

    applyFrameState(data.state, data.position);
    applyArrow(data.state);
    applyPill(data);
    applyStatusHero(data);
    applyMode(data);
    applyBanners(data);
    applyStats(data);
    applyVersion(data.version);
  } catch (err) {
    console.error('Status error', err);
  }
}

// ---------------------------------------------------------------------------
// Einstellungen
// ---------------------------------------------------------------------------

async function loadSettings() {
  try {
    const res = await fetch('/config');
    if (!res.ok) return;
    const data = await res.json();

    openOffsetInput.value = data.openOffsetMin ?? 0;
    closeOffsetInput.value = data.closeOffsetMin ?? 0;
    cruiseSpsInput.value = data.cruiseSps ?? 500;
    rampMsInput.value = data.rampMs ?? 50;
    maxRuntimeInput.value = data.maxRuntimeS ?? 60;
    breakawayInput.value = (data.breakawayMs ?? 3000) / 1000;
    invertDirectionInput.checked = !!data.invertDirection;
    keepEnergizedInput.checked = !!data.keepMotorEnergized;
    softLandingInput.checked = !!data.softLanding;
    if (data.travelSteps > 0) {
      travelInfo.textContent = 'Gelernte Strecke: ' + data.travelSteps + ' Schritte. Die Klappe bremst kurz vor dem Endschalter ab, das gibt weniger Anschlag-Geräusch.';
    }

    const lat = data.latitude ?? 0;
    const lon = data.longitude ?? 0;
    const nearestCity = (lat || lon) ? findNearestCity(lat, lon) : null;
    if (nearestCity) {
      locationInput.value = nearestCity;
    } else if (lat || lon) {
      latitudeInput.value = lat;
      longitudeInput.value = lon;
      document.querySelector('.manual-location').open = true;
    }
  } catch (err) {
    console.error('Config error', err);
  }
}

function rangeError(value, min, max, label, unit) {
  if (!isNaN(value) && (value < min || value > max)) {
    return label + ' muss zwischen ' + min + ' und ' + max + (unit ? ' ' + unit : '') + ' liegen.';
  }
  return null;
}

async function saveSettings() {
  let lat = parseFloat(latitudeInput.value);
  let lon = parseFloat(longitudeInput.value);
  const cruiseSps = parseInt(cruiseSpsInput.value, 10);
  const rampMs = parseInt(rampMsInput.value, 10);
  const maxRuntime = parseInt(maxRuntimeInput.value, 10);
  const breakaway = parseFloat(String(breakawayInput.value).replace(',', '.'));

  const cityMatch = lookupCity(locationInput.value);
  if (cityMatch) {
    [lat, lon] = cityMatch;
  }

  const problem = (isNaN(lat) || isNaN(lon)) ? 'Bitte einen Ort auswählen oder Koordinaten eingeben.'
    : isNaN(breakaway) ? 'Bitte eine gültige Losbrech-Zeit in Sekunden eingeben (z. B. 3 oder 1,5).'
    : isNaN(maxRuntime) ? 'Bitte eine gültige maximale Laufzeit in Sekunden eingeben.'
    : rangeError(lat, -90, 90, 'Breitengrad')
    || rangeError(lon, -180, 180, 'Längengrad')
    || rangeError(cruiseSps, 20, 1500, 'Reisegeschwindigkeit', 'Schritte/s')
    || rangeError(rampMs, 0, 2000, 'Beschleunigung', 'ms')
    || rangeError(maxRuntime, 5, 600, 'Maximale Laufzeit', 's')
    || rangeError(breakaway, 0.5, 30, 'Losbrech-Zeit', 's')
    || (!isNaN(breakaway) && !isNaN(maxRuntime) && breakaway >= maxRuntime
        ? 'Die Losbrech-Zeit muss kleiner als die maximale Laufzeit sein.' : null);
  if (problem) {
    saveFeedback.textContent = problem;
    return;
  }

  const payload = {
    latitude: lat,
    longitude: lon,
    openOffsetMin: parseInt(openOffsetInput.value, 10) || 0,
    closeOffsetMin: parseInt(closeOffsetInput.value, 10) || 0,
    cruiseSps: isNaN(cruiseSps) ? 500 : cruiseSps,
    rampMs: isNaN(rampMs) ? 50 : rampMs,
    maxRuntimeS: maxRuntime,
    breakawayMs: Math.round(breakaway * 1000),
    invertDirection: invertDirectionInput.checked,
    keepMotorEnergized: keepEnergizedInput.checked,
    softLanding: softLandingInput.checked,
  };

  btnSaveSettings.disabled = true;
  saveFeedback.textContent = 'Speichert…';
  try {
    const result = await postJson('/config', payload);
    saveFeedback.textContent = result.ok ? 'Gespeichert.' : 'Fehler beim Speichern: ' + errorMessage(result);
  } catch (err) {
    saveFeedback.textContent = 'Fehler beim Speichern.';
    console.error('Save error', err);
  } finally {
    btnSaveSettings.disabled = false;
    setTimeout(function () { saveFeedback.textContent = ''; }, 4000);
  }
}

// ---------------------------------------------------------------------------
// Diagnose-Protokoll (GET /log). Die Klappe liefert nur Zahlen, die Texte
// entstehen hier - die Nummern muessen zu rlog.h/control_logic.h/main.c passen.
// ---------------------------------------------------------------------------

const CMD_NAMES = { 1: 'Öffnen', 2: 'Schließen', 3: 'STOP', 4: 'Referenzfahrt', 5: 'Quittieren' };
const SOURCE_NAMES = { 0: 'Weboberfläche', 1: 'Zeitplan', 2: 'Selbstkorrektur', 3: 'Wiederholung' };
const MODE_NAMES = { 0: 'Handbetrieb', 1: 'Automatik', 2: 'Fehler' };
const MODE_REASONS = { 0: 'beim Start', 1: 'Rückfall: Position beim Start unbekannt', 2: 'Umschalter', 3: 'Fehler', 4: 'quittiert', 5: 'STOP gedrückt' };
const FAULT_NAMES = { 1: 'E2 – Zielposition nicht in der vorgegebenen Zeit erreicht', 2: 'E3 – beide Endschalter gleichzeitig betätigt', 3: 'E4 – Motortreiber', 4: 'E1 – Blockade an Startposition' };
const REJECT_NAMES = { 1: 'Fehler aktiv', 2: 'im Modus nicht erlaubt (Automatik: nur STOP)', 3: 'Position unbekannt', 4: 'Klappe fährt' };
const STOP_REASONS = { 0: 'Ziel-Endschalter erreicht', 1: 'STOP-Befehl', 2: 'maximale Laufzeit überschritten (E2)', 3: 'beide Endschalter aktiv (E3)', 4: 'Treiberfehler (E4)', 5: 'stand schon am Ziel', 6: 'Losbrech-Zeit überschritten – Endschalter nicht frei (E1)' };
const POS_NAMES = { 0: 'unbekannt', 1: 'offen', 2: 'zu' };
const RESET_REASONS = { 1: 'Einschalten', 2: 'Reset-Taste', 3: 'Software', 4: 'Absturz (Panic)', 5: 'Watchdog (Interrupt)', 6: 'Watchdog (Task)', 7: 'Watchdog', 9: 'Unterspannung (Brownout)' };

// Liefert [Ereignis, Details, Schwere] fuer einen Eintrag
function describeLog(e) {
  switch (e.e) {
    case 1: return ['Neustart', 'Grund: ' + (RESET_REASONS[e.a] || e.a) + ', Firmware ' + Math.floor(e.v / 100) + '.' + Math.floor((e.v % 100) / 10) + '.' + (e.v % 10), e.a >= 4 && e.a <= 9 ? 'warn' : ''];
    case 2: return ['Uhrzeit gestellt', 'per NTP', ''];
    case 3: return ['Befehl empfangen', (CMD_NAMES[e.a] || e.a) + ' (' + (SOURCE_NAMES[e.v] || e.v) + ')', ''];
    case 4: return ['Befehl abgelehnt', (CMD_NAMES[e.a] || e.a) + ': ' + (REJECT_NAMES[e.v] || e.v), 'warn'];
    case 5: return ['Betriebsmodus', (MODE_NAMES[e.a] || e.a) + ' (' + (MODE_REASONS[e.v] || e.v) + ')', e.a === 2 ? 'error' : ''];
    case 6: return ['DIR-Pin', (e.a ? 'HIGH' : 'LOW') + ' → Richtung ' + (e.v ? 'Öffnen' : 'Schließen'), ''];
    case 7: return ['EN-Pin', e.a ? 'Treiber aktiv' : 'Treiber stromlos (Standby)', ''];
    case 8: return ['Motor Start', (e.a ? 'Öffnen' : 'Schließen') + ', ' + e.v + ' Schritte/s, Rampe ' + e.w + ' ms', ''];
    case 9: return ['Motor Stopp', (STOP_REASONS[e.a] || e.a) + (e.a === 5 ? '' : ', ' + e.v + ' Schritte in ' + formatDuration(e.w)), e.a >= 2 && e.a !== 5 ? 'error' : ''];
    case 10: return ['Endschalter oben', e.a ? 'betätigt (Klappe offen)' : 'frei', ''];
    case 11: return ['Endschalter unten', e.a ? 'betätigt (Klappe zu)' : 'frei', ''];
    case 12: return ['Fehler', FAULT_NAMES[e.a] || e.a, 'error'];
    case 13: return ['Fehler quittiert', FAULT_NAMES[e.a] || '', ''];
    case 14: return ['Wiederholung geplant', 'Versuch ' + e.a + ' in ' + Math.round(e.v / 60) + ' Min.' + (FAULT_NAMES[e.w] ? ' (nach ' + FAULT_NAMES[e.w].slice(0, 2) + ')' : ''), 'warn'];
    case 15: return ['Einstellungen', 'gespeichert', ''];
    case 16: return ['Protokoll', e.v + ' Einträge verworfen (Puffer voll)', 'warn'];
    case 17: {
      const ip = [e.v & 255, (e.v >>> 8) & 255, (e.v >>> 16) & 255, (e.v >>> 24) & 255].join('.');
      return ['Netzwerk', e.a ? 'verbunden, IP ' + ip : 'Verbindung verloren', e.a ? '' : 'warn'];
    }
    case 18: {
      const result = e.w === 1 ? 'Fahrt ausgelöst' : e.w === 2 ? 'wartet auf die Uhrzeit (NTP)' : 'steht richtig';
      return ['Soll-Ist-Abgleich', 'Ist: ' + (POS_NAMES[e.a] || e.a) + ', Soll: ' + (POS_NAMES[e.v] || e.v) + ' → ' + result, e.w === 2 ? 'warn' : ''];
    }
    default: return ['Ereignis ' + e.e, 'a=' + e.a + ' v=' + e.v + ' w=' + e.w, ''];
  }
}

function pad(n, len) {
  return String(n).padStart(len || 2, '0');
}

// Zeitstempel: Datum + Uhrzeit mit Millisekunden, oder - solange die Uhr noch
// nicht gestellt war - die Zeit seit dem Einschalten.
function formatLogTime(e) {
  if (e.t > 0) {
    const d = new Date(e.t * 1000 + e.ms);
    return pad(d.getDate()) + '.' + pad(d.getMonth() + 1) + '.' + d.getFullYear() + ' ' +
           pad(d.getHours()) + ':' + pad(d.getMinutes()) + ':' + pad(d.getSeconds()) + '.' + pad(d.getMilliseconds(), 3);
  }
  return '+' + (e.up / 1000).toFixed(3) + ' s nach Start';
}

function renderLog(data) {
  logBody.textContent = '';
  const entries = data.entries || [];
  if (entries.length === 0) {
    const tr = document.createElement('tr');
    const td = document.createElement('td');
    td.colSpan = 3;
    td.textContent = 'Noch keine Einträge.';
    tr.appendChild(td);
    logBody.appendChild(tr);
  }
  entries.forEach(function (e) {
    const [event, details, level] = describeLog(e);
    const tr = document.createElement('tr');
    if (level) tr.className = 'log-' + level;
    [formatLogTime(e), event, details].forEach(function (text) {
      const td = document.createElement('td');
      td.textContent = text;
      tr.appendChild(td);
    });
    logBody.appendChild(tr);
  });
  logMeta.textContent = entries.length + ' Einträge' + (data.persistent ? '' : ' · nur im RAM (Partitionstabelle neu flashen)');
}

async function loadLog() {
  try {
    const res = await fetch('/log');
    if (!res.ok) return;
    lastLog = await res.json();
    renderLog(lastLog);
  } catch (err) {
    logMeta.textContent = 'Protokoll konnte nicht geladen werden.';
    console.error('Log error', err);
  }
}

function csvField(text) {
  const s = String(text);
  return /[;"\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s;
}

// Rohdaten + Klartext als CSV (Semikolon, fuer Excel/LibreOffice), aeltester zuerst
function buildCsv(data) {
  const rows = [['Nr', 'Datum/Uhrzeit', 'Unix-Zeit (ms)', 'ms seit Start', 'Ereignis', 'Details', 'Code', 'a', 'v', 'w']];
  (data.entries || []).slice().reverse().forEach(function (e) {
    const [event, details] = describeLog(e);
    rows.push([e.n, e.t > 0 ? formatLogTime(e) : '', e.t > 0 ? e.t * 1000 + e.ms : '', e.up, event, details, e.e, e.a, e.v, e.w]);
  });
  return rows.map(function (r) { return r.map(csvField).join(';'); }).join('\n') + '\n';
}

async function downloadCsv() {
  if (!lastLog) await loadLog();
  if (!lastLog) return;
  const blob = new Blob(['﻿' + buildCsv(lastLog)], { type: 'text/csv;charset=utf-8' });
  const a = document.createElement('a');
  const now = new Date();
  a.href = URL.createObjectURL(blob);
  a.download = 'rigobert-protokoll-' + now.getFullYear() + pad(now.getMonth() + 1) + pad(now.getDate()) + '-' + pad(now.getHours()) + pad(now.getMinutes()) + '.csv';
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(function () { URL.revokeObjectURL(a.href); }, 1000);
}

// ---------------------------------------------------------------------------

btnOpen.addEventListener('click', function () { sendCommand('open'); });
btnClose.addEventListener('click', function () { sendCommand('close'); });
btnStop.addEventListener('click', function () { sendCommand('stop'); });
btnHome.addEventListener('click', function () { sendCommand('home'); });
btnAck.addEventListener('click', function () { sendCommand('ack'); });
btnModeAuto.addEventListener('click', function () { setMode('auto'); });
btnModeManual.addEventListener('click', function () { setMode('manual'); });
btnSaveSettings.addEventListener('click', saveSettings);
btnLogRefresh.addEventListener('click', loadLog);
btnLogCsv.addEventListener('click', downloadCsv);
diagnose.addEventListener('toggle', function () {
  if (diagnose.open) loadLog();
});

btnSettingsToggle.addEventListener('click', function () {
  const nowOpen = settingsPanel.hidden;
  settingsPanel.hidden = !nowOpen;
  btnSettingsToggle.setAttribute('aria-expanded', String(nowOpen));
});

populateCityList();
loadSettings();
refreshStatus();
setInterval(refreshStatus, 1500);
