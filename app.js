// Lazuli mobile — appli du téléphone : connexion par code depuis n'importe où (relais public, voir lzsig.js) ou sur le Wi-Fi
// de la maison (page servie par le PC, appairage par QR code), image du PC en WebRTC, souris et clavier au doigt.
'use strict';
const $ = s => document.querySelector(s);
const $$ = s => [...document.querySelectorAll(s)];
const LS = { get: k => { try { return localStorage.getItem(k); } catch { return null; } }, set: (k, v) => { try { v == null ? localStorage.removeItem(k) : localStorage.setItem(k, v); } catch {} } };
const api = async (p, b = {}) => { const r = await fetch('/api/' + p, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ token: LS.get('lz-token'), ...b }) }); const j = await r.json().catch(() => ({})); if (!r.ok) throw Object.assign(new Error(j.error || ('Erreur ' + r.status)), { code: r.status }); return j; };
const msg = (html, retry) => { const m = $('#msg'); m.hidden = false; m.innerHTML = html + (retry ? '<button class="btn big" id="retry">Réessayer</button>' : ''); if (retry) $('#retry').onclick = boot; };
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));

// Appareil modeste (ex. tablette d'entrée de gamme) : on part sur une image plus légère, que le décodeur suit sans retard.
const WEAK = (navigator.hardwareConcurrency || 8) <= 4 || (navigator.deviceMemory || 8) <= 2;
const SHORT = Math.round(Math.min(screen.width, screen.height) * (devicePixelRatio || 1)); // hauteur réelle de l'écran en paysage
const DEF = { screen: '', quality: 'auto', fps: WEAK ? '30' : '60', mode: 'pad', prio: WEAK ? 'smooth' : 'sharp', sens: '1', invert: '0', autohide: '1', stats: '1', awake: '1', vibe: '1', autokbd: '1' };
const prefs = {}; for (const k in DEF) prefs[k] = LS.get('lz-' + k) ?? DEF[k];
if (!['auto', 'eco', 'std', 'hd', 'max'].includes(prefs.quality)) prefs.quality = 'auto'; // anciennes valeurs
const on = k => prefs[k] === '1';
const VIEWPC = location.protocol === 'lzview:'; // ouverte dans Lazuli sur un autre PC (Connexions › Se connecter à un autre PC)
const LAN = location.protocol === 'http:' && location.hostname !== 'localhost'; // servi par le PC sur le Wi-Fi (localhost = essais) // page servie par le PC lui-même (Wi-Fi de la maison)
const STUN = [{ urls: ['stun:stun.l.google.com:19302', 'stun:stun.cloudflare.com:3478'] }];
let NET = null; // session ouverte par code (internet) : { code }
let hello = null, pc = null, ch = null, chu = null, mode = prefs.mode, mods = new Set(), statsT = null, wake = null;

// ---------- Accueil / appairage ----------
async function boot() {
  $('#msg').hidden = true; $('#ready').hidden = true; $('#pairing').hidden = true;
  drawNet();
  if (!LAN) return;
  const code = (location.hash.match(/[#&]p=([\w-]+)/) || [])[1];
  if (code) {
    history.replaceState(null, '', '/');
    $('#pairing').hidden = false;
    $('#devname').value = LS.get('lz-name') || (/Android/i.test(navigator.userAgent) ? (/Mobile/i.test(navigator.userAgent) ? 'Téléphone Android' : 'Tablette Android') : /iPhone/i.test(navigator.userAgent) ? 'iPhone' : /iPad/i.test(navigator.userAgent) ? 'iPad' : VIEWPC ? 'PC (Lazuli)' : 'Mon téléphone');
    $('#pairgo').onclick = async () => {
      $('#pairgo').disabled = true;
      try { const r = await fetch('/api/pair', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ code, name: $('#devname').value }) }); const j = await r.json(); if (!r.ok) throw new Error(j.error); LS.set('lz-token', j.token); LS.set('lz-name', $('#devname').value); boot(); }
      catch (e) { $('#pairing').hidden = true; msg(`<h2>Appairage impossible</h2><p class="muted">${esc(e.message)}</p>`); }
    };
    return;
  }
  if (!LS.get('lz-token')) return msg('<h2>Sur le Wi-Fi de la maison</h2><p class="muted">Sur le PC, ouvre <b>Lazuli › Connexions</b>, active le contrôle à distance puis scanne le QR code avec l\'appareil photo du téléphone.</p>');
  try { hello = await api('hello'); }
  catch (e) { if (e.code === 401) LS.set('lz-token', null); return msg(`<h2>PC injoignable</h2><p class="muted">${esc(e.message === 'Failed to fetch' ? 'Vérifie que le téléphone est sur le même Wi-Fi que le PC et que Lazuli est ouvert.' : e.message)}</p>`, true); }
  $('#pc').textContent = hello.pc;
  if (LS.get('lz-quality') === null && hello.quality) prefs.quality = hello.quality; // qualité par défaut choisie sur le PC
  $('#screen').innerHTML = hello.screens.map(s => `<option value="${esc(s.id)}">${esc(s.name)} — ${s.w}×${s.h}</option>`).join('');
  if (hello.screens.some(s => s.id === prefs.screen)) $('#screen').value = prefs.screen; else prefs.screen = $('#screen').value;
  $('#mode').value = prefs.mode; syncSettings();
  $('#ready').hidden = false;
  if (hello.busy) msg('<p class="muted">Un autre appareil contrôle déjà le PC : te connecter lui retirera la main.</p>');
}
$('#screen').onchange = e => { prefs.screen = e.target.value; LS.set('lz-screen', prefs.screen); };
$('#mode').onchange = e => { prefs.mode = e.target.value; LS.set('lz-mode', prefs.mode); mode = prefs.mode; };

