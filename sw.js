// Lazuli (appli installée) : garde l'appli en cache pour qu'elle s'ouvre tout de suite, même avec un réseau lent.
// Réseau d'abord pour les fichiers de l'appli (mises à jour immédiates), cache en secours.
// pc/<version>/… = la vraie interface de Lazuli, copiée depuis le PC par la connexion chiffrée (voir lzpanel.js), gardée par version.
const V = 'lazuli-v23', PCV = 'lazuli-pcui';
const FILES = ['./', 'index.html', 'app.js', 'lzsig.js', 'lzpanel.js', 'scrypt.js', 'pwvault.js', 'share.js', 'lznotif.js', 'qrcode.js', 'lzhost.js', 'lzscr.js', 'lznative.js', 'jsqr.js', 'pcbridge.js', 'pcmobile.css', 'style.css', 'manifest.webmanifest', 'icon.svg', 'icon-192.png', 'icon-512.png', 'icon-maskable.png'];
self.addEventListener('install', e => { e.waitUntil(caches.open(V).then(c => c.addAll(FILES)).then(() => self.skipWaiting())); });
self.addEventListener('activate', e => { e.waitUntil(caches.keys().then(l => Promise.all(l.filter(k => k !== V && k !== PCV).map(k => caches.delete(k)))).then(() => self.clients.claim())); });
const SCOPE = new URL(self.registration.scope).pathname;
const oops = (req, why) => req.mode === 'navigate' || req.destination === 'iframe'
  ? new Response('<!doctype html><meta charset="utf-8"><script>parent.lzBridge && parent.lzBridge.fail(' + JSON.stringify(why) + ')</script>', { status: 200, headers: { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' } })
  : new Response('', { status: 404 });
async function pcFile(req, rest) { // rest = <version>/<fichier>
  const c = await caches.open(PCV), hit = await c.match(req, { ignoreSearch: true }); if (hit) return hit;
  const [ver, ...p] = rest.split('/'), file = decodeURIComponent(p.join('/'));
  const wins = (await self.clients.matchAll({ type: 'window', includeUncontrolled: true })).filter(w => !new URL(w.url).pathname.startsWith(SCOPE + 'pc/'));
  if (!wins.length) return oops(req, 'L\'appli du téléphone n\'a pas trouvé sa fenêtre principale.');
  // demandé à toutes les fenêtres de l'appli : seule celle qui est connectée au PC répond (un autre onglet ouvert ne gêne plus)
  const r = await new Promise(ok => {
    let left = wins.length; const t = setTimeout(() => ok({ error: 'délai' }), 180000);
    for (const w of wins) { const mc = new MessageChannel(); mc.port1.onmessage = e => { if (e.data && e.data.skip) { if (--left === 0) { clearTimeout(t); ok({ error: 'aucune fenêtre connectée au PC' }); } return; } clearTimeout(t); ok(e.data); }; w.postMessage({ t: 'pcfile', path: file }, [mc.port2]); }
  });
  if (!r || r.error || r.b64 == null) return oops(req, 'Le PC n\'a pas envoyé la page : ' + ((r && r.error) || 'pas de réponse') + '.');
  const bin = atob(r.b64), b = new Uint8Array(bin.length); for (let i = 0; i < bin.length; i++) b[i] = bin.charCodeAt(i);
  const res = new Response(b, { headers: { 'Content-Type': r.type || 'application/octet-stream' } });
  // nouvelle version de l'interface : les anciennes copies partent
  c.keys().then(ks => ks.forEach(k => { const q = new URL(k.url).pathname; if (!q.startsWith(SCOPE + 'pc/' + ver + '/')) c.delete(k); }));
  await c.put(req, res.clone()); return res;
}
self.addEventListener('fetch', e => {
  const u = new URL(e.request.url);
  if (e.request.method !== 'GET' || u.origin !== location.origin) return;
  if (u.pathname.startsWith(SCOPE + 'pc/')) return e.respondWith(pcFile(e.request, u.pathname.slice(SCOPE.length + 3)));
  e.respondWith(fetch(e.request, { cache: 'no-cache' }).then(r => { if (r.ok) { const c = r.clone(); caches.open(V).then(x => x.put(e.request, c)); } return r; }).catch(() => caches.match(e.request, { ignoreSearch: true }).then(r => r || caches.match('index.html'))));
});
// Notifications du PC (Web Push, envoyées par Lazuli lui-même, contenu chiffré de bout en bout) :
// appli ouverte et visible = petit bandeau dans l'appli ; sinon vraie notification du téléphone.
self.addEventListener('push', e => {
  let n = null; try { n = e.data && e.data.json(); } catch {}
  if (!n || typeof n !== 'object') return;
  e.waitUntil((async () => {
    const wins = await self.clients.matchAll({ type: 'window', includeUncontrolled: true });
    const vis = wins.filter(w => w.visibilityState === 'visible');
    if (vis.length) { for (const w of vis) w.postMessage({ t: 'notif', n }); return; }
    await self.registration.showNotification(String(n.t || 'Lazuli').slice(0, 90), { body: String(n.b || '').slice(0, 160) + (n.pc ? (n.b ? '\n' : '') + '💻 ' + String(n.pc).slice(0, 30) : ''), tag: 'lz-' + String(n.id || Date.now()), icon: 'icon-192.png', badge: 'icon-192.png', timestamp: +n.ts || Date.now(), data: { c: n.c } });
  })());
});
self.addEventListener('notificationclick', e => {
  e.notification.close();
  e.waitUntil(self.clients.matchAll({ type: 'window', includeUncontrolled: true }).then(l => { const w = l.find(x => !new URL(x.url).pathname.startsWith(SCOPE + 'pc/')); return w ? w.focus() : self.clients.openWindow(SCOPE + '?app'); }));
});
