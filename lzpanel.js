// Lazuli mobile — une fois connecté : la VRAIE interface de Lazuli (celle du PC, mêmes thèmes et mêmes boutons), adaptée au téléphone.
// Ses fichiers viennent du PC par la connexion chiffrée (gardés en cache tant qu'ils ne changent pas) ;
// ses appels et ses événements passent par la même connexion (pcbridge.js dans la page, lzBridge ici).
// L'écran du PC (bureau à distance) n'est qu'une option : bouton « Écran » ; l'image n'est envoyée que là.
'use strict';
(() => {
  const A = $('#app'); let seq = 0, opened = false;
  const wait = new Map(), evL = new Map();
  window.onPcMsg = m => {
    if (!Array.isArray(m)) return;
    if (L && !L.done) L.last = Date.now(); // le PC répond : le chargement avance
    if (m[0] === 'rpcr' || m[0] === 'apir') {
      const w = wait.get(m[1]); if (!w) return; wait.delete(m[1]); clearTimeout(w.t);
      if (m[0] === 'rpcr') w.ok(m[2]); else if (m[2]) w.ok(m[3]); else w.ko(new Error(m[3] || 'Erreur'));
    } else if (m[0] === 'end') { window.leave?.(m[1] || 'Le PC a terminé la connexion.');
    } else if (m[0] === 'kbd') { try { window.onPcKbd?.(m[1]); } catch {} // le PC attend du texte (ou plus)
    } else if (m[0] === 'cur') { try { window.onPcCur?.(m[1], m[2], m[3], m[4]); } catch {} // vraie position du curseur (curseur local)
    } else if (m[0] === 'notif') { try { window.lzNotif?.show(m[1]); } catch {} // notification du PC (session ouverte)
    } else if (m[0] === 'ev') for (const cb of evL.get(m[1]) || []) { try { cb(m[2]); } catch {} }
  };
  const req = (msg, ms = 30000) => new Promise((ok, ko) => {
    if (!ch || ch.readyState !== 'open') return ko(new Error('Pas connecté au PC.'));
    const id = ++seq; wait.set(id, { ok, ko, t: setTimeout(() => { wait.delete(id); ko(new Error('Le PC ne répond pas.')); }, ms) });
    txu([msg[0], id, ...msg.slice(1)]);
  });
  const toast = t => { const d = document.createElement('div'); d.className = 'lztoast'; d.textContent = t; document.body.append(d); setTimeout(() => d.remove(), 2600); };
  const quit = () => { if (confirm('Se déconnecter du PC ?')) leave(); };
  // Suivi du chargement : la page n'est montrée que quand elle est prête, sinon un message clair avec « Recharger »
  let L = null, tries = 0;
  const uidiag = (ok, extra) => { try { txu(['uidiag', 0, { ok, ms: L ? Date.now() - L.t0 : 0, files: L?.files || 0, fails: (L?.fails || []).slice(0, 5), errs: (L?.errs || []).slice(0, 5), lan: LAN, sw: !!navigator.serviceWorker?.controller, ua: navigator.userAgent.slice(0, 160), ...extra }]); } catch {} };
  window.lzBridge = {
    call: (name, args) => req(['api', name, Array.isArray(args) ? args : []], 180000),
    on: (name, cb) => { if (!evL.has(name)) { evL.set(name, []); txu(['uisub', 0, name]); } evL.get(name).push(cb); }, // le PC n'envoie que les événements écoutés
    screen: () => screenOn(), quit,
    ready() { if (!L || L.done) return; L.done = true; clearInterval(L.tick); A.querySelector('.lz-load')?.remove(); const f = $('#lz-frame'); if (f) f.style.visibility = ''; tries = 0; uidiag(true); },
    err(m) { if (L && !L.done) L.errs.push(String(m).slice(0, 200)); },
    fail(m) { failed(String(m || 'La page n\'a pas pu être copiée depuis le PC.')); },
  };
  // Fichiers de l'interface demandés par le service worker (appli installée, par internet)
  navigator.serviceWorker?.addEventListener('message', async e => {
    if (e.data?.t !== 'pcfile' || !e.ports[0]) return;
    if (!L || !ch || ch.readyState !== 'open') return e.ports[0].postMessage({ skip: true }); // cette fenêtre n'est pas connectée
    if (L) { L.asked++; L.last = Date.now(); }
    try { const r = await req(['uif', e.data.path], 120000); if (L) { if (r?.error) L.fails.push(e.data.path + ' : ' + r.error); else L.files++; L.last = Date.now(); } e.ports[0].postMessage(r); }
    catch (err) { if (L) L.fails.push(e.data.path + ' : ' + err.message); e.ports[0].postMessage({ error: err.message }); }
  });
  navigator.serviceWorker?.startMessages?.();

  function card(title, text, actions) {
    A.querySelector('.lz-load')?.remove();
    const d = document.createElement('div'); d.className = 'lz-load'; d.innerHTML = `<img src="icon.svg" alt=""><b>${esc(title)}</b><span class="muted small lz-why">${esc(text)}</span>${actions || ''}`;
    A.prepend(d); return d;
  }
  function failed(why) { // l'interface n'est pas venue : on dit pourquoi et on propose de recharger
    if (!L || L.done) return; L.done = true; clearInterval(L.tick); $('#lz-frame')?.remove(); opened = false; tries++;
    const det = [...L.fails.slice(0, 2), ...L.errs.slice(0, 2)].join(' · ');
    const d = card('L\'interface de Lazuli ne s\'est pas chargée', why + (tries >= 2 ? ' Si ça recommence, ferme complètement l\'appli Lazuli du téléphone puis rouvre-la.' : ''),
      `${det ? `<details class="small muted"><summary>Détails</summary>${esc(det)}</details>` : ''}<button class="btn p big" id="lz-retry">↻ Recharger</button><button class="btn" id="lz-scr">🖥 Voir l'écran du PC</button><button class="btn" id="lz-q">Se déconnecter</button>`);
    d.querySelector('#lz-retry').onclick = reload; d.querySelector('#lz-scr').onclick = screenOn; d.querySelector('#lz-q').onclick = quit;
    uidiag(false, { why });
  }
  async function reload() { // repart de zéro : copie de l'interface effacée, appli du téléphone remise à jour
    try { await caches.delete('lazuli-pcui'); } catch {}
    try { const r = await navigator.serviceWorker?.getRegistration(); await r?.update(); } catch {}
    if (tries >= 2 && !LAN && !navigator.serviceWorker?.controller) return location.reload(); // l'appli elle-même n'est pas prête : on la relance (le code est gardé)
    load();
  }

  async function load() {
    $('#lz-frame')?.remove(); A.querySelector('.lz-load')?.remove();
    L = { t0: Date.now(), last: Date.now(), files: 0, asked: 0, fails: [], errs: [], done: false };
    const d = card('Ouverture de Lazuli…', 'La première fois, l\'interface est copiée depuis le PC (quelques secondes).');
    try {
      for (let i = 0; i < 25 && chu && chu.readyState !== 'open'; i++) await new Promise(ok => setTimeout(ok, 150)); // canal de l'interface prêt
      let r = null; for (let k = 0; k < 3 && !r?.v; k++) r = await req(['uiv'], 5000).catch(() => null); // la toute première demande peut se perdre
      if (!r?.v) throw new Error('Lazuli sur le PC n\'est pas à jour : ferme-le complètement puis rouvre-le, et reconnecte-toi.');
      await req(['uion'], 8000);
      if (!LAN) { // par internet : les fichiers passent par le service worker de l'appli
        if (!navigator.serviceWorker) throw new Error('Ce navigateur ne sait pas afficher l\'interface. Ouvre l\'appli avec Chrome ou Safari.');
        await Promise.race([navigator.serviceWorker.ready, new Promise(ok => setTimeout(ok, 6000))]);
        if (!navigator.serviceWorker.controller) throw new Error('L\'appli du téléphone finit sa mise à jour : appuie sur « Recharger ».');
      }
      evL.clear();
      const f = document.createElement('iframe'); f.id = 'lz-frame'; f.title = 'Lazuli'; f.style.visibility = 'hidden'; f.src = `pc/${r.v}/index.html`;
      A.append(f); opened = true;
      const why = d.querySelector('.lz-why');
      L.tick = setInterval(() => { // progression, et panne détectée au lieu d'un écran vide
        if (L.done) return clearInterval(L.tick);
        const now = Date.now(); if (L.files) why.textContent = `Copie de l'interface depuis le PC : ${L.files} fichier${L.files > 1 ? 's' : ''} reçu${L.files > 1 ? 's' : ''}…`;
        if (!LAN && !L.asked && now - L.t0 > 10000) return failed('L\'appli du téléphone n\'a pas demandé l\'interface au PC (mise à jour pas terminée).');
        if (L.fails.length > 3) return failed('Le PC n\'a pas pu envoyer certains fichiers.');
        if (now - L.last > 25000) return failed(L.errs.length ? 'La page s\'est arrêtée sur une erreur.' : 'Plus rien n\'arrive du PC depuis 25 secondes (connexion trop lente ou coupée).');
        if (now - L.t0 > 120000) return failed('Le chargement prend trop de temps.');
      }, 1000);
    } catch (e) { failed(e.message); }
  }
  function screenOn() { // bureau à distance : l'image repart, plein écran paysage
    A.hidden = true; $('#sess').hidden = false; tx(['vid', true]);
    const v = $('#v'); v.play().catch(() => {}); // Android met en pause une vidéo cachée : on la relance
    let n0 = -1; const chk = async k => { // pas d'image après quelques secondes : on redemande au PC
      if ($('#sess').hidden || !pc) return; let n = 0; (await pc.getStats()).forEach(x => { if (x.type === 'inbound-rtp' && x.kind === 'video') n = x.framesDecoded || 0; });
      if (n0 >= 0 && n > n0) return; n0 = n; v.play().catch(() => {}); tx(['vid', true]); if (k < 4) setTimeout(() => chk(k + 1), 1500); else if (!v.videoWidth) toast('Pas d\'image : redémarre Lazuli sur le PC.');
    }; setTimeout(() => chk(0), 1200);
    setMode(mode); syncSettings(); dock(true);
    try { document.documentElement.requestFullscreen?.().then(() => screen.orientation?.lock?.('landscape').catch(() => {})).catch(() => {}); } catch {}
  }
  function appOn() { // retour à l'appli : plus d'image envoyée (moins de données, PC plus léger)
    for (const s of SHEETS) $(s).hidden = true;
    $('#sess').hidden = true; A.hidden = false; tx(['vid', false]);
    try { screen.orientation?.unlock?.(); if (document.fullscreenElement) document.exitFullscreen().catch(() => {}); } catch {}
    if (!opened) load();
  }
  window.lzRpc = (name, ...args) => req(['rpc', name, args], 15000); // appels simples vers le PC (mots de passe…)
  window.lzApp = {
    open() { $('#home').hidden = true; opened = false; appOn(); },
    home: appOn,
    sync() { tx(['vid', !$('#sess').hidden]); },
    close() { if (L) { L.done = true; clearInterval(L.tick); } A.hidden = true; A.innerHTML = ''; opened = false; evL.clear(); for (const [, w] of wait) { clearTimeout(w.t); w.ko(new Error('Déconnecté.')); } wait.clear(); },
  };
})();
