// Lazuli — afficher l'écran d'un téléphone Android (appli Lazuli pour Android, « Partager l'écran avec un PC »).
// Le téléphone envoie son image en H.264 sur le canal de données « scr » (morceaux binaires : octet 0 = 1 clé, 2 premier, 4 dernier).
// On la décode (WebCodecs) dans un canvas dont le flux devient la vidéo #v : souris, toucher et clavier marchent comme pour un PC.
// Boutons ◁ ○ ▢ ajoutés à la barre : Retour, Accueil, Applis récentes du téléphone.
(function () {
  'use strict';
  const q = s => document.querySelector(s);
  window.lzScr = ch => {
    if (ch.label !== 'scr') return;
    ch.binaryType = 'arraybuffer';
    if (!('VideoDecoder' in window)) { ch.onopen = () => toastMsg('Ce navigateur ne sait pas afficher l\'écran du téléphone (WebCodecs manquant).'); return; }
    const cv = document.createElement('canvas'), cx = cv.getContext('2d', { alpha: false });
    let dec = null, buf = [], bufKey = false, ts = 0, wantKey = true, streamed = false;
    const mk = () => {
      try { dec?.close(); } catch {}
      dec = new VideoDecoder({
        output: f => { if (cv.width !== f.displayWidth || cv.height !== f.displayHeight) { cv.width = f.displayWidth; cv.height = f.displayHeight; } cx.drawImage(f, 0, 0); f.close(); if (!streamed) { streamed = true; const v = q('#v'); v.srcObject = cv.captureStream(30); v.play().catch(() => {}); } },
        error: () => { wantKey = true; mk(); send(['vid', true]); }, // décodeur cassé : on repart sur la prochaine image clé
      });
      dec.configure({ codec: 'avc1.42E029', optimizeForLatency: true, hardwareAcceleration: 'no-preference' });
    };
    mk();
    const send = m => { try { tx(m); } catch {} }; // tx : app.js (canal « in »)
    ch.onmessage = e => {
      if (typeof e.data === 'string') { let m; try { m = JSON.parse(e.data); } catch { return; } if (m[0] === 'bye') window.leave?.('Le téléphone a arrêté le partage.'); if (m[0] === 'vcfg') wantKey = true; return; }
      const u = new Uint8Array(e.data); if (!u.length) return; const fl = u[0];
      if (fl & 2) { buf = []; bufKey = !!(fl & 1); }
      buf.push(u.subarray(1));
      if (!(fl & 4)) return;
      if (wantKey && !bufKey) return; wantKey = false;
      let n = 0; for (const b of buf) n += b.length; const data = new Uint8Array(n); let o = 0; for (const b of buf) { data.set(b, o); o += b.length; } buf = [];
      if (dec.decodeQueueSize > 8 && !bufKey) { wantKey = true; send(['vid', true]); return; } // en retard : on attend la prochaine image clé plutôt que d'accumuler
      try { dec.decode(new EncodedVideoChunk({ type: bufKey ? 'key' : 'delta', timestamp: ts += 33333, data })); } catch { wantKey = true; mk(); }
    };
    // boutons du téléphone dans la barre du bas
    const bar = q('#bar'), quit = bar?.querySelector('[data-a="quit"]'); const added = [];
    if (bar && quit) for (const [a, ic, t] of [['back', '◁', 'Retour'], ['home', '○', 'Accueil'], ['recents', '▢', 'Applis']]) {
      const b = document.createElement('button'); b.className = 'lzdroid'; b.innerHTML = `${ic}<small>${t}</small>`;
      b.onclick = ev => { ev.stopPropagation(); send(['nav', a]); }; bar.insertBefore(b, quit); added.push(b);
    }
    document.documentElement.classList.add('lz-droid');
    ch.onclose = () => { added.forEach(b => b.remove()); document.documentElement.classList.remove('lz-droid'); try { dec?.close(); } catch {} };
  };
  function toastMsg(t) { const m = q('#msg'); if (m) { m.hidden = false; m.innerHTML = '<p class="muted">' + t.replace(/</g, '&lt;') + '</p>'; } }
})();
