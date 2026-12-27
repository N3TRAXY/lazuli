// Lazuli — dans l'appli Android (APK) seulement : accueil à trois grands choix au-dessus des écrans de l'appli web.
// Partager mon écran (page share.html de l'APK) · Se connecter à un PC · Mots de passe (+ remplissage automatique).
// Dans le navigateur (appli web), ce fichier ne fait rien.
(function () {
  'use strict';
  const N = window.LzNative; if (!N) return;
  const q = s => document.querySelector(s), H = document.documentElement;
  H.classList.add('lz-apk');
  const home = q('#home'), top = home?.querySelector('.top'); if (!home || !top) return;
  top.insertAdjacentHTML('afterend', `
  <button class="lzn-back" id="lznb" hidden>‹ Accueil</button>
  <section id="lzn">
    <button class="lzn-t" data-go="share"><span>📱</span><b>Partager mon écran</b><small>Ton PC voit ce téléphone et peut s'en servir</small></button>
    <button class="lzn-t" data-go="pc"><span>💻</span><b>Se connecter à un PC</b><small>Voir et utiliser ton PC depuis ce téléphone</small></button>
    <button class="lzn-t" data-go="pw"><span>🔑</span><b>Mots de passe</b><small>Ton coffre, et le remplissage dans les applis</small></button>
  </section>
  <section id="lznpw" class="card"><h2>🔑 Mots de passe</h2><p class="muted small">Pour retrouver ici les mots de passe de ton PC, connecte-toi une fois à ton PC depuis cette appli et choisis « Toujours accepter » sur le PC.</p><button class="btn p big" id="lznpwb">Se connecter à un PC</button></section>
  <section id="lznaf" class="card"><h2>Remplissage dans les applis</h2><p class="muted small" id="lznafs"></p><button class="btn p big" id="lznafb"></button></section>`);
  const st = document.createElement('style');
  st.textContent = `
#lzn{display:grid;gap:12px;margin-bottom:14px}
.lzn-t{display:grid;grid-template-columns:52px 1fr;grid-template-rows:auto auto;align-items:center;column-gap:14px;text-align:left;width:100%;border:1px solid var(--line);border-radius:18px;background:var(--panel);color:var(--tx);padding:18px 16px;font:inherit}
.lzn-t:active{transform:scale(.985);background:var(--panel2)}
.lzn-t span{grid-row:1/3;font-size:30px;width:52px;height:52px;display:grid;place-items:center;border-radius:14px;background:var(--panel2)}
.lzn-t b{font-size:17px}.lzn-t small{color:var(--tx2);font-size:13px}
.lzn-back{border:0;background:none;color:var(--acc);font-weight:600;font-size:16px;font-family:inherit;padding:4px 0 12px;cursor:pointer}
html.lz-apk #inst,html.lz-apk #hostc{display:none!important}
html[data-lzn="home"] #home>section:not(#lzn):not(#msg){display:none!important}
html:not([data-lzn="home"]) #lzn{display:none!important}
html[data-lzn="pc"] #home>section:not(#netc):not(#recent):not(#msg){display:none!important}
html[data-lzn="pw"] #home>section:not(#pvc):not(#lznpw):not(#lznaf):not(#msg){display:none!important}`;
  document.head.appendChild(st);

  const go = m => { H.dataset.lzn = m; q('#lznb').hidden = m === 'home'; if (m !== 'home') q('#msg').hidden = true; if (m === 'pw') drawAf(); scrollTo(0, 0); };
  q('#lzn').onclick = e => {
    const b = e.target.closest('[data-go]'); if (!b) return;
    if (b.dataset.go === 'share') { location.href = 'share.html'; return; }
    go(b.dataset.go);
    if (b.dataset.go === 'pc') setTimeout(() => { const c = q('#ncode'); if (c && !c.value) c.focus(); }, 200);
  };
  q('#lznb').onclick = () => go('home');
  q('#lznpwb').onclick = () => go('pc');
  window.lzBack = () => { // bouton Retour d'Android : true = géré ici
    if (!q('#sess')?.hidden) return true; // en session : on reste (bouton « Quitter » pour sortir)
    const pv = q('#pv'); if (pv && !pv.hidden) { (pv.querySelector('.pvh [data-a="back"]') || pv.querySelector('.pvh [data-a="close"]'))?.click(); return true; } // coffre : une page en arrière
    if (H.dataset.lzn !== 'home') { go('home'); return true; }
    return false;
  };
  // remplissage automatique : une seule action à la fois, dans l'ordre
  function drawAf() {
    window.lzVault?.refresh?.(); q('#lznpw').hidden = !q('#pvc').hidden; // pas encore de coffre ni de PC de confiance
    const s = N.autofillState(); // off | novault | ok
    const t = { off: ['Pour que tes identifiants se remplissent tout seuls dans les applis et les sites, choisis Lazuli comme service de remplissage.', 'Activer le remplissage'],
      novault: ['Lazuli remplit tes identifiants. Il reste à copier ton coffre dans le remplissage : ouvre tes mots de passe ci-dessus, puis touche « 📲 Remplissage automatique Android ».', 'Ouvrir mes mots de passe'],
      ok: ['✅ Activé : tes identifiants se remplissent dans les applis et les sites.', 'Choisir un autre service'] }[s] || ['', ''];
    q('#lznafs').textContent = t[0]; q('#lznafb').textContent = t[1]; q('#lznafb').dataset.s = s;
  }
  q('#lznafb').onclick = e => { const s = e.target.dataset.s; if (s === 'novault') q('#pvopen')?.click(); else N.openAutofill(); };
  document.addEventListener('visibilitychange', () => { if (!document.hidden && H.dataset.lzn === 'pw') drawAf(); });
  go(new URLSearchParams(location.search).get('go') || 'home');
})();
