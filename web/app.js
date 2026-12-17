'use strict';
// ESPKey Remote — controls the ESPKey over Web Bluetooth or USB (Web Serial).
// Same text commands on both (firmware Commands.h), one per line/write:
//   T:<text>  type text      K:<key or combo>  press a key ("KEY_LEFT_CTRL+c")
//   H:<mouse> M:dx,dy | C:L | P:L:1 | S:n     M:<id>  run shortcut     STOP  cancel macro
//   PING -> PONG v2 mode=.. paired=.. code=.. layout=.. locked=..
//   REQ_HASH -> HASH:n    REQ_CONFIG -> CFG_START, CFG_PART:…, CFG_END | CFG_ERROR
// Link (other PC, through the paired ESP; CONTROLLER/DUPLEX; USB only, the radio is busy with the link):
//   SEND <b64> (arrives on the other page/agent) · TYPE64 <b64> · RKEY <combo> · RMACRO <id> · PAIR
//   answers: QUEUED <id> <n> · SENT <id> OK|FAIL|REFUSED <why> · ERR <why> · RECV <id> <b64> · INFO … · STEP i/n · DONE

const SERVICE = '6e400001-b5a3-f393-e0a9-e50e24dcca9e';
const RX_CHAR = '6e400002-b5a3-f393-e0a9-e50e24dcca9e';
const TX_CHAR = '6e400003-b5a3-f393-e0a9-e50e24dcca9e';
const ESPRESSIF_VID = 0x303a;
const LINK_MAX = 16384;          // bytes per link message (firmware limit)
const $ = (id) => document.getElementById(id);
const capture = (el, e) => { try { el.setPointerCapture(e.pointerId); } catch (x) { /* pointer already gone */ } };
const enc = new TextEncoder();
const dec = new TextDecoder();

// The connection: { type: 'ble'|'usb', name, write(text) }
let conn = null;
let bleDevice = null, bleRx = null;
let usbPort = null, usbReader = null, usbWriter = null, usbAuto = false;
let userDisconnect = false;
let syncBuffer = '', syncTimer = null;
let info = { mode: 'OFF', paired: false, code: '', layout: '', locked: false };
let peer = null;                 // the other ESP (link): { online, rssi, com, mode, locked }, from "PEER …"
let target = 'here';             // 'here' = PC of this ESP, 'there' = PC of the other ESP (link)
let pingAsked = false;
const isOn = () => !!conn;
const linkUsable = () => !!conn && conn.type === 'usb' && (info.mode === 'CONTROLLER' || info.mode === 'DUPLEX');
const remoteOn = () => target === 'there' && linkUsable();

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
  c.textContent = state === 'on' ? (conn && conn.type === 'usb' ? 'USB' : 'Bluetooth') : state === 'busy' ? 'Connecting…' : 'Disconnected';
  const on = state === 'on';
  $('btnStop').hidden = !on;
  $('btnConnect').hidden = on || !navigator.bluetooth;
  $('btnUsb').hidden = on || !navigator.serial;
  $('btnDisconnect').hidden = !on;
  $('btnSync').disabled = !on;
  $('btnPing').disabled = !on;
  if (!on) { info = { mode: 'OFF', paired: false, code: '', layout: '', locked: false }; peer = null; }
  updateLinkUi();
}

// ---------------------------------------------------------------- write queue
// One write at a time (Web Bluetooth requires it; on USB it keeps the order). Mouse moves waiting are merged.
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
  if (writing || !conn) return;
  writing = true;
  while (queue.length && conn) {
    const item = queue.shift();
    if (item.move && !item.dx && !item.dy) continue;
    const text = item.move ? `H:M:${clamp(item.dx)},${clamp(item.dy)}` : item.text;
    try {
      await conn.write(text, !!item.move);
    } catch (e) {
      log('Send failed: ' + e.message);
      if (!conn) { queue.length = 0; break; }
    }
  }
  writing = false;
}
const clamp = (v) => Math.max(-127, Math.min(127, Math.round(v)));

