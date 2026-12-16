'use strict';
// ESPKey Remote — controls the ESPKey over Web Bluetooth.
// Protocol (firmware BleHandler.h), one write per command:
//   T:<text>  type text      K:<key or combo>  press a key ("KEY_LEFT_CTRL+c")
//   H:<mouse> M:dx,dy | C:L | P:L:1 | S:n     M:<id>  run shortcut     STOP  cancel macro
//   PING · REQ_HASH · REQ_CONFIG   (answers by notification: PONG, HASH:n, CFG_START, CFG_PART:…, CFG_END, CFG_ERROR)

const SERVICE = '6e400001-b5a3-f393-e0a9-e50e24dcca9e';
const RX_CHAR = '6e400002-b5a3-f393-e0a9-e50e24dcca9e';
const TX_CHAR = '6e400003-b5a3-f393-e0a9-e50e24dcca9e';
const TEXT_CHUNK = 18;           // bytes of text per write (fits the default BLE packet)
const $ = (id) => document.getElementById(id);
const capture = (el, e) => { try { capture(el, e); } catch (x) { /* pointer already gone */ } };
const enc = new TextEncoder();
const dec = new TextDecoder();

let device = null, rx = null, tx = null;
let userDisconnect = false;
let syncBuffer = '', syncTimer = null;

// ---------------------------------------------------------------- status & log
function setStatus(text, kind = '') {
  const s = $('statusbar');
  s.textContent = text;
  s.className = 'statusbar' + (kind ? ' ' + kind : '');
}
function log(text) {
  const el = $('log');
  const line = `[${new Date().toLocaleTimeString()}] ${text}\n`;
  el.textContent = (el.textContent + line).split('\n').slice(-200).join('\n');
  el.scrollTop = el.scrollHeight;
}
function setConn(state) {
  const c = $('conn');
  c.className = 'pill ' + (state === 'on' ? 'on' : state === 'busy' ? 'busy' : 'off');
  c.textContent = state === 'on' ? 'Connected' : state === 'busy' ? 'Connecting…' : 'Disconnected';
  const on = state === 'on';
  $('btnStop').hidden = !on;
  $('btnConnect').hidden = on;
  $('btnDisconnect').hidden = !on;
  $('btnSync').disabled = !on;
  $('btnPing').disabled = !on;
}

// ---------------------------------------------------------------- write queue
// Web Bluetooth allows one operation at a time, so everything goes through one queue.
// Mouse moves waiting in the queue are merged into one.
const queue = [];
let writing = false;

function sendCmd(text) {
  queue.push({ text });
  pump();
}
function sendMove(dx, dy) {
  const last = queue[queue.length - 1];
  if (last && last.move) { last.dx += dx; last.dy += dy; }
  else queue.push({ move: true, dx, dy });
  pump();
}
async function pump() {
  if (writing || !rx) return;
  writing = true;
  while (queue.length && rx) {
    const item = queue.shift();
    const text = item.move ? `H:M:${clamp(item.dx)},${clamp(item.dy)}` : item.text;
    if (item.move && !item.dx && !item.dy) continue;
    try {
      const data = enc.encode(text);
      if (item.move && rx.writeValueWithoutResponse) await rx.writeValueWithoutResponse(data);
      else if (rx.writeValueWithResponse) await rx.writeValueWithResponse(data);
      else await rx.writeValue(data);
    } catch (e) {
      log('Send failed: ' + e.message);
      if (!device || !device.gatt.connected) { queue.length = 0; break; }
    }
  }
  writing = false;
}
const clamp = (v) => Math.max(-127, Math.min(127, Math.round(v)));

// Text goes in small pieces (never splitting a character); line breaks become Enter.
function typeText(text) {
  const lines = text.replace(/\r\n?/g, '\n').split('\n');
  lines.forEach((line, i) => {
    let piece = '', bytes = 0;
    for (const ch of line) {
      const n = enc.encode(ch).length;
      if (bytes + n > TEXT_CHUNK) { sendCmd('T:' + piece); piece = ''; bytes = 0; }
      piece += ch; bytes += n;
    }
    if (piece) sendCmd('T:' + piece);
    if (i < lines.length - 1) sendCmd('K:KEY_RETURN');
  });
}
function pressKey(name) { sendCmd('K:' + name); }

