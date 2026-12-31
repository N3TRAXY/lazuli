// ===== Personnalisation → Curseur : un petit chat animé suit la souris (moteur : feat/curseur.js ; races : perso/races.js) =====
{
  const seg = (k, l, a = 'cur-k') => `<div class="seg" style="margin:0">${l.map(([v, n]) => `<button data-${a}="${k}" data-cur-v="${v}">${n}</button>`).join('')}</div>`;
  const row = (t, d, c) => `<div class="row cur-r"><span><b>${t}</b>${d ? `<br><span class="muted">${d}</span>` : ''}</span>${c}</div>`;
  const sw = (k, t, d) => row(t, d, `<button class="sw" id="cur-${k}" data-cur-sw="${k}" role="switch" aria-checked="false" aria-label="${t}"></button>`);
  const rg = (k, t, d, a, b, u) => row(t, d, `<span class="cur-rg"><input type="range" data-cur-rg="${k}" data-u="${u}" min="${a}" max="${b}" aria-label="${t}"><b data-cur-out="${k}"></b></span>`);
  const LK = ['motif', 'pelage', 'c2', 'c3', 'oeilD', 'oeilG', 'coussin', 'oreilles', 'queue', 'poil', 'pattes']; // ce qu'une race décide ; les accessoires restent
  const race = id => { const r = CAT_RACES.find(x => x[0] === id); return r && Object.fromEntries([...LK, 'yeux', 'chapeau', 'cou', 'accent'].map((k, i) => [k, String(r[i + 2] ?? (k === 'yeux' ? 0 : ''))]).filter(([, v]) => v).concat([['ebouriffe', '0']])); };
  // Changer de race garde les accessoires choisis, mais pas ceux qui venaient avec l’ancienne race (les antennes de l’alien).
  const passe = (de, vers, look) => { const a = race(de) || {}; return { ...Object.fromEntries(['chapeau', 'cou'].filter(k => a[k] && look[k] === a[k]).map(k => [k, '0'])), ...race(vers) }; };
  const COL = [['pelage', 'Pelage'], ['c2', 'Deuxième couleur'], ['c3', 'Troisième couleur'], ['oeilD', 'Œil droit'], ['oeilG', 'Œil gauche'], ['coussin', 'Coussinets'], ['accent', 'Accessoires'], ['pelote', 'Pelote']];
  const MOTIF = [[0, 'Uni'], [1, 'Tigré'], [2, 'Trois couleurs'], [3, 'Tigré et blanc'], [4, 'Siamois'], [5, 'Smoking'], [6, 'Léopard'], [7, 'Van'], [8, 'Étoile']];
  const groupe = (t, a, b) => `<h3>${t}</h3><div class="cur-g">${CAT_RACES.slice(CAT_RACES.findIndex(r => r[0] === a), CAT_RACES.findIndex(r => r[0] === b) + 1).map(r => `<button data-race="${r[0]}"><img src="perso/races/${r[0]}.png" alt="" loading="lazy">${r[1]}</button>`).join('')}</div>`;
  document.head.insertAdjacentHTML('beforeend', `<style id="cur-css">
.cur-r { justify-content: space-between; padding: 12px 0; gap: 12px 24px; flex-wrap: wrap; } .cur-r > .seg { flex-wrap: wrap; }
.cur-g { display: grid; grid-template-columns: repeat(auto-fill, minmax(116px, 1fr)); gap: 10px; } #cur-races h3 { margin: 20px 0 10px; font-size: 14px; }
.tab .cur-g button { all: unset; box-sizing: border-box; cursor: pointer; display: grid; justify-items: center; align-content: start; gap: 4px; padding: 10px 6px; border-radius: 10px; background: var(--panel2); color: var(--tx2); font-size: 13px; line-height: 1.25; text-align: center; }
.tab .cur-g button:hover { color: var(--tx); } .tab .cur-g button.on { box-shadow: inset 0 0 0 2px var(--amber); color: var(--tx); font-weight: 600; }
.tab .cur-g button:focus-visible { outline: 2px solid var(--amber); outline-offset: 2px; }
.cur-g img { width: 72px; height: 72px; }
.cur-ap { display: flex; align-items: center; justify-content: center; min-height: 170px; margin: 12px 0; border-radius: 10px; background: linear-gradient(90deg, #dfe3ea 50%, #3a3f4a 50%); overflow: hidden; } .cur-ap img { width: 100%; max-width: 640px; } .cur-ap img.seul { width: 144px; }
.cur-c { display: grid; grid-template-columns: repeat(auto-fill, minmax(150px, 1fr)); gap: 10px; margin-top: 12px; } .cur-c label { display: flex; align-items: center; gap: 10px; font-size: 14px; color: var(--tx2); cursor: pointer; }
.cur-c label[hidden] { display: none; } .cur-c input { width: 40px; height: 32px; padding: 2px; flex: none; cursor: pointer; }
.cur-rg { display: flex; align-items: center; gap: 12px; } .cur-rg input { width: 200px; } .cur-rg b { min-width: 48px; text-align: right; }
</style>`);
  let look = null, id = 'noir', busy = null, timer = 0, retard = {}, vu = '';
  tabs.curseur = {
    html: () => `<div class="card"><h2>Curseur chat</h2>
      ${sw('on', 'Afficher le chat', 'Il suit ta souris, réagit aux clics, joue avec une pelote et s’endort quand tu ne bouges plus.')}
      <p class="tip" id="cur-err" role="alert" hidden></p>
      <div class="cur-ap"><img id="cur-ap" class="seul" src="perso/races/noir.png" alt="Aperçu de ton chat"></div>
      ${row('Fluffy', 'À gauche il est tout fin, à droite tout rond et tout doux.', `<span class="cur-rg"><input type="range" data-lkr="poil" data-u=" %" min="0" max="100" aria-label="Fluffy"><b data-cur-out="poil"></b></span>`)}
      ${row('Ébouriffé', 'À gauche il est bien coiffé, à droite il a les poils en bataille.', `<span class="cur-rg"><input type="range" data-lkr="ebouriffe" data-u=" %" min="0" max="100" aria-label="Ébouriffé"><b data-cur-out="ebouriffe"></b></span>`)}
      <div class="row" style="gap:8px"><button class="b" id="cur-hasard">Au hasard</button><button class="b" id="cur-nu">Retirer les accessoires</button><button class="b" id="cur-retour">Couleurs d’origine</button></div></div>
    <div class="card" id="cur-races"><h2>Race</h2>${groupe('Chats de gouttière', 'noir', 'creme')}${groupe('Chats de race', 'siamois', 'bobtail')}${groupe('Chats imaginaires', 'alien', 'lazuli')}</div>
    <div class="card"><h2>Couleurs</h2><p class="muted" style="margin:0">Pars d’une race, puis change ce que tu veux.</p>
      ${row('Motif', '', seg('motif', MOTIF, 'lk'))}
      <div class="cur-c">${COL.map(([k, n]) => `<label data-c="${k}"><input type="color" data-lkc="${k}">${n}</label>`).join('')}</div></div>
    <div class="card"><h2>Silhouette</h2>
      ${row('Oreilles', '', seg('oreilles', [[0, 'Normales'], [1, 'Grandes'], [2, 'Petites'], [3, 'Pliées'], [4, 'Recourbées']], 'lk'))}
      ${row('Yeux', '', seg('yeux', [[0, 'Normaux'], [1, 'Étoilés']], 'lk'))}
      ${row('Queue', '', seg('queue', [[0, 'Normale'], [1, 'Touffue'], [2, 'Courte'], [3, 'Fine']], 'lk'))}
      ${row('Pattes', '', seg('pattes', [[0, 'Normales'], [1, 'Courtes']], 'lk'))}</div>
    <div class="card"><h2>Accessoires</h2>
      ${row('Tête', '', seg('chapeau', [[0, 'Rien'], [1, 'Nœud'], [6, 'Fleur'], [2, 'Couronne'], [3, 'Fête'], [4, 'Sorcier'], [5, 'Noël'], [8, 'Haut-de-forme'], [9, 'Béret'], [7, 'Auréole'], [10, 'Cornes'], [11, 'Antennes']], 'lk'))}
      ${row('Cou', '', seg('cou', [[0, 'Rien'], [1, 'Grelot'], [2, 'Nœud papillon'], [3, 'Écharpe'], [4, 'Nœud étoilé']], 'lk'))}
      ${row('Lunettes', '', seg('lunettes', [[0, 'Rien'], [1, 'Rondes'], [2, 'De soleil']], 'lk'))}</div>
    <div class="card"><h2>Comportement</h2>
      ${rg('size', 'Taille du chat', '', 40, 160, '')}
      ${rg('speed', 'Vitesse', 'À quelle allure il te rattrape.', 50, 300, ' %')}
      ${rg('opacity', 'Opacité', 'Plus bas, il devient transparent.', 20, 100, ' %')}
      ${row('Ce que le chat poursuit', 'Remplace la flèche de Windows, sauf si tu gardes « Flèche ».', seg('pointer', [['0', 'Jouet vert'], ['3', 'Point rouge'], ['4', 'Point noir'], ['1', 'Flèche']]))}
      ${row('Pelote', 'Elle apparaît quand tu glisses la souris bouton enfoncé.', seg('yarn', [['0', 'Toujours'], ['1', 'Sauf avec un fichier'], ['2', 'Jamais']]))}
      ${sw('pads', 'Coussinets', 'Visibles quand il lève la patte.')}
      ${sw('pawprints', 'Traces de pattes', 'De petites empreintes s’effacent derrière lui.')}
      ${sw('fun', 'Petites scènes', 'Il se lave, s’étire et court après sa queue.')}
      ${sw('fullscreen', 'Caché en plein écran', 'Pendant un jeu ou une vidéo en plein écran.')}
      ${sw('hideCapture', 'Caché des captures', 'Tu le vois, mais il n’apparaît pas dans tes captures ni en direct.')}</div>
    <div class="card"><h2>Dans l’interface</h2>${row('Clins d’œil aux chats', 'Des oreilles, des chats et des pelotes, discrets, aux couleurs de ton thème.', `<button class="sw ${lzChats() ? 'on' : ''}" id="chats-on" role="switch" aria-checked="${lzChats()}" aria-label="Clins d’œil aux chats"></button>`)}
      <p class="muted" style="font-size:12px;margin:12px 0 0">Chat d’après CatCursor Native, de Nemo (licence MIT).</p></div>`,
    paint(s) {
      const c = $('#t-curseur'); if (!c || !s || !$('#cur-on')) return;
      for (const b of c.querySelectorAll('[data-cur-sw]')) { const v = s[b.dataset.curSw], on = v === true || v === '1'; b.classList.toggle('on', on); b.setAttribute('aria-checked', on); }
      for (const b of c.querySelectorAll('[data-cur-k]')) { const on = String(s[b.dataset.curK]) === b.dataset.curV; b.classList.toggle('on', on); b.setAttribute('aria-pressed', on); }
      for (const r of c.querySelectorAll('[data-cur-rg]')) if (!(r.dataset.curRg in retard)) { r.value = s[r.dataset.curRg]; this.out(r); }
      const e = $('#cur-err'); e.hidden = !s.error; e.textContent = s.error || '';
      if (s.look && !busy) { look = { ...s.look }; id = s.race; this.draw(); }
    },
    out(r) { r.style.setProperty('--rv', (r.value - r.min) / (r.max - r.min) * 100 + '%'); $(`[data-cur-out="${r.dataset.curRg || r.dataset.lkr}"]`).textContent = r.value + r.dataset.u; },
    draw() { // boutons et couleurs d'après « look », puis l'aperçu
      const c = $('#t-curseur');
      for (const b of c.querySelectorAll('[data-race]')) { const on = b.dataset.race === id; b.classList.toggle('on', on); b.setAttribute('aria-pressed', on); }
      for (const b of c.querySelectorAll('[data-lk]')) { const on = look[b.dataset.lk] === b.dataset.curV; b.classList.toggle('on', on); b.setAttribute('aria-pressed', on); }
      for (const i of c.querySelectorAll('[data-lkc]')) i.value = '#' + look[i.dataset.lkc];
      for (const r of c.querySelectorAll('[data-lkr]')) { r.value = look[r.dataset.lkr]; this.out(r); }
      c.querySelector('[data-c="c2"]').hidden = look.motif === '0'; c.querySelector('[data-c="c3"]').hidden = !['2', '3', '4', '6'].includes(look.motif);
      $('#cur-retour').disabled = !race(id) || Object.entries(race(id)).every(([k, v]) => look[k] === v);
      const l = JSON.stringify(look); if (l !== vu) { vu = l; this.apercu(l); }
    },
    async apercu(l) {
      const u = await rpc('curseurApercu', look).catch(() => null), i = $('#cur-ap'); if (!i || vu !== l) return;
      if (u) { i.src = u; i.className = ''; } else if (race(id)) { i.src = `perso/races/${id}.png`; i.className = 'seul'; }
    },
    // Regroupe les changements rapprochés (couleur ou réglette qu'on fait glisser) avant de les envoyer au chat.
    later(o) {
      if (o.look) { busy = true; this.draw(); } Object.assign(retard, o);
      clearTimeout(timer); timer = setTimeout(async () => {
        const e = retard; retard = {};
        try { const s = await rpc('curseurSet', e); if (!retard.look) busy = null; this.paint(s); } catch { busy = null; toast('Le curseur chat ne répond pas.'); this.enter(); }
      }, 180);
    },
    set(o, r = id) { look = { ...look, ...o }; id = r; this.later({ look, race: id }); },
    init(el) {
      el.addEventListener('input', e => {
        const c = e.target.dataset.lkc, r = e.target.dataset.curRg, f = e.target.dataset.lkr;
        if (f && look) this.set({ [f]: e.target.value }); else if (c && look) this.set({ [c]: e.target.value.slice(1) }); else if (r) { this.out(e.target); this.later({ [r]: e.target.value }); }
      });
      el.addEventListener('click', async e => {
        const c = e.target.closest('#chats-on'); if (c) { const v = lzChats(!lzChats()); c.classList.toggle('on', v); c.setAttribute('aria-checked', v); return; }
        if (look) {
          const r = e.target.closest('[data-race]'), l = e.target.closest('[data-lk]');
          if (r) return this.set(passe(id, r.dataset.race, look), r.dataset.race);
          if (l) return this.set({ [l.dataset.lk]: l.dataset.curV });
          if (e.target.closest('#cur-nu')) return this.set({ chapeau: '0', cou: '0', lunettes: '0' });
          if (e.target.closest('#cur-retour')) return race(id) && this.set(race(id));
          if (e.target.closest('#cur-hasard')) {
            const n = k => Math.floor(Math.random() * k), q = CAT_RACES[n(CAT_RACES.length)][0], teinte = ['e5484d', 'f0be3c', '3b6fd6', '8a5cf0', '2fae7a', 'ff8ab8', '2b2d38'][n(7)];
            return this.set({ ...race(q), ebouriffe: String(n(3) ? 0 : 20 + n(80)), chapeau: String(n(2) ? 1 + n(11) : 0), cou: String(n(2) ? 1 + n(4) : 0), lunettes: String(n(4) ? 0 : 1 + n(2)), accent: teinte }, q);
          }
        }
        const o = e.target.closest('[data-cur-k]'), b = e.target.closest('[data-cur-sw]'); if (!o && !b) return;
        const k = b && b.dataset.curSw, v = b && b.getAttribute('aria-checked') !== 'true';
        try { this.paint(await rpc('curseurSet', o ? { [o.dataset.curK]: o.dataset.curV } : { [k]: k === 'on' ? v : v ? '1' : '0' })); }
        catch { toast('Le curseur chat ne répond pas.'); this.enter(); }
      });
    },
    async enter() { this.paint(await rpc('curseurGet').catch(() => null)); },
  };
  ICON.curseur = '<path d="M5 3l14 7-6 2.2L10.5 19z"/>';
  KW.curseur = 'curseur souris pointeur chat animal compagnon personnalisation race pelage couleur chapeau collier lunettes fluffy poil ébouriffé';
  window.api.on('curseur', s => tabs.curseur.paint(s));
}
