// Lazuli mobile — 1) scanner un QR code pour se connecter ; 2) « Recevoir une connexion » : cet appareil affiche son propre code
// (et un QR) et un autre téléphone ou un PC s'y connecte. Même protocole que le PC (lzsig.js : relais PeerJS, clé ECDH,
// code de vérification à 4 chiffres, tout chiffré) : l'appareil qui se connecte n'a rien de spécial à faire.
// Un navigateur ne peut pas être piloté à distance : l'appareil partage sa caméra ou son écran (si le navigateur le permet), et
// chaque demande doit être acceptée ici. Rien ne démarre tout seul : la caméra ne s'allume qu'après « Accepter ».
(function () {
  'use strict';
  if (typeof VIEWPC !== 'undefined' && VIEWPC) return; // dans Lazuli sur PC : le PC reçoit déjà les connexions lui-même
  const q = s => document.querySelector(s);
  const CANSCREEN = !!navigator.mediaDevices?.getDisplayMedia && !/Android|iPhone|iPad/i.test(navigator.userAgent);
  const OK = !!(window.LZ && globalThis.crypto?.subtle && window.WebSocket && window.RTCPeerConnection);

  // ---------- Interface ----------
  const netc = q('#netc'); if (!netc) return;
  q('#ngo').insertAdjacentHTML('afterend', '<button type="button" class="btn big" id="nscan">📷 Scanner un QR code</button>');
  netc.insertAdjacentHTML('afterend', `<section id="hostc" class="card"${OK ? '' : ' hidden'}>
    <h2>Recevoir une connexion</h2>
    <p class="muted small">Un autre téléphone ou un PC se connecte à cet appareil avec son code ou son QR code. Tu acceptes chaque demande ici.</p>
    <label class="set col"><span>Partager</span><select id="hsrc"><option value="env">Caméra arrière</option><option value="user">Caméra avant</option>${CANSCREEN ? '<option value="screen">Écran</option>' : ''}</select></label>
    <button class="btn p big" id="hgo">Afficher mon code</button>
    <div id="hbox" hidden>
      <div class="hcode" id="hcode"></div><div class="hqr" id="hqr"></div>
      <p class="muted small" id="hst"></p>
      <div id="hask" hidden></div>
      <button class="btn big" id="hstop">Arrêter</button>
    </div>
  </section>`);
  document.body.insertAdjacentHTML('beforeend', '<div id="scan" hidden><video id="scanv" playsinline muted></video><div class="scanf"></div><p id="scant">Vise le QR code affiché sur l\'autre appareil</p><button class="btn" id="scanx">Annuler</button></div>');
  const st = document.createElement('style');
  st.textContent = `.hcode{font:700 38px/1.1 ui-monospace,monospace;letter-spacing:4px;text-align:center;margin:16px 0 10px}
.hqr{background:#fff;border-radius:14px;padding:10px;width:min(240px,70vw);margin:0 auto}.hqr svg{display:block;width:100%;height:auto}
#hask{background:var(--panel2);border-radius:14px;padding:14px;margin-top:12px}#hask .row{display:flex;gap:10px;margin-top:12px}#hask .row .btn{flex:1}
#scan{position:fixed;inset:0;z-index:99;background:#000;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:14px}
#scan video{position:absolute;inset:0;width:100%;height:100%;object-fit:cover}#scan p,#scan .btn{position:relative;z-index:1}
#scan p{color:#fff;background:#0009;padding:8px 14px;border-radius:12px;margin-top:62vw}
#scan .scanf{position:absolute;width:62vw;height:62vw;max-width:320px;max-height:320px;border:3px solid #fff;border-radius:20px;box-shadow:0 0 0 100vmax #0007}`;
  document.head.appendChild(st);

  // ---------- 1) Scanner un QR code ----------
  // QR de Lazuli = lien « …/lazuli/?code=123456 » (PC ou téléphone qui reçoit). On accepte aussi 6 chiffres seuls.
  const codeOf = t => { t = String(t || '').trim(); let m = t.match(/[?&#]code=(\d{6})\b/); if (m) return m[1]; m = t.replace(/\s/g, '').match(/^\d{6}$/); return m ? m[0] : null; };
  let scanS = null, scanT = 0, scanDone = true;
  function scanStop() { scanDone = true; clearTimeout(scanT); scanS?.getTracks().forEach(t => t.stop()); scanS = null; q('#scan').hidden = true; }
  const loadJsqr = () => window.jsQR ? Promise.resolve() : new Promise((ok, ko) => { const s = document.createElement('script'); s.src = 'jsqr.js'; s.onload = ok; s.onerror = () => ko(new Error('Lecteur de QR code introuvable.')); document.head.appendChild(s); });
  q('#nscan').onclick = async () => {
    if (!navigator.mediaDevices?.getUserMedia) return msg('<p class="muted">Ce navigateur ne donne pas accès à la caméra. Ouvre plutôt l\'appareil photo du téléphone et vise le QR code : il ouvrira Lazuli avec le code.</p>');
    const v = q('#scanv'); q('#scant').textContent = 'Vise le QR code affiché sur l\'autre appareil'; q('#scan').hidden = false; scanDone = false;
    try {
      scanS = await navigator.mediaDevices.getUserMedia({ video: { facingMode: 'environment', width: { ideal: 1280 } }, audio: false });
      if (scanDone) return scanStop();
      v.srcObject = scanS; await v.play().catch(() => {});
      let det = null; try { if ('BarcodeDetector' in window && (await BarcodeDetector.getSupportedFormats()).includes('qr_code')) det = new BarcodeDetector({ formats: ['qr_code'] }); } catch {}
      if (!det) await loadJsqr();
      const cv = document.createElement('canvas'), cx = cv.getContext('2d', { willReadFrequently: true });
      const tick = async () => {
        if (scanDone) return;
        let txt = null;
        try {
          if (v.readyState >= 2 && v.videoWidth) {
            if (det) txt = (await det.detect(v))[0]?.rawValue;
            else { const s = Math.min(1, 720 / Math.max(v.videoWidth, v.videoHeight)); cv.width = v.videoWidth * s | 0; cv.height = v.videoHeight * s | 0; cx.drawImage(v, 0, 0, cv.width, cv.height); txt = window.jsQR(cx.getImageData(0, 0, cv.width, cv.height).data, cv.width, cv.height, { inversionAttempts: 'dontInvert' })?.data; }
          }
        } catch {}
        if (scanDone) return;
        const c = txt && codeOf(txt);
        if (c) { scanStop(); navigator.vibrate?.(40); q('#ncode').value = fmt(c); LS.set('lz-code', c); netConnect(c); return; }
        if (txt) q('#scant').textContent = 'Ce QR code n\'est pas un code Lazuli.';
        scanT = setTimeout(tick, det ? 150 : 220);
      };
      tick();
    } catch (e) { scanStop(); msg(`<p class="muted">${esc(e.name === 'NotAllowedError' ? 'Accès à la caméra refusé : autorise-le dans les réglages du navigateur, ou vise le QR code avec l\'appareil photo du téléphone.' : e.message)}</p>`); }
  };
  q('#scanx').onclick = scanStop;

  // ---------- 2) Recevoir une connexion ----------
  const H = { s: null, code: null, on: false, chal: new Map(), hellos: [], pc: null, media: null, src: null, busy: false, retry: 0 };
  const hst = t => { q('#hst').textContent = t; };
  const newCode = () => { const a = crypto.getRandomValues(new Uint32Array(1))[0] % 900000 + 100000; return String(a); };
  function drawCode() {
    q('#hcode').textContent = fmt(H.code);
    const link = APP + '?code=' + H.code;
    try { const g = qrcode(0, 'M'); g.addData(link); g.make(); q('#hqr').innerHTML = g.createSvgTag({ cellSize: 6, margin: 2, scalable: true }); } catch { q('#hqr').hidden = true; }
  }
  async function hostOpen() {
    if (!H.on) return;
    H.code ||= LS.get('lz-hcode') || newCode();
    const s = H.s = new LZ.Sig('lazuli2-' + H.code);
    s.onmsg = (src, d) => onHost(src, d).catch(() => {});
    s.onclose = why => { if (H.s !== s || !H.on) return; H.s = null; hst('Relais perdu, nouvelle tentative…'); clearTimeout(H.rt); H.rt = setTimeout(hostOpen, Math.min(30000, 2000 * ++H.retry)); };
    try { await s.open(); }
    catch (e) {
      if (/déjà utilisé/.test(e.message)) { if (!H.on) return; clearTimeout(H.rt); /* onclose a déjà prévu une relance : une seule suffit */ H.code = newCode(); LS.set('lz-hcode', H.code); drawCode(); return hostOpen(); } // code pris par un autre appareil : on en tire un autre
      return; // onclose relance
    }
    H.retry = 0; LS.set('lz-hcode', H.code); drawCode();
    hst(H.pc ? 'Connecté.' : 'En attente… Garde l\'appli ouverte et l\'écran allumé.');
  }
  function hostStart() {
    H.on = true; q('#hgo').hidden = true; q('#hbox').hidden = false; q('#hsrc').disabled = true;
    H.code = LS.get('lz-hcode') || newCode(); drawCode(); hst('Connexion au relais…'); hostOpen();
  }
  function hostEnd(why) {
    try { H.pc?.close(); } catch {} H.pc = null; H.src = null; H.busy = false;
    H.media?.getTracks().forEach(t => t.stop()); H.media = null;
    if (H.on) hst(why || 'En attente… Garde l\'appli ouverte et l\'écran allumé.');
  }
  function hostStop() {
    H.on = false; hostEnd(); const s = H.s; H.s = null; s?.close('fin'); H.chal.clear();
    q('#hask').hidden = true; q('#hbox').hidden = true; q('#hgo').hidden = false; q('#hsrc').disabled = false;
  }
  q('#hgo').onclick = hostStart; q('#hstop').onclick = hostStop;
  addEventListener('pagehide', () => { if (H.pc) H.pc.close(); });

  const ask = (name, sas) => new Promise(r => { // la décision se prend ici, sur cet appareil
    const b = q('#hask'); b.hidden = false; navigator.vibrate?.([60, 60, 60]);
    b.innerHTML = `<b>${esc(name)}</b> veut se connecter à cet appareil.<p class="muted small">Vérifie que l'autre appareil montre le même code :</p><div class="sas">${esc(sas)}</div><div class="row"><button class="btn" data-a="0">Refuser</button><button class="btn p" data-a="1">Accepter</button></div>`;
    const t = setTimeout(() => fin(false), 60000);
    const fin = v => { clearTimeout(t); b.hidden = true; b.onclick = null; r(v); };
    b.onclick = e => { const x = e.target.closest('[data-a]'); if (x) fin(x.dataset.a === '1'); };
  });
  async function media() {
    const v = q('#hsrc').value;
    if (v === 'screen') return navigator.mediaDevices.getDisplayMedia({ video: { frameRate: 30 }, audio: false });
    return navigator.mediaDevices.getUserMedia({ video: { facingMode: v === 'user' ? 'user' : 'environment', width: { ideal: 1280 }, height: { ideal: 720 }, frameRate: { ideal: 30 } }, audio: false });
  }

  async function onHost(src, d) {
    if (!d || typeof d !== 'object' || typeof src !== 'string' || src.length > 80 || !H.s) return;
    const reply = m => H.s?.send(src, m), now = Date.now();
    if (d.lz === 'hello') {
      if (d.v !== 2 || typeof d.pub !== 'string' || d.pub.length > 200) return reply({ lz: 'err', msg: 'Mets l\'appli à jour : ferme-la complètement puis rouvre-la.' });
      H.hellos = H.hellos.filter(t => now - t < 60000); if (H.hellos.length >= 20) return; H.hellos.push(now);
      for (const [k, v] of H.chal) if (now - v.t > 120000) H.chal.delete(k);
      if (H.chal.size > 20) return;
      const me = await LZ.ecdhNew(), nonce = LZ.b64(crypto.getRandomValues(new Uint8Array(16)));
      H.chal.set(src, { nonce, me, pub: d.pub, t: now });
      return reply({ lz: 'chal', v: 2, nonce, pub: me.pub });
    }
    if (d.lz === 'sync') return reply({ lz: 'err', msg: 'Cet appareil n\'est pas un PC : pas de mots de passe à synchroniser ici.' });
    if (d.lz !== 'offer') return;
    const c = H.chal.get(src); H.chal.delete(src);
    if (!c || now - c.t > 120000) return reply({ lz: 'err', msg: 'Demande expirée, réessaie.' });
    if (H.busy) return reply({ lz: 'err', msg: 'Cet appareil est déjà connecté à quelqu\'un.' });
    const ctx = c.nonce + '|' + c.pub + '|' + c.me.pub;
    let k, o = null;
    try { k = await LZ.ecdhKey(c.me, c.pub, 'lz2|' + ctx); o = JSON.parse(await LZ.open(k, d.box, 'lz2o|' + ctx)); } catch {}
    if (!o || typeof o.sdp !== 'string' || o.sdp.length > 100000 || !LZ.fp(o.sdp)) return reply({ lz: 'err', msg: 'Demande illisible.' });
    const name = String(o.name || 'Un appareil').replace(/[<>\u0000-\u001f]/g, '').slice(0, 40);
    H.busy = true; reply({ lz: 'wait' }); hst(`Demande de ${name}…`);
    const keep = setInterval(() => reply({ lz: 'wait' }), 30000); // l'autre appareil attend tant qu'on n'a pas répondu
    let yes = false; try { yes = await ask(name, await LZ.sas(k)); } finally { clearInterval(keep); }
    if (!yes || !H.on) { H.busy = false; hst('Demande refusée. En attente…'); return reply({ lz: 'err', msg: 'Refusé sur l\'autre appareil.' }); }
    try {
      hst('Ouverture de la caméra…');
      H.media = await media();
      const track = H.media.getVideoTracks()[0]; if (!track) throw new Error('Aucune image à partager.');
      try { track.contentHint = q('#hsrc').value === 'screen' ? 'detail' : 'motion'; } catch {}
      const pc = H.pc = new RTCPeerConnection({ iceServers: STUN }); H.src = src;
      pc.ondatachannel = e => { e.channel.onmessage = ev => { let m; try { m = JSON.parse(ev.data); } catch { return; } if (Array.isArray(m) && m[0] === 'bye') hostEnd(name + ' s\'est déconnecté. En attente…'); }; };
      pc.onconnectionstatechange = () => { const s = pc.connectionState; if (H.pc !== pc) return; if (s === 'connected') hst(`${name} est connecté et voit ${q('#hsrc').selectedOptions[0].text.toLowerCase()}.`); else if (s === 'failed' || s === 'closed') hostEnd('Connexion perdue. En attente…'); };
      track.onended = () => { if (H.pc === pc) hostEnd('Partage arrêté. En attente…'); };
      await pc.setRemoteDescription({ type: 'offer', sdp: o.sdp });
      const tv = pc.getTransceivers().find(t => t.receiver.track?.kind === 'video');
      if (!tv) throw new Error('Demande sans vidéo.');
      tv.direction = 'sendonly'; await tv.sender.replaceTrack(track);
      for (const t of pc.getTransceivers()) if (t !== tv) t.direction = 'inactive';
      await pc.setLocalDescription(await pc.createAnswer());
      await new Promise(r => { if (pc.iceGatheringState === 'complete') return r(); pc.addEventListener('icegatheringstatechange', () => pc.iceGatheringState === 'complete' && r()); setTimeout(r, 3000); });
      const set = track.getSettings ? track.getSettings() : {};
      const box = await LZ.seal(k, JSON.stringify({ sdp: pc.localDescription.sdp, screen: 'cam', pc: devName(), screens: [{ id: 'cam', name: q('#hsrc').selectedOptions[0].text, w: set.width || 1280, h: set.height || 720, primary: true }] }), 'lz2a|' + ctx + '|' + LZ.fp(o.sdp));
      reply({ lz: 'answer', box }); hst(`Connexion avec ${name}…`);
    } catch (e) {
      const why = e.name === 'NotAllowedError' ? 'Accès à la caméra refusé.' : e.message;
      hostEnd('Échec : ' + why); reply({ lz: 'err', msg: 'L\'autre appareil n\'a pas pu partager son image : ' + why });
    }
  }
  window.lzHost = { codeOf, state: () => ({ on: H.on, code: H.code, relay: !!H.s && !H.s.closed, busy: H.busy, pc: H.pc?.connectionState || null }) }; // pour le banc
})();