// ---------------------------------------------------------------- connection
async function connect() {
  if (!navigator.bluetooth) return;
  try {
    setConn('busy');
    setStatus('Looking for ESPKey… choose it in the list.');
    const dev = await navigator.bluetooth.requestDevice({
      filters: [{ namePrefix: 'ESPKey_BLE_' }],
      optionalServices: [SERVICE],
    });
    await attach(dev);
  } catch (e) {
    setConn('off');
    setStatus(e.name === 'NotFoundError' ? 'No device chosen.' : 'Could not connect: ' + e.message, 'bad');
    log('Connect: ' + e.message);
  }
}

async function attach(dev) {
  device = dev;
  userDisconnect = false;
  device.removeEventListener('gattserverdisconnected', onDisconnected);
  device.addEventListener('gattserverdisconnected', onDisconnected);
  setConn('busy');
  setStatus(`Connecting to ${device.name}…`);
  log('Connecting to ' + device.name);
  const server = await device.gatt.connect();
  const service = await server.getPrimaryService(SERVICE);
  rx = await service.getCharacteristic(RX_CHAR);
  tx = await service.getCharacteristic(TX_CHAR);
  await tx.startNotifications();
  tx.addEventListener('characteristicvaluechanged', onNotify);
  localStorage.setItem('espkey_device', device.name || '');
  $('devName').textContent = `Device: ${device.name}`;
  setConn('on');
  setStatus(`Connected to ${device.name}. Checking shortcuts…`, 'ok');
  log('Connected.');
  sendCmd('REQ_HASH');
}

async function onDisconnected() {
  rx = tx = null;
  queue.length = 0;
  setConn('off');
  if (userDisconnect || !device) { setStatus('Disconnected.'); return; }
  // lost the link: try again a few times (the device may have rebooted)
  for (let i = 1; i <= 5; i++) {
    setConn('busy');
    setStatus(`Connection lost. Reconnecting (${i}/5)…`, 'warn');
    await new Promise((r) => setTimeout(r, 1000 * i));
    try { await attach(device); return; } catch (e) { log('Reconnect failed: ' + e.message); }
  }
  setConn('off');
  setStatus('Connection lost. Tap Connect in the Device tab.', 'bad');
}

function disconnect() {
  userDisconnect = true;
  if (device && device.gatt.connected) device.gatt.disconnect();
}

// Devices allowed before (Chrome keeps the permission): reconnect without the picker.
async function offerReconnect() {
  if (!navigator.bluetooth || !navigator.bluetooth.getDevices) return;
  try {
    const list = await navigator.bluetooth.getDevices();
    const dev = list.find((d) => (d.name || '').startsWith('ESPKey_BLE_'));
    if (!dev) return;
    $('devName').textContent = `Last device: ${dev.name}`;
    $('btnConnect').textContent = `Reconnect to ${dev.name}`;
    $('btnConnect').onclick = () => attach(dev).catch((e) => {
      setConn('off');
      setStatus('Could not reconnect. Is it on and in BLE mode?', 'bad');
      log('Reconnect: ' + e.message);
      $('btnConnect').textContent = 'Connect via Bluetooth';
      $('btnConnect').onclick = connect;
    });
  } catch (e) { /* not available */ }
}

// ---------------------------------------------------------------- answers from the device
function onNotify(ev) {
  const msg = dec.decode(ev.target.value).trim();
  if (msg.startsWith('PONG')) { setStatus('Link OK (the device answered).', 'ok'); log('PONG'); return; }
  if (msg.startsWith('HASH:')) {
    const hash = msg.slice(5);
    if (localStorage.getItem('espkey_hash') === hash && loadCached()) {
      setStatus('Shortcuts are up to date.', 'ok');
      log('Shortcuts unchanged (hash ' + hash + ').');
    } else {
      localStorage.setItem('espkey_pending_hash', hash);
      requestSync();
    }
    return;
  }
  if (msg.includes('CFG_START')) { syncBuffer = ''; armSyncTimer(); return; }
  const p = msg.indexOf('CFG_PART:');
  if (p !== -1) {
    syncBuffer += msg.slice(p + 9);
    $('syncSize').textContent = syncBuffer.length + ' bytes…';
    setStatus(`Receiving shortcuts… ${syncBuffer.length} bytes`);
    armSyncTimer();
    return;
  }
  if (msg.includes('CFG_END')) { clearTimeout(syncTimer); finishSync(); return; }
  if (msg.includes('CFG_ERROR')) {
    clearTimeout(syncTimer);
    $('syncStatus').textContent = 'Device could not read its list';
    setStatus('The device could not read its shortcuts file.', 'bad');
    return;
  }
  log('Device: ' + msg);
}