// ---------- Réglages (accueil + panneau en session, appliqués tout de suite) ----------
function syncSettings() {
  for (const el of $$('[data-k]')) { const k = el.dataset.k; if (!(k in prefs)) continue; if (el.type === 'checkbox') el.checked = on(k); else el.value = prefs[k]; }
  $('#stats').hidden = !on('stats');
}
for (const el of $$('[data-k]')) {
  if (el.closest('#keys')) continue;
  el.addEventListener(el.type === 'range' ? 'input' : 'change', () => {
    const k = el.dataset.k; if (!(k in prefs)) return;
    prefs[k] = el.type === 'checkbox' ? (el.checked ? '1' : '0') : el.value; LS.set('lz-' + k, prefs[k]); syncSettings();
    if (['quality', 'fps', 'prio'].includes(k)) { ad.h = baseH(); ad.f = +prefs.fps; ad.bad = ad.good = 0; sendCfg(); }
    if (k === 'awake') keepAwake();
    if (k === 'autohide') armHide();
  });
}
const baseH = () => Math.min(WEAK ? 720 : 1080, Math.max(480, SHORT || 1080)); // « Auto » : jamais plus grand que l'écran de l'appareil
const ad = { h: baseH(), f: +prefs.fps, bad: 0, good: 0, br: 1, brOk: 0 }; // réglage automatique en cours (br : part du débit max, baissée quand la ligne sature)
const sendCfg = () => tx(['cfg', { quality: prefs.quality, fps: prefs.quality === 'auto' ? ad.f : +prefs.fps, h: ad.h, prio: prefs.prio, br: ad.br }]);
async function keepAwake() {
  try { if (on('awake') && pc && !wake && navigator.wakeLock) { wake = await navigator.wakeLock.request('screen'); wake.addEventListener('release', () => { wake = null; }); } else if ((!on('awake') || !pc) && wake) { await wake.release(); wake = null; } } catch {}
}
document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'visible') keepAwake(); });
const buzz = ms => { if (on('vibe')) navigator.vibrate?.(ms); };

// ---------- Connexion WebRTC ----------
$('#go').onclick = connect;
// Prépare la connexion WebRTC et l'offre (commun au Wi-Fi et à internet)
async function makeOffer(ice) {
    ad.h = baseH(); ad.f = +prefs.fps; ad.bad = ad.good = ad.n = 0; ad.rtt0 = 0; ad.br = 1; ad.brOk = 0;
    pc = new RTCPeerConnection({ iceServers: ice });
    pc.addTransceiver('video', { direction: 'recvonly' }); pc.addTransceiver('audio', { direction: 'recvonly' });
    ch = pc.createDataChannel('in', { ordered: true });
    ch.onopen = () => window.lzApp?.sync(); // image envoyée seulement sur l'onglet Écran
    ch.onmessage = onDc; // réponses du PC
    chu = pc.createDataChannel('ui', { ordered: true }); chu.onmessage = onDc;
    pc.ondatachannel = e => window.lzScr?.(e.channel); // écran d'un téléphone Android (lzscr.js) // interface de Lazuli (gros envois à part, la souris reste rapide)
    const v = $('#v'), ms = new MediaStream();
    pc.ontrack = e => { ms.addTrack(e.track); v.srcObject = ms; try { e.receiver.jitterBufferTarget = 0; } catch {} try { e.receiver.playoutDelayHint = 0; } catch {} };
    pc.onconnectionstatechange = () => { if (['failed', 'closed'].includes(pc?.connectionState) && (!$('#sess').hidden || !$('#app').hidden)) { const n = NET; leave('La connexion a été perdue.').then(() => { if (n && n.re) relink(n.code); }); } }; // avant la session : géré par la connexion elle-même
    const off = await pc.createOffer();
    // départ net tout de suite (sinon WebRTC commence très bas et l'image reste floue quelques secondes)
    const h = prefs.quality === 'auto' ? ad.h : { eco: 720, std: 1080, hd: 1440, max: 2160 }[prefs.quality];
    const start = h <= 720 ? 4000 : h <= 1080 ? 8000 : h <= 1440 ? 14000 : 25000; // kb/s
    // VP8 n'a pas de ligne « fmtp » : sans elle, le débit de départ n'était jamais appliqué (banc du 16/12 : 240p à 10 i/s au lieu de 480-720p à 30 i/s)
    off.sdp = off.sdp.replace(/^a=rtpmap:(\d+) (VP8|VP9|AV1)\/90000\r\n(?![\s\S]*?^a=fmtp:\1 )/gm, (m, pt) => `${m}a=fmtp:${pt} x-google-start-bitrate=${start};x-google-min-bitrate=${Math.round(start / 2)}\r\n`);
    off.sdp = off.sdp.replace(/^(a=fmtp:\d+ [^\r\n]*)/gm, (l) => /apt=|minptime|useinbandfec|x-google-start/.test(l) ? l : `${l};x-google-start-bitrate=${start};x-google-min-bitrate=${Math.round(start / 2)}`);
    await pc.setLocalDescription(off);
    await new Promise(r => { if (pc.iceGatheringState === 'complete') return r(); pc.onicegatheringstatechange = () => pc.iceGatheringState === 'complete' && r(); setTimeout(r, ice.length ? 4000 : 2500); });
    return pc.localDescription.sdp;
}
async function connect() {
  $('#go').disabled = true; $('#go').textContent = 'Connexion…';
  try {
    await makeOffer([]); NET = null;
    const a = await api('connect', { sdp: pc.localDescription.sdp, screen: prefs.screen, quality: prefs.quality, fps: prefs.quality === 'auto' ? ad.f : +prefs.fps, h: ad.h, prio: prefs.prio });
    await pc.setRemoteDescription({ type: 'answer', sdp: a.sdp });
    enterSession();
  } catch (e) { cleanup(); msg(`<h2>Connexion impossible</h2><p class="muted">${esc(e.message)}</p>`, true); }
  $('#go').disabled = false; $('#go').textContent = 'Se connecter';
}
function enterSession() {
  statsT = setInterval(stats, 1000); keepAwake();
  $('#home').hidden = true; window.lzBridge.screen(); // l'appli du téléphone est indépendante : se connecter = voir et contrôler l'écran du PC, rien d'autre
}
function cleanup() { clearInterval(statsT); try { pc?.close(); } catch {} pc = null; ch = null; chu = null; last = {}; keepAwake(); }
async function leave(why) {
  if (NET) { tx(['bye']); await new Promise(r => setTimeout(r, 200)); } else api('bye').catch(() => {});
  cleanup(); NET = null;
  window.lzApp?.close(); $('#sess').hidden = true; $('#home').hidden = false; for (const s of SHEETS) $(s).hidden = true;
  try { document.exitFullscreen?.()?.catch?.(() => {}); } catch {}
  boot().then(() => why && msg(`<p class="muted">${esc(why)}</p>`));
}
const parts = new Map();
function onDc(e) { // messages du PC ; les gros arrivent en morceaux
  let m; try { m = JSON.parse(e.data); } catch { return; }
  if (m[0] === 'part') { const [, id, i, n, str] = m; const p = parts.get(id) || { a: [], k: 0 }; if (!p.a[i]) { p.a[i] = str; p.k++; } parts.set(id, p); if (p.k < n) return; parts.delete(id); try { m = JSON.parse(p.a.join('')); } catch { return; } }
  window.onPcMsg?.(m);
}
const txu = m => { const c = chu && chu.readyState === 'open' ? chu : ch; if (c && c.readyState === 'open') c.send(JSON.stringify(m)); };
const tx = m => { if (ch && ch.readyState === 'open') ch.send(JSON.stringify(m)); };