// Text goes in pieces (never splitting a character); line breaks become Enter.
function typeText(text) {
  if (remoteOn()) { remote('type', text.replace(/\r\n?/g, '\n')); return; }  // the firmware types \n as Enter
  const chunk = conn && conn.type === 'usb' ? 2000 : 18;   // BLE: fits the default packet
  const lines = text.replace(/\r\n?/g, '\n').split('\n');
  lines.forEach((line, i) => {
    let piece = '', bytes = 0;
    for (const ch of line) {
      const n = enc.encode(ch).length;
      if (bytes + n > chunk) { sendCmd('T:' + piece); piece = ''; bytes = 0; }
      piece += ch; bytes += n;
    }
    if (piece) sendCmd('T:' + piece);
    if (i < lines.length - 1) sendCmd('K:KEY_RETURN');
  });
}
function pressKey(name) {
  if (remoteOn()) remote('key', name);
  else sendCmd('K:' + name);
}

// ---------------------------------------------------------------- link: one message at a time to the other ESP
// Each waits for its answer (SENT … / ERR …). Text waiting in the queue is merged into one message.
const rq = [];
let rqBusy = null;

const toB64 = (s) => {
  const bytes = enc.encode(s);
  let bin = '';
  for (let i = 0; i < bytes.length; i += 0x8000) bin += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  return btoa(bin);
};
const fromB64 = (b) => {
  const bin = atob(b);
  const u = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i);
  return dec.decode(u);
};
const bytesOf = (s) => enc.encode(s).length;

function remote(kind, payload, done) {
  if (!linkUsable()) { setStatus('The link needs USB and an ESPKey in CONTROLLER or DUPLEX mode.', 'warn'); if (done) done('err:no_link'); return; }
  rq.push({ kind, payload, done });
  pumpRemote();
}
function pumpRemote() {
  if (rqBusy || !rq.length || !conn) return;
  const it = rq.shift();
  if (it.kind === 'type') {
    while (rq.length && rq[0].kind === 'type' && !rq[0].done && bytesOf(it.payload + rq[0].payload) < 8000) it.payload += rq.shift().payload;
  }
  const line = it.kind === 'type' ? 'TYPE64 ' + toB64(it.payload)
    : it.kind === 'key' ? 'RKEY ' + it.payload
    : it.kind === 'macro' ? 'RMACRO ' + it.payload
    : 'SEND ' + toB64(it.payload);
  rqBusy = { it, id: null, timer: setTimeout(() => remoteDone('timeout'), 15000) };
  sendCmd(line);
}
function remoteDone(result) {
  if (!rqBusy) return;
  clearTimeout(rqBusy.timer);
  const it = rqBusy.it;
  rqBusy = null;
  if (result !== 'ok') {
    const why = {
      fail: 'The other ESP did not answer (off, far away or not paired?).',
      timeout: 'No answer from this ESP.',
      'refused:locked': 'The other ESP is locked by PIN.',
      'refused:mode': 'The other ESP does not accept this (it is a CONTROLLER).',
      'err:not_paired': 'This ESP is not paired yet (Link tab → Pair).',
      'err:no_link': 'The link is off on this ESP.',
      'err:busy': 'The link is busy; try again.',
      'err:too_big': 'Too big (max 16 KB).',
      'err:locked': 'This ESP is locked by PIN.',
    }[result] || 'Link error: ' + result;
    setStatus(why, 'bad');
    log('Link: ' + result);
    rq.length = 0;   // don't keep typing the rest after a failure
  }
  if (it.done) it.done(result);
  pumpRemote();
}

// ---------------------------------------------------------------- Bluetooth
async function connectBle() {
  if (!navigator.bluetooth) return;
  try {
    setConn('busy');
    setStatus('Looking for ESPKey… choose it in the list.');
    const dev = await navigator.bluetooth.requestDevice({
      filters: [{ namePrefix: 'ESPKey_BLE_' }],
      optionalServices: [SERVICE],
    });
    await attachBle(dev);
  } catch (e) {
    setConn('off');
    setStatus(e.name === 'NotFoundError' ? 'No device chosen.' : 'Could not connect: ' + e.message, 'bad');
    log('Connect: ' + e.message);
  }
}