function requestSync() {
  setStatus('Loading shortcuts from the device…');
  $('syncStatus').textContent = 'Syncing…';
  syncBuffer = '';
  sendCmd('REQ_CONFIG');
  armSyncTimer();
}
function armSyncTimer() {
  clearTimeout(syncTimer);
  syncTimer = setTimeout(() => {
    $('syncStatus').textContent = 'Timed out';
    setStatus('Loading shortcuts timed out. Try "Sync now".', 'bad');
  }, 6000);
}
function finishSync() {
  try {
    const cfg = JSON.parse(syncBuffer);
    localStorage.setItem('espkey_config', syncBuffer);
    localStorage.setItem('espkey_hash', localStorage.getItem('espkey_pending_hash') || '');
    localStorage.setItem('espkey_synced', new Date().toISOString());
    renderShortcuts(cfg);
    showSyncFacts('Up to date');
    setStatus('Shortcuts loaded.', 'ok');
    log(`Shortcuts loaded (${syncBuffer.length} bytes).`);
  } catch (e) {
    $('syncStatus').textContent = 'Incomplete data';
    setStatus('The list arrived incomplete. Try "Sync now".', 'bad');
    log('Sync parse error: ' + e.message);
  }
}
function showSyncFacts(status) {
  const cfg = localStorage.getItem('espkey_config') || '';
  const when = localStorage.getItem('espkey_synced');
  $('syncStatus').textContent = status;
  $('syncSize').textContent = cfg ? cfg.length + ' bytes' : '—';
  $('syncWhen').textContent = when ? new Date(when).toLocaleString() : '—';
}
function loadCached() {
  const raw = localStorage.getItem('espkey_config');
  if (!raw) return false;
  try { renderShortcuts(JSON.parse(raw)); showSyncFacts('Saved copy'); return true; }
  catch (e) { localStorage.removeItem('espkey_config'); return false; }
}

// ---------------------------------------------------------------- shortcuts
// The device sends the list with each shortcut replaced by its number (same order as its menu).
let flat = [];  // [{name, path, id}]
const favs = () => JSON.parse(localStorage.getItem('espkey_favs') || '[]');

function renderShortcuts(cfg) {
  flat = [];
  const tree = $('tree');
  tree.innerHTML = '';
  build(cfg, tree, []);
  $('noConfig').hidden = flat.length > 0;
  renderFavorites();
  applySearch();
}
function build(obj, parent, path) {
  for (const [name, value] of Object.entries(obj)) {
    if (value && typeof value === 'object' && !Array.isArray(value)) {
      const d = document.createElement('details');
      const s = document.createElement('summary');
      s.textContent = name;
      const body = document.createElement('div');
      body.className = 'folder-body';
      d.append(s, body);
      parent.append(d);
      build(value, body, [...path, name]);
    } else {
      const item = { name, path: [...path, name].join(' / '), id: value };
      flat.push(item);
      parent.append(macroRow(item, false));
    }
  }
}
function macroRow(item, showPath) {
  const row = document.createElement('div');
  row.className = 'macro';
  const run = document.createElement('button');
  run.className = 'run';
  run.textContent = item.name;
  if (showPath && item.path !== item.name) {
    const p = document.createElement('span');
    p.className = 'path';
    p.textContent = item.path;
    run.append(p);
  }
  run.onclick = () => runShortcut(item);
  const fav = document.createElement('button');
  fav.className = 'fav' + (favs().includes(item.path) ? ' on' : '');
  fav.textContent = '★';
  fav.title = 'Favorite';
  fav.onclick = () => toggleFav(item.path);
  row.append(run, fav);
  return row;
}
function runShortcut(item) {
  if (!rx) { setStatus('Connect first (Device tab).', 'warn'); return; }
  sendCmd('M:' + item.id);
  setStatus(`Running "${item.name}" — watch the device screen.`, 'ok');
  log('Run: ' + item.path);
}
function toggleFav(path) {
  const f = favs();
  const i = f.indexOf(path);
  if (i >= 0) f.splice(i, 1); else f.push(path);
  localStorage.setItem('espkey_favs', JSON.stringify(f));
  // redraw (keeping open folders open) so the stars match
  const cfg = localStorage.getItem('espkey_config');
  if (!cfg) return;
  const open = [...document.querySelectorAll('#tree details')].map((d) => d.open);
  renderShortcuts(JSON.parse(cfg));
  [...document.querySelectorAll('#tree details')].forEach((d, k) => { d.open = !!open[k]; });
}
function renderFavorites() {
  const list = $('favList');
  list.innerHTML = '';
  const f = favs();
  const items = flat.filter((it) => f.includes(it.path));
  items.forEach((it) => list.append(macroRow(it, true)));
  $('favorites').hidden = items.length === 0 || !!$('search').value.trim();
}
function applySearch() {
  const q = $('search').value.trim().toLowerCase();
  const tree = $('tree');
  let results = $('results');
  if (!q) {
    tree.hidden = false;
    if (results) results.remove();
    renderFavorites();
    return;
  }
  tree.hidden = true;
  $('favorites').hidden = true;
  if (!results) {
    results = document.createElement('div');
    results.id = 'results';
    tree.after(results);
  }
  results.innerHTML = '';
  const found = flat.filter((it) => it.path.toLowerCase().includes(q));
  found.forEach((it) => results.append(macroRow(it, true)));
  if (!found.length) results.innerHTML = '<p class="empty">Nothing found.</p>';
}