// ---------- Mesures + réglage automatique (« Auto ») ----------
// Si l'appareil n'arrive plus à suivre (images en retard, perdues, décodage trop long), on baisse la taille d'image puis les i/s ; quand tout va bien longtemps, on remonte d'un cran.
const LADDER = [1080, 900, 720, 540];
let last = {};
async function stats() {
  if (!pc || $('#sess').hidden) return; let fps = 0, rtt = 0, kbps = 0, dec = 0, drop = 0, jb = 0, fh = 0;
  (await pc.getStats()).forEach(r => {
    if (r.type === 'inbound-rtp' && r.kind === 'video') {
      fps = r.framesPerSecond || 0; fh = r.frameHeight || 0;
      if (last.t) {
        kbps = (r.bytesReceived - last.b) * 8 / ((r.timestamp - last.t) || 1);
        const nf = (r.framesDecoded - last.fd) || 0; if (nf > 0) dec = (r.totalDecodeTime - last.td) * 1000 / nf;
        drop = (r.framesDropped || 0) - (last.dr || 0);
        const ne = (r.jitterBufferEmittedCount - last.je) || 0; if (ne > 0) jb = (r.jitterBufferDelay - last.jd) * 1000 / ne;
      }
      last = { t: r.timestamp, b: r.bytesReceived, fd: r.framesDecoded, td: r.totalDecodeTime || 0, dr: r.framesDropped || 0, je: r.jitterBufferEmittedCount || 0, jd: r.jitterBufferDelay || 0 };
    }
    if (r.type === 'candidate-pair' && r.nominated && r.currentRoundTripTime != null) rtt = r.currentRoundTripTime * 1000;
  });
  if (rtt > 0 && last.t) ad.rtt0 = ad.rtt0 ? Math.min(ad.rtt0, rtt) : rtt; // meilleur ping vu : s'il grimpe, la ligne sature (les images font la queue)
  if (last.t && (ad.n || 0) > 3) { // débit adaptatif (toutes qualités) : la ligne sature → −30 % tout de suite, sans toucher à la taille d'image ; remonte de 15 % après 4 s calmes
    const sat = (ad.rtt0 && rtt > ad.rtt0 + 30) || jb > 60;
    if (sat && ad.br > 0.35) { ad.br = Math.max(0.35, +(ad.br * 0.7).toFixed(2)); ad.brOk = 0; sendCfg(); }
    else if (!sat && ad.br < 1 && ++ad.brOk >= 4) { ad.br = Math.min(1, +(ad.br + 0.15).toFixed(2)); ad.brOk = 0; sendCfg(); }
  }
  if (prefs.quality !== 'auto') ad.n = (ad.n || 0) + 1;
  if (prefs.quality === 'auto' && last.t) {
    const queued = NET && (jb > 80 || (ad.rtt0 && rtt > ad.rtt0 + 50));
    const slow = (ad.n = (ad.n || 0) + 1) > 6 && (dec > 900 / ad.f || drop > 4 || jb > 150 || queued); // pas le nombre d'i/s : un écran immobile en envoie peu, ce n'est pas un ralentissement
    if (slow) { ad.bad++; ad.good = 0; } else { ad.good++; ad.bad = Math.max(0, ad.bad - 1); }
    const i = LADDER.findIndex(x => x <= ad.h);
    if (ad.bad >= (NET ? 2 : 4)) { // trop lourd pour l'appareil ou le réseau : on allège (plus vite par internet)
      if (i >= 0 && i < LADDER.length - 1 && LADDER[i + 1] >= 540) ad.h = LADDER[i + 1]; else if (ad.f > 30) ad.f = ad.f > 45 ? 45 : 30;
      ad.bad = 0; sendCfg();
    } else if (ad.good >= 20) { // stable depuis 20 s : on remonte d'un cran
      if (ad.f < +prefs.fps) ad.f = Math.min(+prefs.fps, ad.f + 15); else if (i > 0 && LADDER[i - 1] <= baseH()) ad.h = LADDER[i - 1];
      ad.good = 0; sendCfg();
    }
  }
  const lag = Math.round(rtt / 2 + jb + dec + 8); // retard estimé : réseau + attente + décodage + capture
  if (on('stats')) $('#stats').textContent = `${prefs.quality === 'auto' ? 'Auto · ' : ''}${fh ? fh + 'p · ' : ''}${Math.round(fps)} i/s · retard ~${lag} ms (Wi-Fi ${Math.round(rtt)} · attente ${Math.round(jb)} · décodage ${Math.round(dec)})${drop > 0 ? ' · ' + drop + ' perdues' : ''}${ad.br < 1 ? ' · débit ' + Math.round(ad.br * 100) + ' %' : ''}`;
}

