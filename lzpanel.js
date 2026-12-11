// Lazuli mobile — l'appli Lazuli du téléphone, une fois connecté au PC.
// Onglets Accueil, Jeux, Écran, Musique, Plus. « Écran » ouvre le bureau à distance (l'image n'est envoyée que là).
// Les commandes passent par le canal de données WebRTC (chiffré) ; le PC n'accepte qu'une liste fermée (RPC dans feat/remote.js).
'use strict';
(() => {
  const A = $('#app'); let seq = 0, liveT = null, artQ = [], tab = 'home', gamesL = null;
  const wait = new Map();
  window.onPcMsg = m => { if (Array.isArray(m) && m[0] === 'rpcr') { const w = wait.get(m[1]); if (w) { wait.delete(m[1]); clearTimeout(w.t); w.ok(m[2]); } } };
  const rpc = (name, ...args) => new Promise((ok, ko) => {
    if (!ch || ch.readyState !== 'open') return ko(new Error('Pas connecté.'));
    const id = ++seq; wait.set(id, { ok, t: setTimeout(() => { wait.delete(id); ko(new Error('Le PC ne répond pas.')); }, 20000) }); tx(['rpc', id, name, args]);
  });
  const toast = t => { const d = document.createElement('div'); d.className = 'lztoast'; d.textContent = t; document.body.append(d); setTimeout(() => d.remove(), 2600); };
  const done = r => { if (r && r.error) toast('⚠️ ' + r.error); else if (r && r.msg) toast(r.msg); buzz(12); return r; };
  const ago = t => { if (!t) return ''; const m = Math.round((Date.now() - t) / 60000); return m < 1 ? "à l'instant" : m < 60 ? `il y a ${m} min` : m < 1440 ? `il y a ${Math.round(m / 60)} h` : `il y a ${Math.round(m / 1440)} j`; };
  const COLORS = ['#2b5cff', '#8b7cf6', '#ff2d55', '#ff9500', '#ffd60a', '#34c759', '#00e5ff', '#ffffff'];
  const tile = (id, lb) => `<div class="lz-t"><span>${lb}</span><b id="${id}">–</b><i><u id="${id}-b"></u></i></div>`;

  A.innerHTML = `
  <header class="lz-top"><img src="icon.svg" alt=""><div><b id="lz-pcname">Mon PC</b><span class="small"><i class="dot"></i>Connecté</span></div><button id="lz-quit" aria-label="Se déconnecter">⏻</button></header>
  <div class="lz-body">
    <section data-tab="home">
      <div class="lz-tiles">${tile('lz-cpu', 'Processeur')}${tile('lz-gpu', 'Carte graphique')}${tile('lz-ram', 'Mémoire')}${tile('lz-ping', 'Internet')}</div>
      <div class="lz-card lz-now" id="lz-ingame" hidden></div>
      <button class="lz-card lz-big" data-go="screen"><span>🖥</span><div><b>Écran du PC</b><small>Contrôler le PC comme si tu étais devant</small></div><em>›</em></button>
      <div class="lz-card"><h3>En cours de lecture</h3><div class="lz-media"><img class="lz-cover" alt="" hidden><div><b class="lz-mt">Rien en lecture</b><span class="muted small lz-ma"></span></div><button data-m="toggle" class="lz-pp">▶</button></div></div>
      <div class="lz-card"><h3>Raccourcis</h3><div class="lz-grid">
        <button data-a="replay">🎬<small>Enregistrer le moment</small></button><button data-a="shot">📸<small>Photo de l'écran</small></button>
        <button data-a="pgame">🎮<small>Profil Jeu</small></button><button data-a="eco" class="lz-eco">🌿<small>Mode éco</small></button></div></div>
      <div class="lz-card"><h3>Derniers jeux</h3><div class="lz-row-g" id="lz-recent"><span class="muted small">Chargement…</span></div></div>
    </section>
    <section data-tab="games" hidden>
      <input id="lz-gq" type="search" placeholder="Chercher un jeu" autocomplete="off">
      <div class="lz-ggrid" id="lz-games"><span class="muted small">Chargement…</span></div>
    </section>
    <section data-tab="media" hidden>
      <div class="lz-card lz-player"><img class="lz-cover big" alt="" hidden><b class="lz-mt">Rien en lecture</b><span class="muted small lz-ma"></span>
        <div class="lz-ctl"><button data-m="prev">⏮</button><button data-m="toggle" class="lz-pp p">▶</button><button data-m="next">⏭</button></div></div>
      <div class="lz-card"><h3>Volume du PC</h3><label class="lz-vol"><button id="lz-mute">🔊</button><input type="range" id="lz-vol" min="0" max="100" step="2"><span id="lz-volv">–</span></label><span class="muted small" id="lz-vold"></span></div>
    </section>
    <section data-tab="more" hidden>
      <div class="lz-card"><h3>Éclairage</h3><div class="lz-sw">${COLORS.map(c => `<button data-c="${c}" style="background:${c}" aria-label="${c}"></button>`).join('')}<button data-c="off" class="off">⏻</button></div><div class="lz-chips" id="lz-rgbp"></div></div>
      <div class="lz-card"><h3>Profils</h3><div class="lz-grid">
        <button data-a="pgame">🎮<small>Profil Jeu</small></button><button data-a="pnorm">🖥<small>Profil Normal</small></button>
        <button data-a="eco" class="lz-eco">🌿<small>Mode éco</small></button><button data-a="replay">🎬<small>Enregistrer le moment</small></button></div></div>
      <div class="lz-card"><h3>Presse-papiers</h3><textarea id="lz-cliptx" rows="3" placeholder="Texte à envoyer au PC"></textarea>
        <div class="lz-2"><button class="btn" data-a="clipget">📥 Texte du PC</button><button class="btn p" data-a="clipset">📤 Envoyer au PC</button></div></div>
      <div class="lz-card"><h3>Notifications du PC</h3><div id="lz-notifs"><button class="btn" data-a="notifs">Afficher</button></div></div>
      <div class="lz-card"><h3>Alimentation</h3><div class="lz-grid">
        <button data-p="lock">🔒<small>Verrouiller</small></button><button data-p="sleep">🌙<small>Veille</small></button>
        <button data-p="restart">🔄<small>Redémarrer</small></button><button data-p="shutdown" class="danger">⏻<small>Éteindre</small></button></div>
        <button class="btn lz-cancel" data-p="cancel">✋ Annuler un arrêt prévu</button></div>
    </section>
  </div>
  <nav class="lz-nav">
    <button data-go="home" class="on"><span>⌂</span><small>Accueil</small></button>
    <button data-go="games"><span>🎮</span><small>Jeux</small></button>
    <button data-go="screen" class="lz-scr"><span>🖥</span><small>Écran</small></button>
    <button data-go="media"><span>♫</span><small>Musique</small></button>
    <button data-go="more"><span>☰</span><small>Plus</small></button>
  </nav>`;
  const $$A = s => A.querySelectorAll(s);

  // ---- données ----
  const bar = (id, pct, txt) => { $('#' + id).textContent = txt; const b = $('#' + id + '-b'); if (b) { b.style.width = Math.max(0, Math.min(100, pct || 0)) + '%'; b.className = pct > 85 ? 'hot' : pct > 65 ? 'warm' : ''; } };
  async function live() {
    try {
      const p = await rpc('pc'); if (!p) return;
      bar('lz-cpu', p.cpu, p.cpu + ' %'); bar('lz-ram', p.ram, p.ram + ' %');
      bar('lz-gpu', p.gpu ?? 0, p.gt != null ? Math.round(p.gt) + ' °C' : p.gpu != null ? Math.round(p.gpu) + ' %' : '–');
      bar('lz-ping', p.ping != null ? Math.min(100, p.ping) : 0, p.ping != null ? Math.round(p.ping) + ' ms' : 'hors ligne');
      const g = p.game ? (p.game.name || p.game.exe || String(p.game)) : '';
      $('#lz-ingame').hidden = !g; if (g) $('#lz-ingame').innerHTML = `<span>🎮</span><div><small class="muted">En jeu</small><b>${esc(g)}</b></div><button class="btn" data-a="replay">🎬 Enregistrer</button>`;
    } catch {}
  }
  function media(m) {
    $$A('.lz-mt').forEach(e => e.textContent = m?.title || 'Rien en lecture'); $$A('.lz-ma').forEach(e => e.textContent = m ? [m.artist, m.app].filter(Boolean).join(' · ') : '');
    $$A('.lz-cover').forEach(e => { e.hidden = !m?.thumb; if (m?.thumb) e.src = m.thumb; });
    $$A('.lz-pp').forEach(e => e.textContent = m?.playing ? '⏸' : '▶');
  }
  function vol(v) { if (!v || v.error) return; $('#lz-vol').value = v.vol ?? 0; $('#lz-volv').textContent = v.mute ? 'coupé' : (v.vol ?? '–') + ' %'; $('#lz-mute').textContent = v.mute ? '🔇' : '🔊'; $('#lz-mute').dataset.mute = v.mute ? '1' : ''; $('#lz-vold').textContent = v.name ? 'Sortie : ' + v.name : ''; }
  const gCard = g => `<button class="lz-g" data-g="${g.i}" data-n="${esc(g.name)}"><i data-art="${g.i}">${esc(g.name.slice(0, 1))}</i><small>${esc(g.name)}</small><em class="muted">${esc(g.store || '')}${g.last ? ' · ' + ago(g.last) : ''}</em></button>`;
  async function games() {
    if (!gamesL) gamesL = await rpc('games').catch(() => null);
    const l = gamesL || [];
    $('#lz-recent').innerHTML = l.length ? l.slice(0, 8).map(gCard).join('') : '<span class="muted small">Aucun jeu trouvé.</span>';
    drawGames();
  }
  function drawGames() { const q = $('#lz-gq').value.trim().toLowerCase(), l = (gamesL || []).filter(g => !q || g.name.toLowerCase().includes(q)); $('#lz-games').innerHTML = gamesL ? (l.length ? l.map(gCard).join('') : '<span class="muted small">Aucun jeu.</span>') : '<span class="muted small">Chargement…</span>'; arts(); }
  const artC = {};
  function arts() { // logos des jeux, un par un (petits envois), gardés en mémoire
    for (const el of $$A('[data-art]')) { const i = +el.dataset.art; if (artC[i]) { el.style.backgroundImage = `url("${artC[i]}")`; el.textContent = ''; } else if (artC[i] !== null && !artQ.includes(i)) artQ.push(i); }
    pump();
  }
  let pumping = false;
  async function pump() {
    if (pumping) return; pumping = true;
    while (artQ.length && !A.hidden) { const i = artQ.shift(); const a = await rpc('gameArt', i).catch(() => null); artC[i] = a || null; if (a) for (const el of $$A(`[data-art="${i}"]`)) { el.style.backgroundImage = `url("${a}")`; el.textContent = ''; } }
    pumping = false;
  }
  async function rgbProfiles() { const r = await rpc('rgb').catch(() => null); $('#lz-rgbp').innerHTML = (r?.profiles || []).map(p => `<button data-rp="${esc(p.name)}"><i style="background:${esc(/^#[0-9a-f]{6}$/i.test(p.color || '') ? p.color : '#444')}"></i>${esc(p.name)}</button>`).join(''); }
  async function eco(on) { const r = await rpc('eco', on).catch(() => null); if (r) $$A('.lz-eco').forEach(b => b.classList.toggle('on', !!r.active)); return r; }

  // ---- navigation ----
  function show(t) {
    if (t === 'screen') return screenOn();
    tab = t; $$A('[data-tab]').forEach(s => s.hidden = s.dataset.tab !== t); $$A('.lz-nav [data-go]').forEach(b => b.classList.toggle('on', b.dataset.go === t));
    A.querySelector('.lz-body').scrollTop = 0;
    if (t === 'media') { rpc('media').then(media, () => {}); rpc('volume', null).then(vol, () => {}); }
    if (t === 'more') { rgbProfiles(); eco(); }
  }
  function screenOn() { // bureau à distance : l'image repart, plein écran paysage
    A.hidden = true; $('#sess').hidden = false; tx(['vid', true]); clearInterval(liveT);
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
    $('#lz-pcname').textContent = $('#pc').textContent || 'Mon PC';
    clearInterval(liveT); live(); liveT = setInterval(() => { if (A.hidden) return clearInterval(liveT); live(); }, 2500);
    rpc('media').then(media, () => {}); eco(); if (!gamesL) games(); else arts();
    show(tab);
  }
  window.lzApp = {
    open() { $('#home').hidden = true; tab = 'home'; appOn(); },
    home: appOn,
    sync() { tx(['vid', !$('#sess').hidden]); },
    close() { clearInterval(liveT); A.hidden = true; artQ = []; gamesL = null; },
  };

  // ---- actions ----
  $('#lz-gq').addEventListener('input', drawGames);
  $('#lz-vol').addEventListener('change', e => rpc('volume', +e.target.value).then(vol, () => {}));
  $('#lz-quit').onclick = () => { if (confirm('Se déconnecter du PC ?')) leave(); };
  A.addEventListener('click', async e => {
    const b = e.target.closest('button'); if (!b || b.id === 'lz-quit') return;
    try {
      if (b.dataset.go) return show(b.dataset.go);
      if (b.dataset.m) return media(await rpc('mediaCtl', b.dataset.m));
      if (b.id === 'lz-mute') return vol(await rpc('volume', b.dataset.mute ? 'unmute' : 'mute'));
      if (b.dataset.g != null) { if (confirm(`Lancer « ${b.dataset.n} » sur le PC ?`)) done(await rpc('play', +b.dataset.g)); return; }
      if (b.dataset.c) return done(await rpc('rgbColor', b.dataset.c));
      if (b.dataset.rp) return done(await rpc('rgbProfile', b.dataset.rp));
      if (b.dataset.p) {
        const Q = { sleep: 'Mettre le PC en veille ? La connexion sera coupée.', restart: 'Redémarrer le PC dans 60 s ?', shutdown: 'Éteindre le PC dans 60 s ? Tu ne pourras plus t\'y connecter à distance.' };
        if (Q[b.dataset.p] && !confirm(Q[b.dataset.p])) return; return done(await rpc('power', b.dataset.p));
      }
      switch (b.dataset.a) {
        case 'replay': { const s = await rpc('replay'); if (!s?.running) return toast('Le replay n\'est pas lancé sur le PC (Lazuli › Capture).'); return done(await rpc('replaySave')); }
        case 'shot': return shot();
        case 'pgame': return done(await rpc('profile', true));
        case 'pnorm': return done(await rpc('profile', false));
        case 'eco': { const on = !b.classList.contains('on'); const r = await eco(on); return toast(r?.active ? 'Mode éco activé.' : 'Mode éco désactivé.'); }
        case 'clipget': { const r = await rpc('clipGet'); $('#lz-cliptx').value = r?.text || ''; if (!r?.text) return toast('Le presse-papiers du PC est vide.'); navigator.clipboard?.writeText(r.text).then(() => toast('Texte du PC copié sur le téléphone.'), () => toast('Texte du PC affiché.')); return; }
        case 'clipset': { const t = $('#lz-cliptx').value; if (!t) return toast('Écris ou colle un texte d\'abord.'); return done(await rpc('clipSet', t)); }
        case 'notifs': { const l = await rpc('notifs'); $('#lz-notifs').innerHTML = (l || []).length ? l.map(n => `<div class="lz-n"><span class="muted small">${esc(n.app)} · ${ago(n.t)}</span><b>${esc(n.title)}</b><span class="small">${esc(n.body)}</span></div>`).join('') : '<p class="muted small">Aucune notification récente.</p>'; return; }
      }
    } catch (err) { toast('⚠️ ' + err.message); }
  });
  async function shot() { // photo de l'écran du PC, enregistrée sur le téléphone (l'image repart juste le temps de la prendre)
    const v = $('#v'); tx(['vid', true]); toast('Photo en cours…');
    await new Promise(r => setTimeout(r, 1500));
    if ($('#sess').hidden) tx(['vid', false]);
    if (!v.videoWidth) return toast('Pas encore d\'image.');
    const c = document.createElement('canvas'); c.width = v.videoWidth; c.height = v.videoHeight; c.getContext('2d').drawImage(v, 0, 0);
    c.toBlob(async b => {
      const f = new File([b], `PC-${new Date().toISOString().slice(0, 19).replace(/[T:]/g, '-')}.png`, { type: 'image/png' });
      try { if (navigator.canShare?.({ files: [f] })) { await navigator.share({ files: [f] }); return; } } catch {}
      const a = document.createElement('a'); a.href = URL.createObjectURL(b); a.download = f.name; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 5000); toast('Photo enregistrée.');
    }, 'image/png');
  }
})();