// ---------------------------------------------------------------- keyboard tab
let liveValue = '';
let composing = false;

function onLiveInput() {
  if (composing) return;
  const input = $('live');
  const before = Array.from(liveValue), after = Array.from(input.value);
  let p = 0;
  while (p < before.length && p < after.length && before[p] === after[p]) p++;
  const deleted = before.length - p;
  const inserted = after.slice(p).join('');
  for (let i = 0; i < deleted; i++) pressKey('KEY_BACKSPACE');
  if (inserted) typeText(inserted);
  liveValue = input.value;
}

const activeMods = new Set();
function withMods(key) {
  if (!activeMods.size) return key;
  return [...activeMods, key].join('+');
}
function clearMods() {
  activeMods.clear();
  document.querySelectorAll('.mod').forEach((b) => b.classList.remove('on'));
}

// ---------------------------------------------------------------- mouse tab
function setupMouse() {
  const pad = $('pad'), scroll = $('scroll');
  const sens = () => parseFloat($('sens').value);
  const pts = new Map();
  let moved = false, downAt = 0, maxPts = 0, restX = 0, restY = 0;

  pad.addEventListener('pointerdown', (e) => {
    capture(pad, e);
    pts.set(e.pointerId, { x: e.clientX, y: e.clientY });
    if (pts.size === 1) { moved = false; downAt = Date.now(); maxPts = 1; }
    maxPts = Math.max(maxPts, pts.size);
    pad.classList.add('active');
    e.preventDefault();
  });
  pad.addEventListener('pointermove', (e) => {
    const p = pts.get(e.pointerId);
    if (!p) return;
    const dx = e.clientX - p.x, dy = e.clientY - p.y;
    p.x = e.clientX; p.y = e.clientY;
    if (Math.abs(dx) + Math.abs(dy) > 1) moved = true;
    if (pts.size !== 1) return;  // two fingers: no movement (tap = right click)
    restX += dx * sens(); restY += dy * sens();
    const mx = Math.trunc(restX), my = Math.trunc(restY);
    if (mx || my) { restX -= mx; restY -= my; if (rx) sendMove(mx, my); }
  });
  const end = (e) => {
    if (!pts.has(e.pointerId)) return;
    pts.delete(e.pointerId);
    if (pts.size === 0) {
      pad.classList.remove('active');
      if (!moved && Date.now() - downAt < 300 && rx) sendCmd(maxPts >= 2 ? 'H:C:R' : 'H:C:L');
    }
  };
  pad.addEventListener('pointerup', end);
  pad.addEventListener('pointercancel', end);

  let lastY = null, acc = 0;
  scroll.addEventListener('pointerdown', (e) => { capture(scroll, e); lastY = e.clientY; acc = 0; scroll.classList.add('active'); e.preventDefault(); });
  scroll.addEventListener('pointermove', (e) => {
    if (lastY === null) return;
    acc += e.clientY - lastY;
    lastY = e.clientY;
    while (Math.abs(acc) >= 14) {
      if (rx) sendCmd(acc > 0 ? 'H:S:-1' : 'H:S:1');
      acc += acc > 0 ? -14 : 14;
    }
  });
  const scrollEnd = () => { lastY = null; scroll.classList.remove('active'); };
  scroll.addEventListener('pointerup', scrollEnd);
  scroll.addEventListener('pointercancel', scrollEnd);

  // buttons: press and hold to drag
  [['mLeft', 'L'], ['mMiddle', 'M'], ['mRight', 'R']].forEach(([id, b]) => {
    const el = $(id);
    let down = false;
    el.addEventListener('pointerdown', (e) => { capture(el, e); down = true; el.classList.add('down'); if (rx) sendCmd(`H:P:${b}:1`); e.preventDefault(); });
    const up = () => { if (!down) return; down = false; el.classList.remove('down'); if (rx) sendCmd(`H:P:${b}:0`); };
    el.addEventListener('pointerup', up);
    el.addEventListener('pointercancel', up);
  });

  const out = () => { $('sensOut').textContent = sens().toFixed(1) + '×'; localStorage.setItem('espkey_sens', $('sens').value); };
  const saved = localStorage.getItem('espkey_sens');
  if (saved) $('sens').value = saved;
  out();
  $('sens').addEventListener('input', out);
}