// ---------- Gestes ----------
// Pavé tactile : 1 doigt = bouger, tape = clic, tape-puis-glisse = maintenir, 2 doigts tape = clic droit, 2 doigts glisse = molette, appui long = clic droit.
// Toucher direct : le curseur va là où tu touches, tape = clic, glisse = maintenir, 2 doigts = molette.
const area = $('#touch'); let T = null, rel = { x: 0, y: 0 }, abs = null, raf = 0, wheel = 0, lastTap = 0, holdT = null;
const vidRect = () => { const v = $('#v'), W = v.clientWidth, Hh = v.clientHeight, vw = v.videoWidth || 16, vh = v.videoHeight || 9, s = Math.min(W / vw, Hh / vh); const w = vw * s, h = vh * s; return { x: (W - w) / 2, y: (Hh - h) / 2, w, h, scale: vw / w }; };
let VR = null; const vr = () => VR || (VR = vidRect()); // mis en cache : recalculé seulement quand la taille change
addEventListener('resize', () => { VR = null; }); $('#v').addEventListener('resize', () => { VR = null; });
const norm = t => { const r = vr(); return [(t.clientX - r.x) / r.w, (t.clientY - r.y) / r.h]; };
const flush = () => { raf = 0; if (abs) { tx(['a', abs[0], abs[1]]); abs = null; } if (rel.x || rel.y) { tx(['r', rel.x, rel.y]); rel = { x: 0, y: 0 }; } if (Math.abs(wheel) >= 1) { const w = Math.trunc(wheel); tx(['w', w]); wheel -= w; } };
const queue = () => { if (!raf) raf = requestAnimationFrame(flush); };
const click = (b = 'l') => { tx(['d', b]); tx(['u', b]); };
// Curseur local (mode pavé) : il bouge tout de suite sous le doigt, sans attendre l'image du PC (capture + encodage + réseau + décodage).
// Le PC renvoie sa vraie position (bords d'écran) ; à l'arrêt, il s'efface : le vrai curseur, dans l'image, a rattrapé.
const LC = { x: -1, y: -1, w: 0, h: 0, t: 0, rx: null, ry: null, el: null, hideT: null, syncT: null };
function lcPlace() {
  if (!LC.el) { LC.el = document.createElement('div'); LC.el.id = 'lcur'; LC.el.hidden = true; LC.el.innerHTML = '<svg width="18" height="26" viewBox="0 0 18 26"><path d="M1 1v20l5-5 4 9 3-1.4-4-8.6h7z" fill="#fff" stroke="#000" stroke-width="1.4" stroke-linejoin="round"/></svg>'; $('#sess').append(LC.el); }
  const r = vr(); LC.el.style.transform = `translate(${Math.round(r.x + LC.x * r.w)}px,${Math.round(r.y + LC.y * r.h)}px)`;
}
function lcMove(dx, dy) {
  if (LC.x < 0 || !LC.w || mode !== 'pad') return;
  LC.x = Math.min(1, Math.max(0, LC.x + dx / LC.w)); LC.y = Math.min(1, Math.max(0, LC.y + dy / LC.h)); LC.t = performance.now();
  lcPlace(); LC.el.hidden = false;
  clearTimeout(LC.hideT); LC.hideT = setTimeout(() => { LC.el.hidden = true; }, 700);
  clearTimeout(LC.syncT); LC.syncT = setTimeout(() => { if (LC.rx != null) { LC.x = LC.rx; LC.y = LC.ry; lcPlace(); } }, 300); // recalé sur la vraie position
}
window.onPcCur = (x, y, w, h) => { if (!Number.isFinite(+x) || !Number.isFinite(+y)) return; LC.w = +w || LC.w; LC.h = +h || LC.h; LC.rx = +x; LC.ry = +y; if (LC.x < 0 || performance.now() - LC.t > 300) { LC.x = +x; LC.y = +y; } };
area.addEventListener('touchstart', e => {
  e.preventDefault(); armHide(); const n = e.touches.length, t = e.touches[0];
  if (!T) T = { n, x0: t.clientX, y0: t.clientY, x: t.clientX, y: t.clientY, t0: performance.now(), moved: false, drag: false, max: n };
  T.max = Math.max(T.max, n); T.n = n;
  if (n === 2) { T.y = (e.touches[0].clientY + e.touches[1].clientY) / 2; T.x = (e.touches[0].clientX + e.touches[1].clientX) / 2; clearTimeout(holdT); return; }
  if (mode === 'touch') { const [x, y] = norm(t); tx(['a', x, y]); }
  if (mode === 'pad' && performance.now() - lastTap < 280) { T.drag = true; tx(['d', 'l']); }
  clearTimeout(holdT); holdT = setTimeout(() => { if (T && !T.moved && T.max === 1 && !T.drag) { click('r'); buzz(15); T.done = true; } }, 550);
}, { passive: false });
area.addEventListener('touchmove', e => {
  e.preventDefault(); if (!T) return; const t = e.touches[0];
  if (e.touches.length >= 2) {
    const y = (e.touches[0].clientY + e.touches[1].clientY) / 2, x = (e.touches[0].clientX + e.touches[1].clientX) / 2;
    wheel += (T.y - y) * 4 * (on('invert') ? -1 : 1); T.y = y; T.x = x; T.moved = true; queue(); return;
  }
  const dx = t.clientX - T.x, dy = t.clientY - T.y; T.x = t.clientX; T.y = t.clientY;
  if (Math.hypot(t.clientX - T.x0, t.clientY - T.y0) > 8) { T.moved = true; clearTimeout(holdT); }
  if (mode === 'touch') {
    if (T.moved && !T.drag) { T.drag = true; tx(['d', 'l']); }
    abs = norm(t); queue(); // une seule position envoyée par image affichée
  } else {
    const sp = Math.hypot(dx, dy), acc = 1.1 + Math.min(2.2, sp / 9), k = vr().scale * acc * (+prefs.sens || 1); // accélération douce
    const mx = Math.round(dx * k), my = Math.round(dy * k); rel.x += mx; rel.y += my; queue(); lcMove(mx, my);
  }
}, { passive: false });
area.addEventListener('touchend', e => {
  e.preventDefault(); if (!T || e.touches.length) return; clearTimeout(holdT); flush();
  const quick = performance.now() - T.t0 < 250 && !T.moved;
  if (T.drag) tx(['u', 'l']);
  else if (!T.done && quick && T.max >= 2) click('r');
  else if (!T.done && quick) { click('l'); lastTap = performance.now(); }
  if (!quick || T.drag) lastTap = 0;
  T = null;
}, { passive: false });
area.addEventListener('touchcancel', () => { if (T?.drag) tx(['u', 'l']); T = null; clearTimeout(holdT); });
// Souris ou stylet branché sur le téléphone (tablette) : direct
area.addEventListener('pointermove', e => { if (e.pointerType === 'mouse') { abs = norm(e); queue(); } });
area.addEventListener('pointerdown', e => { if (e.pointerType === 'mouse') { flush(); tx(['d', e.button === 2 ? 'r' : e.button === 1 ? 'm' : 'l']); } });
area.addEventListener('pointerup', e => { if (e.pointerType === 'mouse') { flush(); tx(['u', e.button === 2 ? 'r' : e.button === 1 ? 'm' : 'l']); } });
area.addEventListener('wheel', e => { e.preventDefault(); tx(['w', Math.round(-e.deltaY) * (on('invert') ? -1 : 1)]); }, { passive: false });
area.addEventListener('contextmenu', e => e.preventDefault());

