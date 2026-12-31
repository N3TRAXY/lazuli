// ===== Personnalisation → Curseur : un petit chat animé suit la souris (moteur : feat/curseur.js) =====
{
  const seg = (k, l) => `<div class="seg" style="margin:0">${l.map(([v, n]) => `<button data-cur-k="${k}" data-cur-v="${v}">${n}</button>`).join('')}</div>`;
  const row = (t, d, c) => `<div class="row" style="justify-content:space-between;padding:12px 0"><span><b>${t}</b><br><span class="muted">${d}</span></span>${c}</div>`;
  const sw = (k, t, d) => row(t, d, `<button class="sw" id="cur-${k}" data-cur-sw="${k}" role="switch" aria-checked="false" aria-label="${t}"></button>`);
  const COATS = [['black', 'Noir'], ['orange', 'Roux'], ['calico', 'Trois couleurs'], ['jianzhou', 'Gris et blanc']];
  document.head.insertAdjacentHTML('beforeend', `<style id="cur-css">
.cur-g { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 12px; }
.tab .cur-g button { all: unset; box-sizing: border-box; cursor: pointer; display: grid; justify-items: center; gap: 4px; padding: 16px 8px; border-radius: 10px; background: var(--panel2); color: var(--tx2); font-size: 14px; }
.tab .cur-g button:hover { color: var(--tx); } .tab .cur-g button.on { box-shadow: inset 0 0 0 2px var(--amber); color: var(--tx); font-weight: 600; }
.tab .cur-g button:focus-visible { outline: 2px solid var(--amber); outline-offset: 2px; }
.cur-g img { width: 96px; height: 96px; }
</style>`);
  tabs.curseur = {
    html: () => `<div class="card"><h2>Curseur chat</h2>
      ${sw('on', 'Afficher le chat', 'Il suit ta souris, réagit aux clics, joue avec une pelote et s’endort quand tu ne bouges plus.')}
      <p class="tip" id="cur-err" role="alert" hidden></p></div>
    <div class="card"><h2>Dans l’interface</h2>${row('Clins d’œil aux chats', 'Des oreilles, des pattes et des pelotes, discrètes, aux couleurs de ton thème.', `<button class="sw ${lzChats() ? 'on' : ''}" id="chats-on" role="switch" aria-checked="${lzChats()}" aria-label="Clins d’œil aux chats"></button>`)}</div>
    <div class="card"><h2>Pelage</h2><div class="cur-g">${COATS.map(([v, n]) => `<button data-cur-k="coat" data-cur-v="${v}"><img src="perso/curseur-${v}.png" alt="">${n}</button>`).join('')}</div></div>
    <div class="card"><h2>Options du chat</h2>
      ${row('Taille du chat', 'Petit, moyen ou grand.', seg('size', [['55', 'Petit'], ['78', 'Moyen'], ['116', 'Grand']]))}
      ${row('Ce que le chat poursuit', 'Remplace la flèche de Windows, sauf si tu gardes « Flèche ».', seg('pointer', [['0', 'Jouet vert'], ['3', 'Point rouge'], ['4', 'Point noir'], ['1', 'Flèche']]))}
      ${sw('pawprints', 'Traces de pattes', 'De petites empreintes s’effacent derrière lui.')}
      ${sw('fun', 'Petites scènes', 'Il se lave, s’étire et court après sa queue.')}
      ${sw('fullscreen', 'Caché en plein écran', 'Pendant un jeu ou une vidéo en plein écran.')}
      ${sw('hideCapture', 'Caché des captures', 'Tu le vois, mais il n’apparaît pas dans tes captures ni en direct.')}
      <p class="muted" style="font-size:12px;margin:12px 0 0">Chat d’après CatCursor Native, de Nemo (licence MIT).</p></div>`,
    paint(s) {
      const c = $('#t-curseur'); if (!c || !s || !$('#cur-on')) return;
      for (const b of c.querySelectorAll('[data-cur-sw]')) { const v = s[b.dataset.curSw], on = v === true || v === '1'; b.classList.toggle('on', on); b.setAttribute('aria-checked', on); }
      for (const b of c.querySelectorAll('[data-cur-k]')) { const on = String(s[b.dataset.curK]) === b.dataset.curV; b.classList.toggle('on', on); b.setAttribute('aria-pressed', on); }
      const e = $('#cur-err'); e.hidden = !s.error; e.textContent = s.error || '';
    },
    init(el) {
      el.addEventListener('click', async e => {
        const c = e.target.closest('#chats-on'); if (c) { const v = lzChats(!lzChats()); c.classList.toggle('on', v); c.setAttribute('aria-checked', v); return; }
        const o = e.target.closest('[data-cur-k]'), b = e.target.closest('[data-cur-sw]'); if (!o && !b) return;
        const k = b && b.dataset.curSw, v = b && b.getAttribute('aria-checked') !== 'true';
        try { this.paint(await rpc('curseurSet', o ? { [o.dataset.curK]: o.dataset.curV } : { [k]: k === 'on' ? v : v ? '1' : '0' })); }
        catch { toast('Le curseur chat ne répond pas.'); this.enter(); }
      });
    },
    async enter() { this.paint(await rpc('curseurGet').catch(() => null)); },
  };
  ICON.curseur = '<path d="M5 3l14 7-6 2.2L10.5 19z"/>';
  KW.curseur = 'curseur souris pointeur chat animal compagnon personnalisation';
  window.api.on('curseur', s => tabs.curseur.paint(s));
}
