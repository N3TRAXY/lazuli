// ---- Réglages → Lazuli : curseur chat ----
{
  const base = tabs.appset, html0 = base.html, init0 = base.init, enter0 = base.enter;
  const seg = (k, l) => `<div class="seg" style="margin:0">${l.map(([v, n]) => `<button data-cur-k="${k}" data-cur-v="${v}">${n}</button>`).join('')}</div>`;
  const row = (t, d, c) => `<div class="row" style="justify-content:space-between;padding:8px 0;border-top:1px solid var(--line)"><span><b>${t}</b><br><span class="muted">${d}</span></span>${c}</div>`;
  const onoff = [['0', 'Non'], ['1', 'Oui']];
  const COATS = [['black', 'Noir'], ['orange', 'Roux'], ['calico', 'Trois couleurs'], ['jianzhou', 'Jianzhou']];
  base.html = () => html0() + `<div class="card" id="cur-card"><h2>Curseur chat</h2>
    <div class="row" style="justify-content:space-between;padding:8px 0"><span><b>Afficher le chat</b><br><span class="muted">Un petit chat suit ta souris, réagit aux clics, joue avec une pelote et s’endort quand tu ne bouges plus.</span></span><button class="sw" id="cur-on" role="switch" aria-checked="false" aria-label="Curseur chat"></button></div>
    <p class="muted" id="cur-err" role="alert" hidden></p>
    <div style="display:grid;grid-template-columns:repeat(auto-fit,minmax(110px,1fr));gap:8px;padding:8px 0">${COATS.map(([v, n]) => `<button class="b" data-cur-k="coat" data-cur-v="${v}" style="display:grid;justify-items:center;gap:4px;height:auto;padding:8px"><img src="reglages/curseur-${v}.png" alt="" width="80" height="80">${n}</button>`).join('')}</div>
    ${row('Taille', 'La taille du chat à l’écran.', seg('size', [['55', 'Petit'], ['78', 'Moyen'], ['116', 'Grand']]))}
    ${row('Pointeur', 'Ce que le chat poursuit.', seg('pointer', [['0', 'Jouet vert'], ['3', 'Point rouge'], ['4', 'Point noir'], ['1', 'Windows']]))}
    ${row('Traces de pattes', 'De petites empreintes s’effacent derrière lui.', seg('pawprints', onoff))}
    ${row('Petites scènes', 'Il se lave, s’étire, court après sa queue…', seg('fun', onoff))}
    ${row('Caché en plein écran', 'Pendant un jeu ou une vidéo en plein écran.', seg('fullscreen', onoff))}
    ${row('Caché des captures', 'Tu le vois, mais pas tes captures ni ton stream.', seg('hideCapture', onoff))}
    <p class="muted" style="font-size:12px;margin:10px 0 0">D’après CatCursor Native (Nemo) et CatCursor, licence MIT.</p></div>`;
  base.curPaint = s => {
    const c = $('#cur-card'); if (!c || !s) return;
    const b = $('#cur-on'); b.classList.toggle('on', !!s.on); b.setAttribute('aria-checked', !!s.on);
    const e = $('#cur-err'); e.hidden = !s.error; e.textContent = s.error || '';
    for (const x of c.querySelectorAll('[data-cur-k]')) { const on = String(s[x.dataset.curK]) === x.dataset.curV; x.classList.toggle(x.dataset.curK === 'coat' ? 'p' : 'on', on); x.setAttribute('aria-pressed', on); }
  };
  base.init = function (el) {
    init0?.call(this, el);
    el.addEventListener('click', async e => {
      const o = e.target.closest('[data-cur-k]'), sw = e.target.closest('#cur-on'); if (!o && !sw) return;
      try { base.curPaint(await rpc('curseurSet', o ? { [o.dataset.curK]: o.dataset.curV } : { on: !sw.classList.contains('on') })); } catch { toast('Le curseur chat ne répond pas.'); base.curPaint(await rpc('curseurGet').catch(() => null)); }
    });
  };
  base.enter = async function (el) { enter0?.call(this, el); base.curPaint(await rpc('curseurGet').catch(() => null)); };
  window.api.on('curseur', s => base.curPaint(s)); // changé ailleurs (menu du chat près de l'horloge)
}