async function attachBle(dev) {
  bleDevice = dev;
  userDisconnect = false;
  dev.removeEventListener('gattserverdisconnected', onBleDisconnected);
  dev.addEventListener('gattserverdisconnected', onBleDisconnected);
  setConn('busy');
  setStatus(`Connecting to ${dev.name}…`);
  log('Connecting to ' + dev.name);
  const server = await dev.gatt.connect();
  const service = await server.getPrimaryService(SERVICE);
  bleRx = await service.getCharacteristic(RX_CHAR);
  const tx = await service.getCharacteristic(TX_CHAR);
  await tx.startNotifications();
  tx.addEventListener('characteristicvaluechanged', (ev) => handleLine(dec.decode(ev.target.value).trim()));
  conn = {
    type: 'ble',
    name: dev.name,
    write: async (text, fast) => {
      const data = enc.encode(text);
      if (fast && bleRx.writeValueWithoutResponse) await bleRx.writeValueWithoutResponse(data);
      else if (bleRx.writeValueWithResponse) await bleRx.writeValueWithResponse(data);
      else await bleRx.writeValue(data);
    },
  };
  connected(dev.name);
}

async function onBleDisconnected() {
  if (!conn || conn.type !== 'ble') return;
  conn = null; bleRx = null;
  queue.length = 0;
  setConn('off');
  if (userDisconnect || !bleDevice) { setStatus('Disconnected.'); return; }
  for (let i = 1; i <= 5; i++) {   // lost the link: the device may have rebooted
    setConn('busy');
    setStatus(`Connection lost. Reconnecting (${i}/5)…`, 'warn');
    await new Promise((r) => setTimeout(r, 1000 * i));
    try { await attachBle(bleDevice); return; } catch (e) { log('Reconnect failed: ' + e.message); }
  }
  setConn('off');
  setStatus('Connection lost. Tap Connect in the Device tab.', 'bad');
}

// ---------------------------------------------------------------- USB (Web Serial)
async function connectUsb() {
  if (!navigator.serial) return;
  try {
    setConn('busy');
    setStatus('Choose the ESPKey port in the list.');
    const port = await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF_VID }] });
    await attachUsb(port);
  } catch (e) {
    setConn('off');
    setStatus(e.name === 'NotFoundError' ? 'No port chosen.' : usbError(e), 'bad');
    log('USB: ' + e.message);
  }
}
const usbError = (e) => /open|busy|access/i.test(e.message)
  ? 'The port is in use (Arduino Serial Monitor or agent.py open?). Close it and try again.'
  : 'Could not open the USB port: ' + e.message;

async function attachUsb(port) {
  usbPort = port;
  userDisconnect = false;
  setConn('busy');
  await port.open({ baudRate: 115200, bufferSize: 65536 });
  try { await port.setSignals({ dataTerminalReady: true }); } catch (e) { /* not supported: fine */ }
  usbWriter = port.writable.getWriter();
  conn = { type: 'usb', name: 'USB', write: (text) => usbWriter.write(enc.encode(text + '\n')) };
  usbAuto = true;
  readUsb(port);
  connected('USB');
}

async function readUsb(port) {
  const decoder = new TextDecoder();
  let buf = '';
  try {
    usbReader = port.readable.getReader();
    while (true) {
      const { value, done } = await usbReader.read();
      if (done) break;
      buf += decoder.decode(value, { stream: true });
      let i;
      while ((i = buf.indexOf('\n')) >= 0) {
        const line = buf.slice(0, i).replace(/\r$/, '');
        buf = buf.slice(i + 1);
        if (line) handleLine(line);
      }
      if (buf.length > 200000) buf = '';
    }
  } catch (e) {
    log('USB read: ' + e.message);
  } finally {
    try { usbReader.releaseLock(); } catch (e) { /* already */ }
    usbReader = null;
  }
  onUsbClosed();
}

