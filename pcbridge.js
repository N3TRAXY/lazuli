// Lazuli mobile — chargé dans la vraie interface de Lazuli ouverte sur le téléphone (avant app.js).
// Remplace le lien interne de l'appli PC par la connexion chiffrée vers le PC (parent.lzBridge).
'use strict';
(() => {
  const P = parent.lzBridge; if (!P) return;
  document.documentElement.classList.add('lz-mobile');
  window.api = { call: (ch, ...a) => P.call(ch, a), on: (ch, cb) => P.on(ch, cb), getPath: () => '' };
  // Erreurs et « page prête » remontées à l'appli : jamais d'écran vide sans explication
  addEventListener('error', e => P.err((e.message || 'erreur') + (e.filename ? ' (' + e.filename.split('/').pop() + ':' + e.lineno + ')' : '')));
  addEventListener('unhandledrejection', e => P.err('promesse : ' + (e.reason && e.reason.message || e.reason)));
  const ready = setInterval(() => { if (document.querySelectorAll('#nav button').length && document.querySelector('#main > *')) { clearInterval(ready); P.ready(); } }, 250);
  // Boutons propres au téléphone : écran du PC, menu, déconnexion
  addEventListener('DOMContentLoaded', () => {
    const top = document.querySelector('header.top'); if (!top) return;
    const box = document.createElement('div'); box.className = 'lzm-acts';
    box.innerHTML = '<button class="b sm p" id="lzm-scr" title="Voir et contrôler l\'écran du PC">🖥 Écran</button><button class="b sm" id="lzm-quit" title="Se déconnecter du PC">⏻</button>';
    top.append(box);
    box.querySelector('#lzm-scr').onclick = () => P.screen();
    box.querySelector('#lzm-quit').onclick = () => P.quit();
    const menu = document.createElement('button'); menu.className = 'lzm-menu'; menu.setAttribute('aria-label', 'Menu'); menu.textContent = '☰';
    top.prepend(menu);
    const nav = document.getElementById('nav');
    menu.onclick = () => document.documentElement.classList.toggle('lzm-open');
    nav?.addEventListener('click', e => { if (e.target.closest('button')) document.documentElement.classList.remove('lzm-open'); });
    document.addEventListener('click', e => { if (document.documentElement.classList.contains('lzm-open') && !e.target.closest('#nav, .lzm-menu')) document.documentElement.classList.remove('lzm-open'); }, true);
  });
})();
