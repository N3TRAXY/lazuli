// Lazuli mobile — notifications du PC sur le téléphone (fin de téléchargement, chauffe, partie terminée, fichier reçu, alertes de Lazuli).
// - Appli fermée : vraie notification Web Push, envoyée par le PC lui-même (pas de serveur à nous) ; contenu chiffré de bout en bout.
//   La clé VAPID est créée ici, une seule fois, et confiée aux PC de confiance : un seul abonnement pour tous les PC.
// - Appli ouverte : relais PeerJS (id lzn-<nid>), contenu chiffré avec une clé qui ne quitte que vers les PC de confiance.
// - Session ouverte : canal de données. Le même id arrivé par plusieurs chemins n'est montré qu'une fois.
'use strict';
(() => {
  const seen = new Map();
  const ub = s => Uint8Array.from(atob(String(s).replace(/-/g, '+').replace(/_/g, '/').padEnd(Math.ceil(String(s).length / 4) * 4, '=')), c => c.charCodeAt(0));
  const same = (a, b) => a.length === b.length && a.every((x, i) => x === b[i]);
  const ICO = { dl: '⬇️', hw: '🌡️', game: '🎮', xfer: '📁', lz: '🔔', win: '💬' };
  const curRec = () => (typeof NET !== 'undefined' && NET && NET.code) ? pcs().find(p => p.code === NET.code) : null;

  function show(n) {
    if (!n || typeof n !== 'object' || typeof n.id !== 'string') return;
    const now = Date.now(); for (const [k, t] of seen) if (now - t > 600000) seen.delete(k);
    if (seen.has(n.id)) return; seen.set(n.id, now);
    const t = String(n.t || 'Lazuli').slice(0, 90), b = String(n.b || '').slice(0, 160);
    if (document.visibilityState === 'visible') {
      const d = document.createElement('div'); d.className = 'lztoast lznotif';
      const h = document.createElement('b'); h.textContent = (ICO[n.c] || '🔔') + ' ' + t; d.append(h);
      if (b) { const p = document.createElement('div'); p.className = 'small'; p.textContent = b; d.append(p); }
      d.onclick = () => d.remove(); document.body.append(d); setTimeout(() => d.remove(), 5000);
      try { if (typeof on === 'function' && on('vibe')) navigator.vibrate?.(30); } catch {}
    } else if (window.Notification && Notification.permission === 'granted') { // appli en fond mais encore vivante (même tag que Web Push : jamais deux fois)
      navigator.serviceWorker?.ready.then(r => r.showNotification(t, { body: b + (n.pc ? (b ? '\n' : '') + '💻 ' + String(n.pc).slice(0, 30) : ''), tag: 'lz-' + n.id, icon: 'icon-192.png', badge: 'icon-192.png', timestamp: +n.ts || now })).catch(() => {});
    }
  }
  navigator.serviceWorker?.addEventListener('message', e => { if (e.data && e.data.t === 'notif') show(e.data.n); });

  // ---- Relais : écoute tant que l'appli est ouverte (seulement si un PC envoie ses notifications) ----
  let rs = null, rT = null, wait = 5000;
  const ids = () => {
    let nid = LS.get('lz-nid'), nk = LS.get('lz-nk'), tok = LS.get('lz-ntok');
    if (!nid) LS.set('lz-nid', nid = LZ.hex(12));
    if (!nk) LS.set('lz-nk', nk = LZ.b64(crypto.getRandomValues(new Uint8Array(32))));
    if (!tok) LS.set('lz-ntok', tok = LZ.hex(12));
    return { nid, nk, tok };
  };
  function relay() {
    clearTimeout(rT);
    if (rs || !(window.LZ && window.WebSocket && globalThis.crypto?.subtle) || !pcs().some(p => p.notif)) return;
    const { nid, nk, tok } = ids(), s = rs = new LZ.Sig('lzn-' + nid, tok);
    s.onmsg = async (src, d) => { if (!d || d.lz !== 'notif' || typeof d.box !== 'string' || d.box.length > 4000) return; try { show(JSON.parse(await LZ.open(nk, d.box, 'lzn|' + nid))); } catch {} };
    s.onclose = why => { if (rs !== s) return; rs = null; if (why === 'taken') return; rT = setTimeout(relay, wait); wait = Math.min(120000, wait * 2); };
    s.open().then(() => { wait = 5000; }, () => {});
  }
  document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'visible' && !rs) { wait = 5000; relay(); } });

  // ---- Abonnement Web Push (une clé VAPID pour tous les PC) ----
  async function subscribe() {
    if (!('serviceWorker' in navigator) || !window.PushManager || !window.Notification || !isSecureContext) return { why: 'Ce navigateur ne reçoit les notifications que quand l\'appli est ouverte.' };
    let perm = Notification.permission; if (perm === 'default') perm = await Notification.requestPermission();
    if (perm !== 'granted') return { why: 'Notifications bloquées : autorise-les pour Lazuli dans les réglages du téléphone, puis réessaie.' };
    let v = null; try { v = JSON.parse(LS.get('lz-vapid') || 'null'); } catch {}
    if (!v || !v.d) { const kp = await crypto.subtle.generateKey({ name: 'ECDSA', namedCurve: 'P-256' }, true, ['sign']); const j = await crypto.subtle.exportKey('jwk', kp.privateKey); v = { x: j.x, y: j.y, d: j.d }; LS.set('lz-vapid', JSON.stringify(v)); }
    const raw = Uint8Array.from([4, ...ub(v.x), ...ub(v.y)]);
    const reg = await Promise.race([navigator.serviceWorker.ready, new Promise((_, ko) => setTimeout(() => ko(new Error('L\'appli finit sa mise à jour : réessaie dans un instant.')), 8000))]);
    let s = await reg.pushManager.getSubscription();
    if (s) { const k = s.options && s.options.applicationServerKey; if (!k || !same(new Uint8Array(k), raw)) { await s.unsubscribe().catch(() => {}); s = null; } }
    if (!s) s = await reg.pushManager.subscribe({ userVisibleOnly: true, applicationServerKey: raw });
    const j = s.toJSON(); return { sub: { endpoint: j.endpoint, keys: j.keys }, vapid: v };
  }
  const remember = r => { const rec = curRec(); if (rec && r && !r.error) { rec.notif = !!r.on; savePc(rec); relay(); } };

  // ---- Réglages (panneau Réglages de la session) ----
  const box = () => document.getElementById('nset');
  async function draw(note) {
    const B = box(); if (!B) return;
    B.innerHTML = '<div class="sh-h" style="margin-top:10px"><b>Notifications du PC</b><span class="muted small">même appli fermée</span></div><p class="muted small">Chargement…</p>';
    let r; try { r = await window.lzRpc('pushGet'); } catch (e) { B.querySelector('p').textContent = e.message; return; }
    if (!r || r.error && !r.names) { B.querySelector('p').textContent = (r && r.error) || 'Lazuli sur le PC n\'est pas à jour : redémarre-le.'; return; }
    if (!r.trusted) { B.querySelector('p').textContent = 'Seulement pour un appareil de confiance : à la prochaine connexion, choisis « Toujours accepter » sur le PC.'; return; }
    const sw = (k, label, val, attr) => `<label class="set"><span>${esc(label)}</span><input type="checkbox" class="sw" ${attr}="${k}"${val ? ' checked' : ''}></label>`;
    const st = note || (r.on ? (r.sub ? 'Actives, même quand l\'appli est fermée.' : 'Actives quand l\'appli est ouverte seulement.') : 'Désactivées.');
    B.innerHTML = `<div class="sh-h" style="margin-top:10px"><b>Notifications du PC</b><span class="muted small">rien pendant « Ne pas déranger »</span></div>
      ${sw('on', 'Recevoir les alertes de ce PC', r.on, 'data-n')}
      <div ${r.on ? '' : 'hidden'}>${Object.entries(r.names).map(([k, l]) => sw(k, (ICO[k] || '') + ' ' + l, r.cats[k], 'data-c')).join('')}
      ${sw('priv', 'Discret : seulement le type d\'alerte', r.priv, 'data-n')}
      <button class="btn" id="ntest" style="width:100%;margin:6px 0">Envoyer une notification de test</button></div>
      <p class="muted small" id="nst">${esc(st)}</p>`;
  }
  async function change(el) {
    const st = t => { const p = document.getElementById('nst'); if (p) p.textContent = t; };
    try {
      let o;
      if (el.dataset.n === 'on' && el.checked) {
        st('Activation…'); const s = await subscribe().catch(e => ({ why: e.message || String(e) })); const { nid, nk } = ids();
        o = { on: true, nid, nk, ...(s.sub ? { sub: s.sub, vapid: s.vapid } : {}) };
        const r = await window.lzRpc('pushSet', o); if (r && r.error) return draw(r.error); remember(r); return draw(s.why || null);
      }
      o = el.dataset.n ? { [el.dataset.n]: el.checked } : { cats: { [el.dataset.c]: el.checked } };
      const r = await window.lzRpc('pushSet', o); if (r && r.error) return draw(r.error); remember(r); if (el.dataset.n) draw();
    } catch (e) { st(e.message || 'Échec.'); }
  }
  document.addEventListener('change', e => { const el = e.target; if (el.closest && el.closest('#nset') && (el.dataset.n || el.dataset.c)) change(el); });
  document.addEventListener('click', async e => {
    if (e.target.id !== 'ntest') return; const b = e.target; b.disabled = true;
    try { const r = await window.lzRpc('pushTest'); const p = document.getElementById('nst'); if (p) p.textContent = (r && (r.error || r.msg)) || 'Envoyée.'; } catch (err) { const p = document.getElementById('nst'); if (p) p.textContent = err.message; }
    b.disabled = false;
  });

  // À chaque connexion : abonnement remis à jour en silence (il peut changer ou expirer)
  setInterval(async () => {
    if (typeof NET === 'undefined' || !NET || NET.pending || NET.nsync || typeof ch === 'undefined' || !ch || ch.readyState !== 'open') return;
    NET.nsync = true; const rec = curRec(); if (!rec || !rec.notif) return;
    try { const s = window.Notification && Notification.permission === 'granted' ? await subscribe() : {}; const { nid, nk } = ids(); remember(await window.lzRpc('pushSet', { nid, nk, ...(s.sub ? { sub: s.sub, vapid: s.vapid } : {}) })); } catch {}
  }, 3000);

  window.lzNotif = { show, draw, relay };
  relay();
})();