async function onUsbClosed() {
  if (!conn || conn.type !== 'usb') return;
  conn = null;
  queue.length = 0;
  rq.length = 0;
  if (rqBusy) { clearTimeout(rqBusy.timer); rqBusy = null; }
  try { usbWriter.releaseLock(); } catch (e) { /* already */ }
  try { await usbPort.close(); } catch (e) { /* already */ }
  setConn('off');
  setStatus(userDisconnect ? 'Disconnected.' : 'USB disconnected. It reconnects by itself when the ESP is back.', userDisconnect ? '' : 'warn');
}

// The ESP came back (reboot, cable): reconnect if we were connected before.
if (navigator.serial) {
  navigator.serial.addEventListener('connect', (e) => {
    if (!usbAuto || conn || userDisconnect) return;
    const p = e.target;
    const vid = p.getInfo ? p.getInfo().usbVendorId : ESPRESSIF_VID;
    if (vid !== ESPRESSIF_VID) return;
    setTimeout(() => attachUsb(p).catch((x) => { setConn('off'); log('USB reconnect: ' + x.message); }), 800);
  });
}

// ---------------------------------------------------------------- common
function connected(name) {
  localStorage.setItem('espkey_device', name || '');
  $('devName').textContent = `Device: ${name}`;
  setConn('on');
  setStatus(`Connected (${conn.type === 'usb' ? 'USB' : name}). Checking shortcuts…`, 'ok');
  log('Connected via ' + (conn.type === 'usb' ? 'USB' : 'Bluetooth') + '.');
  sendCmd('PING');
  if (conn.type === 'usb') sendCmd('RADIO');  // WiFi/BLE no ar de verdade? (firmware antigo ignora)
  sendCmd('REQ_HASH');
}

async function disconnect() {
  userDisconnect = true;
  usbAuto = false;
  if (!conn) return;
  if (conn.type === 'ble') { if (bleDevice && bleDevice.gatt.connected) bleDevice.gatt.disconnect(); return; }
  try { if (usbReader) await usbReader.cancel(); } catch (e) { /* closing */ }
}

// Devices allowed before (the browser keeps the permission): reconnect without the picker.
async function offerReconnect() {
  if (navigator.bluetooth && navigator.bluetooth.getDevices) {
    try {
      const list = await navigator.bluetooth.getDevices();
      const dev = list.find((d) => (d.name || '').startsWith('ESPKey_BLE_'));
      if (dev) {
        $('btnConnect').textContent = `Bluetooth: ${dev.name}`;
        $('btnConnect').onclick = () => attachBle(dev).catch((e) => {
          setConn('off');
          setStatus('Could not reconnect. Is it on and in BLE mode?', 'bad');
          log('Reconnect: ' + e.message);
          $('btnConnect').textContent = 'Connect via Bluetooth';
          $('btnConnect').onclick = connectBle;
        });
      }
    } catch (e) { /* not available */ }
  }
  if (navigator.serial) {
    try {
      const ports = (await navigator.serial.getPorts()).filter((p) => !p.getInfo || p.getInfo().usbVendorId === ESPRESSIF_VID);
      // only one ESP allowed before: reconnect without the list. With two or more (e.g. both ESPs on this
      // computer, one per tab), always show the list so each tab can pick its own port.
      if (ports.length === 1) {
        $('btnUsb').textContent = 'Reconnect USB';
        $('btnUsb').onclick = () => attachUsb(ports[0]).catch((e) => {
          setConn('off');
          setStatus(usbError(e) + ' Choose the port in the list.', 'bad');
          log('USB: ' + e.message);
          $('btnUsb').textContent = 'Connect via USB';   // in use (other tab?): back to the list
          $('btnUsb').onclick = connectUsb;
        });
      }
    } catch (e) { /* not available */ }
  }
}