// ---------- Menu du bas rétractable ----------
// Toucher la languette = ouvrir/fermer ; glisser vers le bas = cacher, vers le haut = montrer. Se cache tout seul après 4 s sans y toucher (réglable).
let hideT = null;
const SHEETS = ['#keys', '#setsheet', '#pwsheet', '#clipsheet', '#xfersheet'], SBTN = { '#keys': 'keys', '#setsheet': 'set', '#pwsheet': 'pw', '#clipsheet': 'clip', '#xfersheet': 'xfer' };
const sheetsOpen = () => SHEETS.some(s => !$(s).hidden);
function openSheet(id) { // un seul panneau ouvert à la fois
  const show = $(id).hidden;
  for (const s of SHEETS) { $(s).hidden = !(show && s === id); $(`#bar [data-a="${SBTN[s]}"]`)?.classList.toggle('on', show && s === id); }
  if (show && id === '#setsheet') { syncSettings(); window.lzNotif?.draw(); }
  if (show && id === '#pwsheet') pwLoad();
  if (show && id === '#clipsheet') window.clipLoad?.();
  if (show && id === '#xfersheet') window.xferLoad?.();
}
function dock(open) {
  $('#dock').classList.toggle('open', open);
  if (!open) { for (const s of SHEETS) $(s).hidden = true; $$('#bar button').forEach(b => { if (['keys', 'set', 'lz', 'pw', 'clip', 'xfer'].includes(b.dataset.a)) b.classList.remove('on'); }); }
  armHide();
}
function armHide() { clearTimeout(hideT); if (on('autohide') && $('#dock').classList.contains('open')) hideT = setTimeout(() => { if (!sheetsOpen() && document.activeElement !== $('#kb')) dock(false); else armHide(); }, 4000); }
$('#tab').onclick = () => dock(!$('#dock').classList.contains('open'));
{ let y0 = null; const d = $('#dock');
  d.addEventListener('touchstart', e => { y0 = e.touches[0].clientY; armHide(); }, { passive: true });
  d.addEventListener('touchend', e => { if (y0 == null) return; const dy = e.changedTouches[0].clientY - y0; y0 = null; if (dy > 30) dock(false); else if (dy < -30) dock(true); }, { passive: true });
  // depuis le bord bas de l'écran : glisser vers le haut fait réapparaître le menu
  area.addEventListener('touchstart', e => { const t = e.touches[0]; if (!d.classList.contains('open') && t.clientY > innerHeight - 28) { y0 = t.clientY; } }, { passive: true });
  area.addEventListener('touchend', e => { if (y0 != null && !d.classList.contains('open') && e.changedTouches[0].clientY - y0 < -30) dock(true); y0 = null; }, { passive: true });
}