// ---------------------------------------------------------------- tabs, install, start
function showTab(name) {
  document.querySelectorAll('.tab').forEach((t) => t.classList.toggle('active', t.id === 'tab-' + name));
  document.querySelectorAll('.tabs button').forEach((b) => b.classList.toggle('active', b.dataset.tab === name));
  localStorage.setItem('espkey_tab', name);
}

let installEvent = null;
window.addEventListener('beforeinstallprompt', (e) => {
  e.preventDefault();
  installEvent = e;
  $('installBlock').hidden = false;
});
window.addEventListener('appinstalled', () => { $('installBlock').hidden = true; log('App installed.'); });

function start() {
  document.querySelectorAll('.tabs button').forEach((b) => { b.onclick = () => showTab(b.dataset.tab); });
  showTab(localStorage.getItem('espkey_tab') || 'shortcuts');

  if (!navigator.bluetooth) {
    $('noBle').hidden = false;
    $('btnConnect').disabled = true;
    setStatus("This browser can't use Bluetooth (see the Device tab).", 'warn');
  }
  setConn('off');
  $('btnConnect').onclick = connect;
  $('btnDisconnect').onclick = disconnect;
  $('btnSync').onclick = () => { localStorage.removeItem('espkey_hash'); sendCmd('REQ_HASH'); };
  $('btnPing').onclick = () => { setStatus('Testing the link…'); sendCmd('PING'); };
  $('btnStop').onclick = () => { sendCmd('STOP'); setStatus('Stop sent.', 'warn'); log('STOP'); };
  $('btnInstall').onclick = async () => { if (!installEvent) return; installEvent.prompt(); await installEvent.userChoice; installEvent = null; $('installBlock').hidden = true; };
  $('search').addEventListener('input', applySearch);

  // keyboard tab
  const live = $('live');
  live.addEventListener('compositionstart', () => { composing = true; });
  live.addEventListener('compositionend', () => { composing = false; onLiveInput(); });
  live.addEventListener('input', onLiveInput);
  live.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') { e.preventDefault(); pressKey('KEY_RETURN'); live.value = ''; liveValue = ''; }
    else if (e.key === 'Backspace' && live.value === '') { pressKey('KEY_BACKSPACE'); }
  });
  document.querySelectorAll('[data-key]').forEach((b) => {
    b.onclick = () => {
      if (!rx) { setStatus('Connect first (Device tab).', 'warn'); return; }
      const inCombo = b.closest('#tab-keyboard .block:last-child');
      pressKey(inCombo ? withMods(b.dataset.key) : b.dataset.key);
      if (inCombo) clearMods();
    };
  });
  document.querySelectorAll('.mod').forEach((b) => {
    b.onclick = () => {
      const m = b.dataset.mod;
      if (activeMods.has(m)) activeMods.delete(m); else activeMods.add(m);
      b.classList.toggle('on', activeMods.has(m));
    };
  });
  const fk = $('fkeys');
  for (let i = 1; i <= 12; i++) {
    const b = document.createElement('button');
    b.textContent = 'F' + i;
    b.onclick = () => { if (!rx) return; pressKey(withMods('KEY_F' + i)); clearMods(); };
    fk.append(b);
  }
  $('btnComboChar').onclick = () => {
    const c = $('comboChar').value.trim().toLowerCase();
    if (!c || !rx) return;
    pressKey(withMods(c));
    clearMods();
    $('comboChar').value = '';
  };
  $('btnBlock').onclick = () => {
    const text = $('block').value;
    if (!text) return;
    if (!rx) { setStatus('Connect first (Device tab).', 'warn'); return; }
    typeText(text);
    $('blockInfo').textContent = `Sending ${Array.from(text).length} characters…`;
    const check = setInterval(() => { if (!queue.length && !writing) { clearInterval(check); $('blockInfo').textContent = 'Sent.'; } }, 300);
  };

  setupMouse();
  if (!loadCached()) showSyncFacts('Not synced');
  offerReconnect();
  if ('serviceWorker' in navigator) navigator.serviceWorker.register('sw.js').catch((e) => log('Offline mode unavailable: ' + e.message));
}

document.addEventListener('DOMContentLoaded', start);