// ---------------------------------------------------------------- answers from the device
function handleLine(msg) {
  if (!msg) return;
  if (msg.startsWith('PONG')) {
    const get = (k) => { const m = msg.match(new RegExp(k + '=(\\S+)')); return m ? m[1] : ''; };
    info = { mode: get('mode') || 'OFF', paired: get('paired') === '1', code: get('code'), layout: get('layout'), locked: get('locked') === '1' };
    updateLinkUi();
    log(`Device answered: mode ${info.mode}${info.paired ? ', paired #' + info.code : ''}${info.layout ? ', layout ' + info.layout : ''}`);
    if (pingAsked) { pingAsked = false; setStatus('Link OK (the device answered).', 'ok'); }
    if (info.locked) setStatus('The device is locked by PIN: unlock it on the device.', 'warn');
    return;
  }
  if (msg.startsWith('RADIO ')) {
    const get = (k) => { const m = msg.match(new RegExp(k + '=(\\S+)')); return m ? m[1] : ''; };
    const parts = [];
    if (get('wifi') === '1') parts.push(get('ap') === '1' ? `WiFi network "${get('ssid')}" is on (channel ${get('ch')}, ${get('clients')} connected)` : 'WiFi is ON but the network did NOT start');
    if (get('ble') === '1') parts.push(get('phone') === '1' ? 'a phone is connected by Bluetooth' : get('adv') === '1' ? `Bluetooth visible as "${get('name')}"` : 'Bluetooth is ON but NOT visible to phones');
    if (!parts.length) parts.push(get('link') !== 'OFF' ? `WiFi and Bluetooth are off (wireless link ${get('link')} in use)` : 'WiFi and Bluetooth are off');
    log('Radios: ' + parts.join('; ') + '.');
    if (/NOT/.test(parts.join(' '))) setStatus('Radio problem: ' + parts.join('; ') + '. Turn the ESP off and on.', 'bad');
    return;
  }
  if (msg.startsWith('PEER ')) {
    const get = (k) => { const m = msg.match(new RegExp(k + '=(\\S+)')); return m ? m[1] : ''; };
    const antes = peer;
    peer = { online: get('online') === '1', rssi: +get('rssi') || 0, com: get('com') === '1', mode: get('mode'), locked: get('locked') === '1' };
    if (antes && antes.online !== peer.online) {
      setStatus(peer.online ? 'The other ESP is connected.' : 'The other ESP stopped answering (off or too far).', peer.online ? 'ok' : 'bad');
    } else if (antes && peer.online && antes.com !== peer.com) {
      setStatus(peer.com ? 'The app was opened on the other PC.' : 'The app was closed on the other PC.', peer.com ? 'ok' : 'warn');
    }
    log(`Other ESP: ${peer.online ? `online, signal ${signal(peer.rssi)} (${peer.rssi} dBm), ${peer.mode}${peer.com ? ', app open there' : ''}${peer.locked ? ', locked' : ''}` : 'offline'}`);
    updateLinkUi();
    return;
  }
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
  if (msg.startsWith('STEP ')) { setStatus('Macro running: step ' + msg.slice(5)); return; }
  if (msg.startsWith('DONE')) { const ab = msg.includes('abort'); setStatus(ab ? 'Macro stopped.' : 'Macro finished.', ab ? 'warn' : 'ok'); return; }
  if (msg.startsWith('QUEUED ')) { if (rqBusy && rqBusy.id === null) rqBusy.id = msg.split(' ')[1]; return; }
  if (msg.startsWith('SENT ')) {
    const [, id, res, why] = msg.split(' ');
    if (rqBusy && (rqBusy.id === id || rqBusy.id === null)) remoteDone(res === 'OK' ? 'ok' : res === 'REFUSED' ? 'refused:' + (why || '') : 'fail');
    else log(`Device menu → other PC: ${res}`);
    return;
  }
  if (msg.startsWith('RECV ')) {
    const parts = msg.split(' ');
    try { addInbox(fromB64(parts[2] || '')); } catch (e) { log('Received data was damaged.'); }
    return;
  }
  if (msg.startsWith('ERR ')) {
    const why = msg.slice(4).trim();
    if (rqBusy) { remoteDone('err:' + why); return; }
    setStatus(why === 'locked' ? 'The device is locked by PIN.' : 'Device: ' + msg, 'bad');
    log('Device: ' + msg);
    return;
  }
  if (msg.startsWith('INFO ')) {
    const t = msg.slice(5);
    if (t === 'pairing') setStatus('Pairing… now choose PAIR on the other ESP (30 s).', 'warn');
    else if (t === 'pairing_timeout') setStatus('Pairing timed out: no other ESP answered.', 'bad');
    else if (t.startsWith('paired')) { setStatus('Paired! Check that both screens show the same code.', 'ok'); sendCmd('PING'); }
    else if (t.startsWith('remote_')) setStatus('The other PC sent ' + (t.includes('macro') ? 'a macro' : 'text') + ' to run here.', 'ok');
    log('Device: ' + t);
    return;
  }
  // anything else (firmware log lines): only to the activity log
  if (msg.length < 300) log('Device: ' + msg);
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
  if (!isOn()) { setStatus('Connect first (Device tab).', 'warn'); return; }
  if (remoteOn()) {
    setStatus(`Sending "${item.name}" to the other PC…`);
    remote('macro', String(item.id), (r) => { if (r === 'ok') setStatus(`"${item.name}" is running on the other PC.`, 'ok'); });
    log('Run on the other PC: ' + item.path);
  } else {
    sendCmd('M:' + item.id);
    setStatus(`Running "${item.name}" — watch the device screen.`, 'ok');
    log('Run: ' + item.path);
  }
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

// ---------------------------------------------------------------- mouse tab (always this ESP's PC)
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
    if (mx || my) { restX -= mx; restY -= my; if (isOn()) sendMove(mx, my); }
  });
  const end = (e) => {
    if (!pts.has(e.pointerId)) return;
    pts.delete(e.pointerId);
    if (pts.size === 0) {
      pad.classList.remove('active');
      if (!moved && Date.now() - downAt < 300 && isOn()) sendCmd(maxPts >= 2 ? 'H:C:R' : 'H:C:L');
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
      if (isOn()) sendCmd(acc > 0 ? 'H:S:-1' : 'H:S:1');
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
    el.addEventListener('pointerdown', (e) => { capture(el, e); down = true; el.classList.add('down'); if (isOn()) sendCmd(`H:P:${b}:1`); e.preventDefault(); });
    const up = () => { if (!down) return; down = false; el.classList.remove('down'); if (isOn()) sendCmd(`H:P:${b}:0`); };
    el.addEventListener('pointerup', up);
    el.addEventListener('pointercancel', up);
  });

  const out = () => { $('sensOut').textContent = sens().toFixed(1) + '×'; localStorage.setItem('espkey_sens', $('sens').value); };
  const saved = localStorage.getItem('espkey_sens');
  if (saved) $('sens').value = saved;
  out();
  $('sens').addEventListener('input', out);
}

