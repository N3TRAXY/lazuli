// Lazuli mobile — panneau « Lazuli » pendant une session : les fonctions de Lazuli utiles à distance.
// Les commandes passent par le canal de données WebRTC (chiffré) ; le PC n'accepte qu'une liste fermée (RPC dans feat/remote.js).
'use strict';
(() => {
  const P = $('#lzsheet'); let seq = 0, liveT = null, artQ = [];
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

  P.innerHTML = `
    <div class="lz-h"><b>Lazuli</b><span class="muted small" id="lz-game"></span></div>
    <div class="lz-tiles"><div><span>CPU</span><b id="lz-cpu">–</b></div><div><span>RAM</span><b id="lz-ram">–</b></div><div><span>GPU</span><b id="lz-gpu">–</b></div><div><span>Ping</span><b id="lz-ping">–</b></div></div>
    <section><h3>Musique et son</h3>
      <div class="lz-media"><img id="lz-cover" alt="" hidden><div><b id="lz-mt">Rien en lecture</b><span class="muted small" id="lz-ma"></span></div></div>
      <div class="lz-row"><button data-m="prev">⏮</button><button data-m="toggle" id="lz-pp">⏯</button><button data-m="next">⏭</button><button id="lz-mute">🔇</button></div>
      <label class="lz-vol"><span>🔉</span><input type="range" id="lz-vol" min="0" max="100" step="2"><span id="lz-volv">–</span></label><span class="muted small" id="lz-vold"></span></section>
    <section><h3>Jeux</h3><div class="lz-games" id="lz-games"><span class="muted small">Chargement…</span></div></section>
    <section><h3>Raccourcis</h3><div class="lz-grid">
      <button data-a="replay">🎬<small>Enregistrer le moment</small></button><button data-a="shot">📸<small>Photo de l'écran</small></button>
      <button data-a="pgame">🎮<small>Profil Jeu</small></button><button data-a="pnorm">🖥<small>Profil Normal</small></button>
      <button data-a="eco" id="lz-eco">🌿<small>Mode éco</small></button><button data-a="clipget">📋<small>Texte du PC</small></button>
      <button data-a="clipset">📤<small>Envoyer du texte</small></button><button data-a="notifs">🔔<small>Notifications</small></button></div></section>
    <section><h3>Éclairage</h3><div class="lz-sw" id="lz-sw">${COLORS.map(c => `<button data-c="${c}" style="background:${c}" aria-label="${c}"></button>`).join('')}<button data-c="off" class="off">⏻</button></div><div class="lz-chips" id="lz-rgbp"></div></section>
    <section><h3>Alimentation</h3><div class="lz-grid">
      <button data-p="lock">🔒<small>Verrouiller</small></button><button data-p="sleep">🌙<small>Veille</small></button>
      <button data-p="restart">🔄<small>Redémarrer</small></button><button data-p="shutdown" class="danger">⏻<small>Éteindre</small></button>
      <button data-p="cancel">✋<small>Annuler l'arrêt</small></button></div></section>
    <div id="lz-out" class="lz-out" hidden></div>`;

  async function live() {
    try {
      const p = await rpc('pc'); if (!p) return;
      $('#lz-cpu').textContent = p.cpu + ' %'; $('#lz-ram').textContent = p.ram + ' %';
      $('#lz-gpu').textContent = p.gt != null ? Math.round(p.gt) + ' °C' : p.gpu != null ? Math.round(p.gpu) + ' %' : '–';
      $('#lz-ping').textContent = p.ping != null ? Math.round(p.ping) + ' ms' : '–';
      $('#lz-game').textContent = p.game ? '🎮 ' + (p.game.name || p.game.exe || p.game) : '';
    } catch {}
  }
  function media(m) {
    $('#lz-mt').textContent = m?.title || 'Rien en lecture'; $('#lz-ma').textContent = m ? [m.artist, m.app].filter(Boolean).join(' · ') : '';
    $('#lz-cover').hidden = !m?.thumb; if (m?.thumb) $('#lz-cover').src = m.thumb;
    $('#lz-pp').textContent = m?.playing ? '⏸' : '▶';
  }
  function vol(v) { if (!v || v.error) return; $('#lz-vol').value = v.vol ?? 0; $('#lz-volv').textContent = v.mute ? 'coupé' : (v.vol ?? '–') + ' %'; $('#lz-mute').textContent = v.mute ? '🔈' : '🔇'; $('#lz-mute').dataset.mute = v.mute ? '1' : ''; $('#lz-vold').textContent = v.name ? 'Sortie : ' + v.name : ''; }
  async function games() {
    const l = await rpc('games').catch(() => null); const G = $('#lz-games');
    if (!l || !l.length) { G.innerHTML = '<span class="muted small">Aucun jeu trouvé.</span>'; return; }
    G.innerHTML = l.map(g => `<button data-g="${g.i}" data-n="${esc(g.name)}"><i data-art="${g.i}">${esc(g.name.slice(0, 1))}</i><small>${esc(g.name)}</small></button>`).join('');
    artQ = l.map(g => g.i); pumpArt();
  }
  async function pumpArt() { // logos des jeux, un par un (petits envois)
    while (artQ.length && !P.hidden) { const i = artQ.shift(); const a = await rpc('gameArt', i).catch(() => null); const el = P.querySelector(`[data-art="${i}"]`); if (a && el) { el.style.backgroundImage = `url("${a}")`; el.textContent = ''; } }
  }
  async function rgbProfiles() { const r = await rpc('rgb').catch(() => null); $('#lz-rgbp').innerHTML = (r?.profiles || []).map(p => `<button data-rp="${esc(p.name)}"><i style="background:${esc(/^#[0-9a-f]{6}$/i.test(p.color || '') ? p.color : '#444')}"></i>${esc(p.name)}</button>`).join(''); }
  async function eco(on) { const r = await rpc('eco', on).catch(() => null); if (r) $('#lz-eco').classList.toggle('on', !!r.active); return r; }
  const out = html => { const o = $('#lz-out'); o.hidden = !html; o.innerHTML = html || ''; if (html) o.scrollIntoView({ block: 'nearest' }); };

  window.lzPanel = open => {
    clearInterval(liveT);
    if (!open) { artQ = []; return; }
    live(); liveT = setInterval(() => { if (P.hidden) return clearInterval(liveT); live(); }, 2500);
    rpc('media').then(media, () => {}); rpc('volume', null).then(vol, () => {}); eco(); rgbProfiles();
    if (!$('#lz-games [data-g]')) games(); else { artQ = [...P.querySelectorAll('[data-art]')].filter(x => !x.style.backgroundImage).map(x => +x.dataset.art); pumpArt(); }
  };
  P.addEventListener('touchstart', () => armHide(), { passive: true });
  $('#lz-vol').addEventListener('change', e => rpc('volume', +e.target.value).then(vol, () => {}));
  P.addEventListener('click', async e => {
    const b = e.target.closest('button'); if (!b) return; armHide();
    try {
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
        case 'eco': { const on = !$('#lz-eco').classList.contains('on'); const r = await eco(on); return toast(r?.active ? 'Mode éco activé.' : 'Mode éco désactivé.'); }
        case 'clipget': { const r = await rpc('clipGet'); out(`<b>Presse-papiers du PC</b><textarea readonly rows="4">${esc(r?.text || '')}</textarea><button class="btn" id="lz-copy">Copier sur le téléphone</button>`); $('#lz-copy').onclick = () => navigator.clipboard?.writeText(r?.text || '').then(() => toast('Copié.'), () => toast('Copie impossible : sélectionne le texte.')); return; }
        case 'clipset': { out(`<b>Envoyer du texte au presse-papiers du PC</b><textarea id="lz-cliptx" rows="4" placeholder="Colle ou tape ton texte ici"></textarea><button class="btn p" id="lz-send">Envoyer au PC</button>`); $('#lz-send').onclick = async () => done(await rpc('clipSet', $('#lz-cliptx').value)); return; }
        case 'notifs': { const l = await rpc('notifs'); out(`<b>Notifications du PC</b>${(l || []).length ? l.map(n => `<div class="lz-n"><span class="muted small">${esc(n.app)} · ${ago(n.t)}</span><b>${esc(n.title)}</b><span class="small">${esc(n.body)}</span></div>`).join('') : '<p class="muted small">Aucune.</p>'}`); return; }
      }
    } catch (err) { toast('⚠️ ' + err.message); }
  });
  function shot() { // l'image affichée, enregistrée sur le téléphone
    const v = $('#v'); if (!v.videoWidth) return toast('Pas encore d\'image.');
    const c = document.createElement('canvas'); c.width = v.videoWidth; c.height = v.videoHeight; c.getContext('2d').drawImage(v, 0, 0);
    c.toBlob(async b => {
      const f = new File([b], `PC-${new Date().toISOString().slice(0, 19).replace(/[T:]/g, '-')}.png`, { type: 'image/png' });
      try { if (navigator.canShare?.({ files: [f] })) { await navigator.share({ files: [f] }); return; } } catch {}
      const a = document.createElement('a'); a.href = URL.createObjectURL(b); a.download = f.name; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 5000); toast('Photo enregistrée.');
    }, 'image/png');
  }
})();
