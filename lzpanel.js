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
    if (m[0] === 'rpcr' || m[0] === 'apir') {
      const w = wait.get(m[1]); if (!w) return; wait.delete(m[1]); clearTimeout(w.t);
      if (m[0] === 'rpcr') w.ok(m[2]); else if (m[2]) w.ok(m[3]); else w.ko(new Error(m[3] || 'Erreur'));
    } else if (m[0] === 'ev') for (const cb of evL.get(m[1]) || []) { try { cb(m[2]); } catch {} }
  };
  const req = (msg, ms = 30000) => new Promise((ok, ko) => {
    if (!ch || ch.readyState !== 'open') return ko(new Error('Pas connecté au PC.'));
    const id = ++seq; wait.set(id, { ok, ko, t: setTimeout(() => { wait.delete(id); ko(new Error('Le PC ne répond pas.')); }, ms) });
    txu([msg[0], id, ...msg.slice(1)]);
  });
  const toast = t => { const d = document.createElement('div'); d.className = 'lztoast'; d.textContent = t; document.body.append(d); setTimeout(() => d.remove(), 2600); };
  const quit = () => { if (confirm('Se déconnecter du PC ?')) leave(); };
  window.lzBridge = {
    call: (name, args) => req(['api', name, Array.isArray(args) ? args : []], 180000),
    on: (name, cb) => { if (!evL.has(name)) evL.set(name, []); evL.get(name).push(cb); },
    screen: () => screenOn(), quit,
  };
  // Fichiers de l'interface demandés par le service worker (appli installée, par internet)
  navigator.serviceWorker?.addEventListener('message', async e => {
    if (e.data?.t !== 'pcfile' || !e.ports[0]) return;
    try { e.ports[0].postMessage(await req(['uif', e.data.path], 180000)); } catch (err) { e.ports[0].postMessage({ error: err.message }); }
  });

  async function load() {
    A.innerHTML = `<div class="lz-load"><img src="icon.svg" alt=""><b>Ouverture de Lazuli…</b><span class="muted small">La première fois, l'interface est copiée depuis le PC (quelques secondes).</span></div>`;
    try {
      for (let i = 0; i < 25 && chu && chu.readyState !== 'open'; i++) await new Promise(ok => setTimeout(ok, 150)); // canal de l'interface prêt
      let r = null; for (let k = 0; k < 3 && !r?.v; k++) r = await req(['uiv'], 5000).catch(() => null); // la toute première demande peut se perdre
      if (!r?.v) throw new Error('OLD');
      await req(['uion'], 8000);
      if (!LAN) { // par internet : les fichiers passent par le service worker
        if (!navigator.serviceWorker) throw new Error('Ce navigateur ne peut pas afficher l\'interface.');
        await Promise.race([navigator.serviceWorker.ready, new Promise(r => setTimeout(r, 6000))]);
        if (!navigator.serviceWorker.controller) throw new Error('RELOAD');
      }
      evL.clear();
      const f = document.createElement('iframe'); f.id = 'lz-frame'; f.title = 'Lazuli'; f.src = `pc/${r.v}/index.html`;
      f.onload = () => A.querySelector('.lz-load')?.remove();
      A.append(f); opened = true;
    } catch (e) {
      const why = e.message === 'OLD' ? 'Redémarre Lazuli sur le PC (ferme-le complètement puis rouvre-le) pour avoir l\'appli complète sur le téléphone.'
        : e.message === 'RELOAD' ? 'Ferme puis rouvre l\'appli Lazuli sur le téléphone pour finir sa mise à jour.' : e.message;
      A.innerHTML = `<div class="lz-load"><img src="icon.svg" alt=""><b>Interface de Lazuli indisponible</b><span class="muted small">${esc(why)}</span>
        <button class="btn p big" id="lz-scr">🖥 Voir l'écran du PC</button><button class="btn" id="lz-retry">Réessayer</button><button class="btn" id="lz-q">Se déconnecter</button></div>`;
      $('#lz-scr').onclick = screenOn; $('#lz-retry').onclick = load; $('#lz-q').onclick = quit;
    }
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
    try { screen.orientation?.unlock?.(); if (document.fullscreenElement) document.exitFullscreen(); } catch {}
    if (!opened) load();
  }
  window.lzApp = {
    open() { $('#home').hidden = true; opened = false; appOn(); },
    home: appOn,
    sync() { tx(['vid', !$('#sess').hidden]); },
    close() { A.hidden = true; A.innerHTML = ''; opened = false; evL.clear(); for (const [, w] of wait) { clearTimeout(w.t); w.ko(new Error('Déconnecté.')); } wait.clear(); },
  };
})();