// ---------------------------------------------------------------- link tab
const inbox = [];
const signal = (rssi) => (rssi >= -60 ? 'excellent' : rssi >= -70 ? 'good' : rssi >= -80 ? 'fair' : 'weak');

function updateLinkUi() {
  const usable = linkUsable();
  $('targetBar').hidden = !usable;
  if (!usable && target === 'there') setTarget('here');
  $('lkMode').textContent = !conn ? 'Not connected'
    : conn.type !== 'usb' ? 'Connected by Bluetooth (the link needs USB)'
    : info.mode === 'OFF' ? 'Link OFF'
    : info.mode;
  $('lkPair').textContent = !conn || info.mode === 'OFF' ? '—' : info.paired ? `Paired · code ${info.code}` : 'Not paired';
  $('lkPair').className = info.paired ? 'oktxt' : '';
  const temPar = conn && conn.type === 'usb' && info.mode !== 'OFF' && info.paired;
  $('lkPeer').textContent = !temPar || !peer ? '—'
    : !peer.online ? 'Offline (turned off or too far)'
    : `Online · signal ${signal(peer.rssi)}${peer.com ? ' · app open there' : ' · app closed there'}${peer.locked ? ' · locked (PIN)' : ''}`;
  $('lkPeer').className = temPar && peer ? (peer.online ? 'oktxt' : 'badtxt') : '';
  const canSend = usable && info.paired;
  ['btnLkSend', 'btnLkType'].forEach((id) => { $(id).disabled = !canSend; });
  $('btnPair').disabled = !(conn && conn.type === 'usb' && info.mode !== 'OFF');
  const hint = !navigator.serial ? 'This browser cannot use USB ports: use Chrome or Edge on a computer.'
    : !conn || conn.type !== 'usb' ? 'Connect this ESPKey by USB (Device tab → Connect via USB).'
    : info.mode === 'OFF' ? 'On the ESPKey: System Config > Link, hold and release on [DUPLEX] (or [CONTROLLER]).'
    : info.mode === 'RECEIVER' ? 'This ESPKey is a RECEIVER: it only receives. Choose DUPLEX to send too.'
    : !info.paired ? 'Pair the two ESPKeys: press Pair here (or hold "LINK: PAIR NOW!" on the device), then PAIR on the other one within 30 s.'
    : '';
  $('lkHint').textContent = hint;
  $('lkHint').hidden = !hint;
}
function setTarget(t) {
  target = t;
  document.querySelectorAll('#targetBar button').forEach((b) => b.classList.toggle('on', b.dataset.target === t));
  $('mouseNote').hidden = t !== 'there';
  document.body.classList.toggle('remote', t === 'there');
}