function setMode(m) { mode = m; prefs.mode = m; LS.set('lz-mode', m); const b = $('#modeb'); b.innerHTML = (m === 'pad' ? '🖱<small>Pavé</small>' : '👆<small>Direct</small>'); }
$('#bar').onclick = async e => {
  const b = e.target.closest('button'); if (!b) return; armHide();
  switch (b.dataset.a) {
    case 'kbd': { const k = $('#kb'); k.value = ''; k.focus(); break; }
    case 'keys': openSheet('#keys'); break;
    case 'lz': window.lzApp.home(); break;
    case 'set': openSheet('#setsheet'); break;
    case 'pw': openSheet('#pwsheet'); break;
    case 'clip': openSheet('#clipsheet'); break;
    case 'xfer': openSheet('#xfersheet'); break;
    case 'mode': setMode(mode === 'pad' ? 'touch' : 'pad'); break;
    case 'snd': { const v = $('#v'); v.muted = !v.muted; v.play().catch(() => {}); b.innerHTML = v.muted ? '🔇<small>Son</small>' : '🔊<small>Son</small>'; b.classList.toggle('on', !v.muted); break; }
    case 'scr': { if (!hello || hello.screens.length < 2) break; const i = hello.screens.findIndex(s => s.id === prefs.screen); const s = hello.screens[(i + 1) % hello.screens.length]; prefs.screen = s.id; LS.set('lz-screen', s.id); if (NET) tx(['scr', s.id]); else api('screen', { id: s.id }).catch(() => {}); break; }
    case 'full': document.fullscreenElement ? document.exitFullscreen() : document.documentElement.requestFullscreen?.().catch(() => {}); break;
    case 'quit': leave(); break;
  }
};
$('#setsheet').addEventListener('touchstart', armHide, { passive: true });
// ---------- Mots de passe : le coffre du PC (ouvert sur le PC), un secret à la fois ----------
// « Taper sur le PC » écrit dans le champ où est le curseur du PC ; « Copier » le met dans le presse-papiers du téléphone (effacé après 30 s si possible).
let pwItems = [], pwOpen = null;
const PWICO = { login: '🌐', wifi: '📶', note: '📝', card: '💳' };
const pwEsc = t => String(t ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
const pwToast = t => { const d = document.createElement('div'); d.className = 'lztoast'; d.textContent = t; document.body.append(d); setTimeout(() => d.remove(), 2400); };
async function pwLoad() {
  const L = $('#pwl'); L.innerHTML = '<p class="muted pwmsg">Chargement…</p>';
  let r; try { r = await window.lzRpc('pwList'); } catch (e) { L.innerHTML = `<p class="muted pwmsg">${pwEsc(e.message)}</p>`; return; }
  if (!r || r.error) { L.innerHTML = `<p class="muted pwmsg">${pwEsc(r?.error || 'Lazuli sur le PC n\'est pas à jour : redémarre-le.')}</p>`; return; }
  if (r.state === 'none') { L.innerHTML = '<p class="muted pwmsg">Pas encore de coffre sur ce PC. Crée-le dans Lazuli › Mots de passe.</p>'; return; }
  if (r.state === 'locked') { L.innerHTML = '<p class="muted pwmsg">🔒 Le coffre est verrouillé sur le PC.<br>Ouvre-le sur le PC (Lazuli › Mots de passe), puis touche Réessayer.</p><button id="pwre">Réessayer</button>'; $('#pwre').onclick = pwLoad; return; }
  pwItems = r.items || []; pwDraw();
}
function pwDraw() {
  const q = $('#pwq').value.trim().toLowerCase();
  const al = q ? pwItems.filter(e => (e.site + ' ' + e.user + ' ' + e.sub).toLowerCase().includes(q)) : pwItems, l = al.slice(0, 80);
  $('#pwl').innerHTML = l.length ? l.map(e => `<div class="pwi" data-id="${pwEsc(e.id)}"><div><b>${PWICO[e.type] || '🔑'} ${pwEsc(e.site || '(sans nom)')}${e.fav ? ' ★' : ''}</b></div><div class="muted">${pwEsc(e.user || e.sub || '')}</div>${pwOpen === e.id ? pwActs(e) : ''}</div>`).join('') + (al.length > l.length ? `<p class="muted pwmsg">${l.length} sur ${al.length} : précise la recherche pour voir les autres.</p>` : '')
    : `<p class="muted pwmsg">${pwItems.length ? 'Rien ne correspond.' : 'Le coffre est vide.'}</p>`;
}
function pwActs(e) {
  const b = (f, a, t) => `<button data-f="${f}" data-do="${a}">${t}</button>`;
  if (e.type === 'card') return `<div class="pwa">${b('card.number', 'copy', 'Copier le n°')}${b('card.number', 'type', 'Taper le n° sur le PC')}${b('card.cvc', 'copy', 'Copier le code')}</div>`;
  if (e.type === 'note') return `<div class="pwa">${b('note', 'copy', 'Copier la note')}${b('note', 'type', 'Taper sur le PC')}</div>`;
  return `<div class="pwa">${e.user ? b('user', 'type', 'Taper l\'identifiant') : ''}${b('pass', 'type', 'Taper le mot de passe')}${e.totp ? b('totp', 'type', 'Taper le code 2FA') : ''}${e.user ? b('user', 'copy', 'Copier l\'identifiant') : ''}${b('pass', 'copy', 'Copier le mot de passe')}${e.totp ? b('totp', 'copy', 'Copier le code 2FA') : ''}</div>`;
}
$('#pwq').addEventListener('input', () => { pwOpen = null; pwDraw(); armHide(); });
$('#pwsheet').addEventListener('touchstart', armHide, { passive: true });
$('#pwl').addEventListener('click', async ev => {
  const bt = ev.target.closest('button[data-do]'), it = ev.target.closest('.pwi'); if (!it) return;
  if (!bt) { pwOpen = pwOpen === it.dataset.id ? null : it.dataset.id; return pwDraw(); }
  bt.disabled = true;
  try {
    if (bt.dataset.do === 'type') { const r = await window.lzRpc('pwType', it.dataset.id, bt.dataset.f); pwToast(r?.error || r?.msg || 'Tapé.'); }
    else {
      const r = await window.lzRpc('pwField', it.dataset.id, bt.dataset.f); if (r?.error) { pwToast(r.error); return; }
      await navigator.clipboard.writeText(r.v); pwToast('Copié (effacé dans 30 s).');
      const v = r.v; setTimeout(async () => { try { if (document.hasFocus() && await navigator.clipboard.readText() === v) await navigator.clipboard.writeText(''); } catch {} }, 30000);
    }
  } catch (e) { pwToast(e.message || 'Échec.'); } finally { bt.disabled = false; }
});
$('#keys').onclick = e => {
  const b = e.target.closest('button'); if (!b) return; armHide();
  if (b.dataset.mod) { const m = b.dataset.mod; mods.has(m) ? mods.delete(m) : mods.add(m); b.classList.toggle('on', mods.has(m)); return; }
  if (b.dataset.confirm && !confirm(b.dataset.confirm)) return;
  if (b.dataset.combo) { const p = b.dataset.combo.split('+'); tx(['k', p.pop(), p]); return; }
  if (b.dataset.k) key(b.dataset.k);
};
function key(k) { tx(['k', k, [...mods]]); if (mods.size) { mods.clear(); $$('[data-mod]').forEach(x => x.classList.remove('on')); } }

// ---------- Clavier du téléphone ----------
const kb = $('#kb');
kb.addEventListener('beforeinput', e => {
  const t = e.inputType;
  if (t === 'deleteContentBackward') { e.preventDefault(); key('back'); }
  else if (t === 'insertLineBreak' || t === 'insertParagraph') { e.preventDefault(); key('enter'); }
});
kb.addEventListener('input', () => {
  const s = kb.value; kb.value = ''; if (!s) return;
  if (mods.size && s.length === 1) return key(s.toLowerCase()); // Ctrl + lettre…
  tx(['t', s]);
});
kb.addEventListener('keydown', e => { const m = { Escape: 'esc', Tab: 'tab', ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right', Delete: 'del' }[e.key]; if (m) { e.preventDefault(); key(m); } });

// Le PC dit qu'un champ de texte a été touché : on ouvre le clavier du téléphone (et on le range quand on clique ailleurs).
// Android l'autorise juste après un geste : le clic qui vient d'avoir lieu sert de geste.
window.onPcKbd = on1 => {
  if (!on('autokbd') || $('#sess').hidden) return; const k = $('#kb');
  if (on1) { if (document.activeElement !== k) { k.value = ''; k.focus({ preventScroll: true }); } }
  else if (document.activeElement === k) k.blur();
};
window.addEventListener('pagehide', () => { if (pc && NET) tx(['bye']); else if (pc) navigator.sendBeacon?.('/api/bye', new Blob([JSON.stringify({ token: LS.get('lz-token') })], { type: 'application/json' })); });
// ---------- Connexion par code, depuis n'importe où ----------
const NOTFOUND = 'Appareil introuvable : vérifie le code. Sur un PC, Lazuli doit être ouvert avec « Autoriser les connexions » activé ; sur un téléphone, l\'appli doit être ouverte sur « Recevoir une connexion ».';
const NOLINK = 'Le téléphone et le PC n\'ont pas réussi à se joindre (fréquent en 4G/5G ou sur un Wi-Fi public). Sur le PC, dans Lazuli › Connexions, ajoute une clé de relais TURN gratuite, puis réessaie. Sur le Wi-Fi de la maison, ça marche sans.';
const fmt = c => String(c).replace(/(\d{3})(?=\d)/g, '$1 ');
const pcs = () => { try { const l = JSON.parse(LS.get('lz-pcs') || '[]'); return Array.isArray(l) ? l.filter(p => p && /^\d{6}$/.test(p.code)) : []; } catch { return []; } };
const savePc = p => { const l = pcs().filter(x => x.code !== p.code); l.unshift(p); LS.set('lz-pcs', JSON.stringify(l.slice(0, 12))); };
const devId = () => { let d = LS.get('lz-dev'); if (!d) { d = LZ.hex(12); LS.set('lz-dev', d); } return d; };
const devName = () => LS.get('lz-name') || (/Android/i.test(navigator.userAgent) ? (/Mobile/i.test(navigator.userAgent) ? 'Téléphone Android' : 'Tablette Android') : /iPhone/i.test(navigator.userAgent) ? 'iPhone' : /iPad/i.test(navigator.userAgent) ? 'iPad' : VIEWPC ? 'PC (Lazuli)' : 'Mon téléphone');
const clip = v => String(v || '').slice(0, 60);
function drawNet() {
  $('#netc').hidden = false;
  if (!(window.LZ && globalThis.crypto?.subtle && window.WebSocket)) { $('#netf').hidden = true; $('#nhint').innerHTML = `Pour te connecter depuis n'importe où, installe l'appli <b>Lazuli</b> : <a href="${APP}" style="color:var(--acc)">${APP.replace('https://', '')}</a>`; }
  const l = pcs(); $('#recent').hidden = !l.length; window.lzVault?.refresh();
  $('#rlist').innerHTML = l.map((p, i) => `<div class="rec"><button class="rgo" data-i="${i}"><b>💻 ${esc(p.name || 'PC')}</b><span class="muted small">${fmt(p.code)}${p.trust ? ' · appareil de confiance' : ''}</span></button><button class="rdel" data-del="${i}" aria-label="Oublier ce PC">✕</button></div>`).join('');
}
$('#ncode').addEventListener('input', e => { const d = e.target.value.replace(/\D/g, '').slice(0, 6); e.target.value = fmt(d); LS.set('lz-code', d || null); });
{ const c = LS.get('lz-code') || pcs()[0]?.code; if (c && /^\d{1,6}$/.test(c)) $('#ncode').value = fmt(c); } // le dernier code tapé reste, même après avoir fermé l'appli
$('#netf').addEventListener('submit', e => {
  e.preventDefault(); const code = $('#ncode').value.replace(/\D/g, '');
  if (code.length !== 6) return msg('<p class="muted">Le code fait 6 chiffres.</p>');
  netConnect(code);
});
$('#rlist').addEventListener('click', e => {
  const b = e.target.closest('button'); if (!b) return; const l = pcs();
  if (b.dataset.del != null) { const p = l[+b.dataset.del]; if (p && confirm(`Oublier « ${p.name || fmt(p.code)} » sur ce téléphone ?`)) { LS.set('lz-pcs', JSON.stringify(l.filter(x => x !== p))); drawNet(); } return; }
  const p = l[+b.dataset.i]; if (p) { $('#ncode').value = fmt(p.code); LS.set('lz-code', p.code); netConnect(p.code); }
});
// Coupure réseau (Wi-Fi qui saute, passage en 4G) avec un PC de confiance : reconnexion toute seule, 3 essais. Jamais si quelqu'un a coupé exprès.
let relT = 0;
async function relink(code) {
  const my = ++relT;
  for (const [i, s] of [2, 5, 12].entries()) {
    msg(`<h2>Connexion perdue</h2><p class="muted">Reconnexion automatique, essai ${i + 1} sur 3…</p><button class="btn big" id="relx">Annuler</button>`);
    $('#relx').onclick = () => { relT++; $('#msg').hidden = true; };
    await new Promise(r => setTimeout(r, s * 1000)); if (my !== relT || pc) return;
    await netConnect(code, true); if (my !== relT || pc) return;
  }
  msg('<h2>Connexion perdue</h2><p class="muted">Le PC ne répond plus. Touche-le dans la liste pour réessayer.</p>');
}
async function netConnect(code, auto) {
  if (!auto) relT++;
  const btn = $('#ngo'), st = t => { btn.textContent = t; };
  if (btn.disabled) return; btn.disabled = true; $('#msg').hidden = true;
  const rec = pcs().find(p => p.code === code) || { code }, dst = 'lazuli2-' + code;
  const s = new LZ.Sig('lzp' + LZ.hex(10)), box = [];
  let nudge = null; s.onmsg = (src, d) => { if (src === dst && d && typeof d === 'object') { box.push(d); nudge?.(); } };
  s.onexpire = src => { if (src === dst) { box.push({ lz: 'gone' }); nudge?.(); } };
  const get = (ms, why) => new Promise((ok, ko) => { const t = setTimeout(() => { nudge = null; ko(new Error(why)); }, ms); nudge = () => { if (box.length) { clearTimeout(t); nudge = null; ok(box.shift()); } }; nudge(); });
  let linked = false, k = null, ctx = null;
  try {
    st('Connexion au relais…'); await s.open();
    st('Recherche du PC…');
    const me = await LZ.ecdhNew(); s.send(dst, { lz: 'hello', v: 2, pub: me.pub });
    let m = await get(12000, NOTFOUND);
    if (m.lz === 'gone') throw new Error(NOTFOUND);
    if (m.lz === 'err') throw new Error(m.msg || 'Refusé par le PC.');
    if (m.lz !== 'chal' || typeof m.nonce !== 'string' || typeof m.pub !== 'string') throw new Error('Réponse inattendue du PC : mets Lazuli à jour sur le PC.');
    ctx = m.nonce + '|' + me.pub + '|' + m.pub; k = await LZ.ecdhKey(me, m.pub, 'lz2|' + ctx);
    st('Préparation…');
    NET = { code, pending: true };
    const sdp = await makeOffer(STUN);
    s.send(dst, { lz: 'offer', box: await LZ.seal(k, JSON.stringify({ sdp, dev: devId(), name: devName(), trust: rec.trust ? await LZ.hmac(rec.trust, 'lzt|' + ctx) : null,
      screen: rec.screen || '', quality: prefs.quality, fps: prefs.quality === 'auto' ? ad.f : +prefs.fps, h: ad.h, prio: prefs.prio }), 'lz2o|' + ctx) });
    let asked = false;
    for (;;) {
      m = await get(75000, 'Le PC ne répond plus.'); if (m.lz !== 'wait') break;
      asked = true; st('En attente d\'acceptation…');
      msg(`<h2>Accepte sur l'autre appareil</h2><p class="muted">Une demande s'affiche sur l'autre appareil (sur un PC : dans l'île de Lazuli). Vérifie qu'elle montre le même code :</p><div class="sas">${esc(await LZ.sas(k))}</div>`);
    }
    $('#msg').hidden = true;
    if (m.lz === 'err') throw new Error(m.msg || 'Refusé par le PC.');
    if (m.lz !== 'answer') throw new Error(m.lz === 'gone' ? 'Le PC s\'est déconnecté du relais.' : 'Réponse inattendue du PC.');
    let a = null; try { a = JSON.parse(await LZ.open(k, m.box, 'lz2a|' + ctx + '|' + LZ.fp(sdp))); } catch {}
    if (!a || typeof a.sdp !== 'string' || !LZ.fp(a.sdp)) throw new Error('Réponse du PC illisible : connexion annulée par sécurité.');
    // appareil de confiance sans demande : le PC doit prouver qu'il connaît notre jeton (sinon quelqu'un se fait passer pour lui)
    if (!asked && !(rec.trust && typeof a.proof === 'string' && LZ.eq(await LZ.hmac(rec.trust, 'lztpc|' + ctx), a.proof))) throw new Error('Le PC n\'a pas pu prouver son identité : connexion annulée par sécurité.');
    st('Connexion directe au PC…');
    await pc.setRemoteDescription({ type: 'answer', sdp: a.sdp });
    const ok = await new Promise(r => { const t = setTimeout(() => r(false), 20000); const f = () => { const c = pc?.connectionState; if (c === 'connected') { clearTimeout(t); r(true); } else if (c === 'failed' || c === 'closed' || !pc) { clearTimeout(t); r(false); } }; pc.addEventListener('connectionstatechange', f); f(); });
    if (!ok) throw new Error(NOLINK);
    linked = true;
    NET = { code, re: !!(a.re && (a.trust || rec.trust)) }; hello = { pc: clip(a.pc), screens: Array.isArray(a.screens) ? a.screens : [] }; prefs.screen = String(a.screen || '');
    Object.assign(rec, { name: clip(a.pc) || rec.name, last: Date.now(), screen: prefs.screen }); if (a.trust) rec.trust = a.trust;
    savePc(rec); $('#pc').textContent = hello.pc;
    enterSession();
  } catch (e) {
    if (!linked && e.message === NOLINK && k && pc) { // dire au PC pourquoi (diagnostic dans Connexions)
      try { const t = new Set(); (await pc.getStats()).forEach(r => { if (r.type === 'local-candidate') t.add(r.candidateType + (/:/.test(r.address || '') ? '6' : '')); }); s.send(dst, { lz: 'fail', box: await LZ.seal(k, JSON.stringify({ rc: [...t].join(',') || 'aucun' }), 'lz2f|' + ctx) }); await new Promise(r => setTimeout(r, 300)); } catch {}
    }
    if (!linked) { NET = null; cleanup(); msg(`<h2>Connexion impossible</h2><p class="muted">${esc(e.message === 'Failed to fetch' ? 'Pas d\'internet sur le téléphone ?' : e.message)}</p>`); } }
  finally { s.close('fin'); btn.disabled = false; st('Se connecter'); drawNet(); }
}

// ---------- Installer l'appli (écran d'accueil) ----------
const APP = 'https://n3traxy.github.io/lazuli/';
const STANDALONE = ['standalone', 'fullscreen', 'minimal-ui', 'window-controls-overlay'].some(m => matchMedia(`(display-mode: ${m})`).matches) || navigator.standalone === true || document.referrer.startsWith('android-app://') || new URLSearchParams(location.search).has('app');
// Bouton « Installer » : toujours visible dans le navigateur (jamais dans l'appli installée).
// Pas de mémoire « déjà installée » : après une désinstallation, le bouton revient. « ✕ » le cache 7 jours.
const NOINST = STANDALONE || +(LS.get('lz-noinst') || 0) > Date.now();
let instEv = null;
const HOWTO = /iPhone|iPad/i.test(navigator.userAgent) ? 'Sur iPhone (Safari) : touche <b>Partager</b> (carré avec flèche) puis <b>Sur l\'écran d\'accueil</b>.'
  : 'Dans Chrome : menu <b>⋮</b> en haut à droite, puis <b>Installer l\'application</b> (ou « Ajouter à l\'écran d\'accueil »).';
addEventListener('beforeinstallprompt', e => { e.preventDefault(); instEv = e; if (!NOINST) { $('#inst').hidden = false; $('#insth').textContent = 'Elle s\'ouvrira comme une vraie appli, depuis l\'écran d\'accueil.'; } });
addEventListener('appinstalled', () => { $('#inst').hidden = true; });
$('#instx').onclick = () => { $('#inst').hidden = true; LS.set('lz-noinst', String(Date.now() + 7 * 864e5)); };
$('#instb').onclick = async () => {
  if (LAN) { location.href = APP; return; }
  if (instEv) { instEv.prompt(); const r = await instEv.userChoice.catch(() => null); instEv = null; if (r?.outcome === 'accepted') $('#inst').hidden = true; return; }
  $('#insth').innerHTML = HOWTO; // le navigateur ne propose pas l'installation directe : on montre comment faire
};
if (!NOINST) {
  $('#inst').hidden = false;
  if (LAN) { $('#insth').textContent = 'Pour te connecter aussi hors de la maison : ouvre l\'appli Lazuli, puis installe-la.'; $('#instb').textContent = 'Ouvrir'; }
}
// ---------- Visionneuse sur PC : vrai clavier et code tapé dans Lazuli ----------
if (VIEWPC) {
  document.documentElement.classList.add('viewpc');
  const KN = { Escape: 'esc', Tab: 'tab', Enter: 'enter', Backspace: 'back', Delete: 'del', ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right', Home: 'home', End: 'end', PageUp: 'pgup', PageDown: 'pgdn', Insert: 'ins', PrintScreen: 'prtsc', ' ': 'space' };
  for (let i = 1; i <= 12; i++) KN['F' + i] = 'f' + i;
  addEventListener('keydown', e => {
    if ($('#sess').hidden || /^(INPUT|SELECT|TEXTAREA)$/.test(document.activeElement?.tagName || '')) return;
    if (e.key === 'F11') return; // plein écran de la fenêtre
    const md = []; if (e.ctrlKey) md.push('ctrl'); if (e.altKey) md.push('alt'); if (e.shiftKey) md.push('shift'); if (e.metaKey) md.push('win');
    const nm = KN[e.key] || (/^[a-z0-9]$/i.test(e.key) && (e.ctrlKey || e.altKey || e.metaKey) ? e.key.toLowerCase() : null);
    if (nm) { e.preventDefault(); tx(['k', nm, md]); return; }
    if (e.key.length === 1 && !e.ctrlKey && !e.metaKey && !(e.altKey && !e.getModifierState('AltGraph'))) { e.preventDefault(); tx(['t', e.key]); } // lettres, accents, symboles (AltGr compris)
  }, true);
}
// Code dans l'adresse (QR code affiché dans Lazuli › Connexions, ou visionneuse PC) : connexion directe, sans rien taper
{ const sp = new URLSearchParams(location.search), q = sp.get('code');
  if (q && /^\d{6}$/.test(q)) { sp.delete('code'); try { history.replaceState(null, '', location.pathname + (sp.toString() ? '?' + sp : '') + location.hash); } catch {}
    addEventListener('load', () => setTimeout(() => { if (!$('#ncode') || $('#netf').hidden) return; $('#ncode').value = fmt(q); LS.set('lz-code', q); netConnect(q); }, 300)); } }
boot();
if ('serviceWorker' in navigator && isSecureContext && !LAN) navigator.serviceWorker.register('sw.js').catch(() => {});