function addInbox(text) {
  inbox.unshift({ text, at: new Date() });
  if (inbox.length > 30) inbox.pop();
  renderInbox();
  const n = Array.from(text).length;
  setStatus(`Received ${n} characters from the other PC (Link tab).`, 'ok');
  log(`Received ${n} characters from the other PC.`);
  if ($('lkAutoCopy').checked && document.hasFocus() && navigator.clipboard) {
    navigator.clipboard.writeText(text).then(() => setStatus(`Received ${n} characters — copied to the clipboard.`, 'ok')).catch(() => {});
  }
}
function renderInbox() {
  const box = $('lkInbox');
  box.innerHTML = '';
  $('lkEmpty').hidden = inbox.length > 0;
  inbox.forEach((m, k) => {
    const card = document.createElement('div');
    card.className = 'inmsg';
    const head = document.createElement('div');
    head.className = 'inhead';
    head.textContent = `${m.at.toLocaleTimeString()} · ${Array.from(m.text).length} characters`;
    const pre = document.createElement('pre');
    pre.textContent = m.text;
    const row = document.createElement('div');
    row.className = 'row';
    const copy = document.createElement('button');
    copy.textContent = 'Copy';
    copy.onclick = () => navigator.clipboard.writeText(m.text).then(() => setStatus('Copied to the clipboard.', 'ok'), () => setStatus('Could not copy (the browser blocked it).', 'bad'));
    const type = document.createElement('button');
    type.textContent = 'Type here';
    type.title = 'This ESP types it on this PC';
    type.onclick = () => { const t = target; target = 'here'; typeText(m.text); target = t; setStatus('Typing on this PC…'); };
    const del = document.createElement('button');
    del.textContent = 'Remove';
    del.onclick = () => { inbox.splice(k, 1); renderInbox(); };
    row.append(copy, type, del);
    card.append(head, pre, row);
    box.append(card);
  });
}
function sendLink(kind) {
  const text = $('lkText').value;
  if (!text) { setStatus('Write or paste something first.', 'warn'); return; }
  const n = bytesOf(text);
  if (n > LINK_MAX) { setStatus(`Too big: ${n} bytes (max ${LINK_MAX}).`, 'bad'); return; }
  $('lkInfo').textContent = 'Sending…';
  const done = (r) => {
    $('lkInfo').textContent = r === 'ok'
      ? (kind === 'data' ? 'Delivered to the other PC.' : 'Delivered: the other ESP is typing it.')
      : 'Not delivered (see the status bar).';
    if (r === 'ok') setStatus($('lkInfo').textContent, 'ok');
  };
  remote(kind === 'data' ? 'data' : 'type', kind === 'data' ? text : text.replace(/\r\n?/g, '\n'), done);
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

  $('noBle').hidden = !!navigator.bluetooth;
  $('noUsb').hidden = !!navigator.serial;
  if (!navigator.bluetooth && !navigator.serial) setStatus("This browser can't use Bluetooth or USB (see the Device tab).", 'warn');
  $('btnConnect').onclick = connectBle;
  $('btnUsb').onclick = connectUsb;
  $('btnDisconnect').onclick = disconnect;
  $('btnSync').onclick = () => { localStorage.removeItem('espkey_hash'); sendCmd('REQ_HASH'); };
  $('btnPing').onclick = () => { pingAsked = true; setStatus('Testing the link…'); sendCmd('PING'); };
  $('btnStop').onclick = () => { rq.length = 0; sendCmd('STOP'); setStatus('Stop sent.', 'warn'); log('STOP'); };
  $('btnInstall').onclick = async () => { if (!installEvent) return; installEvent.prompt(); await installEvent.userChoice; installEvent = null; $('installBlock').hidden = true; };
  $('search').addEventListener('input', applySearch);
  document.querySelectorAll('#targetBar button').forEach((b) => { b.onclick = () => setTarget(b.dataset.target); });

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
      if (!isOn()) { setStatus('Connect first (Device tab).', 'warn'); return; }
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
    b.onclick = () => { if (!isOn()) return; pressKey(withMods('KEY_F' + i)); clearMods(); };
    fk.append(b);
  }
  $('btnComboChar').onclick = () => {
    const c = $('comboChar').value.trim().toLowerCase();
    if (!c || !isOn()) return;
    pressKey(withMods(c));
    clearMods();
    $('comboChar').value = '';
  };
  $('btnBlock').onclick = () => {
    const text = $('block').value;
    if (!text) return;
    if (!isOn()) { setStatus('Connect first (Device tab).', 'warn'); return; }
    typeText(text);
    $('blockInfo').textContent = `Sending ${Array.from(text).length} characters…`;
    const check = setInterval(() => { if (!queue.length && !writing && !rq.length && !rqBusy) { clearInterval(check); $('blockInfo').textContent = 'Sent.'; } }, 300);
  };

  // link tab
  const updateLkCount = () => {
    const n = bytesOf($('lkText').value);
    $('lkCount').textContent = n ? `${n} / ${LINK_MAX} bytes` : '';
    $('lkCount').className = 'hint' + (n > LINK_MAX ? ' badtxt' : '');
  };
  $('btnLkSend').onclick = () => sendLink('data');
  $('btnLkType').onclick = () => sendLink('type');
  $('btnPair').onclick = () => { sendCmd('PAIR'); setStatus('Pairing… now choose PAIR on the other ESP (30 s).', 'warn'); };
  $('btnLkPaste').onclick = async () => {
    try { $('lkText').value = await navigator.clipboard.readText(); updateLkCount(); }
    catch (e) { setStatus('The browser did not allow reading the clipboard.', 'bad'); }
  };
  $('lkText').addEventListener('input', updateLkCount);
  $('lkAutoCopy').checked = localStorage.getItem('espkey_autocopy') === '1';
  $('lkAutoCopy').onchange = () => localStorage.setItem('espkey_autocopy', $('lkAutoCopy').checked ? '1' : '0');
  renderInbox();

  setupMouse();
  setConn('off');
  setTarget('here');
  if (!loadCached()) showSyncFacts('Not synced');
  offerReconnect();
  if ('serviceWorker' in navigator) navigator.serviceWorker.register('sw.js').catch((e) => log('Offline mode unavailable: ' + e.message));
}

document.addEventListener('DOMContentLoaded', start);
