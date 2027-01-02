// Lazuli mobile — pendant une connexion au PC : presse-papiers (dans les deux sens) et fichiers (dans les deux sens).
// Tout passe par la connexion chiffrée déjà ouverte (window.lzRpc). Le téléphone ne voit que les fichiers que le user a mis
// dans « À envoyer au téléphone » sur le PC ; ce qu'il envoie arrive dans Téléchargements\Lazuli sur le PC.
'use strict';
(() => {
  const E = t => String(t ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
  const T = t => { const d = document.createElement('div'); d.className = 'lztoast'; d.textContent = t; document.body.append(d); setTimeout(() => d.remove(), 2600); };
  const size = b => b < 1024 ? b + ' o' : b < 1048576 ? (b / 1024).toFixed(0) + ' Ko' : b < 1073741824 ? (b / 1048576).toFixed(1).replace('.', ',') + ' Mo' : (b / 1073741824).toFixed(2).replace('.', ',') + ' Go';
  const ago = t => { const s = (Date.now() - t) / 1000; return s < 60 ? 'à l\'instant' : s < 3600 ? `il y a ${Math.floor(s / 60)} min` : s < 86400 ? `il y a ${Math.floor(s / 3600)} h` : new Date(t).toLocaleDateString('fr-FR'); };
  const rpc = (...a) => window.lzRpc(...a);
  const ICO = { lien: '🔗', mail: '✉️', couleur: '🎨', texte: '📝', image: '🖼' };

  // ---------- Presse-papiers ----------
  let clipItems = [], clipN = 0, clipT = null;
  window.clipLoad = async typed => { // la recherche se fait sur le PC, dans TOUT l'historique
    const L = $('#clipl'), q = $('#clipq').value.trim(); if (!typed) L.innerHTML = '<p class="muted pwmsg">Chargement…</p>';
    let r; try { r = await rpc('clipHist', q); if (q !== $('#clipq').value.trim()) return; } catch (e) { L.innerHTML = `<p class="muted pwmsg">${E(e.message)}</p>`; return; }
    if (!r || r.error) { L.innerHTML = `<p class="muted pwmsg">${E(r?.error || 'Lazuli sur le PC n\'est pas à jour : redémarre-le.')}</p>`; return; }
    if (!r.on) { L.innerHTML = '<p class="muted pwmsg">L\'historique du presse-papiers est coupé sur le PC (Lazuli › Presse-papiers).</p>'; return; }
    clipItems = r.items || []; clipN = r.total || clipItems.length; clipDraw();
  };
  function clipDraw() {
    const q = $('#clipq').value.trim().toLowerCase();
    const l = clipItems.filter(x => !q || (x.t || '').toLowerCase().includes(q));
    $('#clipl').innerHTML = l.length ? l.map(x => `<div class="pwi clipi" data-id="${E(x.id)}"><div><b>${ICO[x.kind] || '📝'} ${x.t != null ? E(x.t.slice(0, 140)) : `Image ${x.w}×${x.h}`}</b>${x.pin ? '<span>📌</span>' : ''}</div><div class="muted">${ago(x.at)}</div>
      <div class="pwa">${x.t != null ? '<button data-do="copy">Copier ici</button>' : ''}<button data-do="pc">Remettre sur le PC</button></div></div>`)  .join('') + (clipN > clipItems.length ? `<p class="muted pwmsg">Les ${clipItems.length} plus récents sur ${clipN} : précise la recherche pour voir les autres.</p>` : '')
      : `<p class="muted pwmsg">${clipItems.length || q ? 'Rien ne correspond.' : 'Rien de copié sur le PC pour l\'instant.'}</p>`;
  }
  $('#clipq').addEventListener('input', () => { clipDraw(); clearTimeout(clipT); clipT = setTimeout(() => window.clipLoad(true), 300); });
  $('#clipsend').onclick = async () => { // presse-papiers du téléphone → PC
    let t = ''; try { t = await navigator.clipboard.readText(); } catch {}
    if (!t) t = prompt('Texte à envoyer au PC (colle-le ici) :') || '';
    if (!t) return;
    try { const r = await rpc('clipToPc', t); T(r?.error || r?.msg || 'Envoyé au PC.'); clipLoad(); } catch (e) { T(e.message); }
  };
  $('#clipl').addEventListener('click', async ev => {
    const b = ev.target.closest('button[data-do]'), it = ev.target.closest('.clipi'); if (!b || !it) return;
    b.disabled = true;
    try {
      if (b.dataset.do === 'pc') { const r = await rpc('clipPcCopy', it.dataset.id); T(r?.error || r?.msg || 'Fait.'); }
      else { const x = clipItems.find(y => y.id === it.dataset.id); let t = x?.t || ''; if (t.endsWith('…')) { const r = await rpc('clipHistText', x.id); if (r?.t) t = r.t; } await navigator.clipboard.writeText(t); T('Copié sur le téléphone.'); }
    } catch (e) { T(e.message || 'Échec.'); } finally { b.disabled = false; }
  });

  // ---------- Fichiers ----------
  let busy = false, halt = false; const APK = () => !!window.LzNative?.saveStart, MAXGET = () => (APK() ? 8192 : 700) * 1048576; // navigateur : au-delà, la mémoire du téléphone ne suit plus. Appli Android : écrit au fur et à mesure
  $('#xferp').addEventListener('click', () => { if (busy) { halt = true; T('Arrêt…'); } });
  window.xferLoad = async () => {
    const L = $('#xferl'); L.innerHTML = '<p class="muted pwmsg">Chargement…</p>';
    let l; try { l = await rpc('xferList'); } catch (e) { L.innerHTML = `<p class="muted pwmsg">${E(e.message)}</p>`; return; }
    if (!Array.isArray(l)) { L.innerHTML = `<p class="muted pwmsg">${E(l?.error || 'Lazuli sur le PC n\'est pas à jour : redémarre-le.')}</p>`; return; }
    L.innerHTML = l.length ? l.map(x => `<div class="pwi"><div><b>📄 ${E(x.name)}</b><span class="muted">${size(x.size)}</span></div><div class="pwa"><button data-get="${E(x.id)}" data-name="${E(x.name)}" data-size="${x.size}">Télécharger</button></div></div>`).join('')
      : '<p class="muted pwmsg">Le PC ne propose aucun fichier. Sur le PC : Lazuli › Connexions › « Envoyer au téléphone », glisse tes fichiers dedans.</p>';
  };
  const prog = (t, p) => { const d = $('#xferp'); d.hidden = !t; d.textContent = t ? `${t} ${Math.round(p * 100)} % — toucher ici pour annuler` : ''; };
  $('#xferl').addEventListener('click', async ev => {
    const b = ev.target.closest('button[data-get]'); if (!b) return; if (busy) return T('Un transfert est déjà en cours : attends la fin ou annule-le.');
    if (+b.dataset.size > MAXGET()) return T(APK() ? 'Trop gros pour ce téléphone (8 Go au plus).' : 'Trop gros pour ce téléphone (700 Mo au plus).');
    const apk = APK(), name = b.dataset.name; if (apk) { const r = LzNative.saveStart(name); if (r !== 'ok') return T(r === 'perm' ? 'Autorise l\'enregistrement, puis touche encore « Télécharger ».' : 'Android refuse d\'enregistrer ce fichier.'); }
    busy = true; halt = false; b.disabled = true; const parts = []; const sz = +b.dataset.size;
    try {
      let i = 0, n = 1;
      do {
        if (halt) throw new Error('Réception annulée.');
        const r = await rpc('xferGet', b.dataset.get, i); if (!r || r.error) throw new Error(r?.error || 'Échec.');
        n = r.n; if (apk) { if (!LzNative.saveChunk(r.b64)) throw new Error('Écriture impossible : il ne reste peut-être plus de place sur le téléphone.'); prog('Réception…', (i + 1) / n); continue; }
        const s = atob(r.b64), u = new Uint8Array(s.length); for (let k = 0; k < s.length; k++) u[k] = s.charCodeAt(k); parts.push(u);
        prog('Réception…', (i + 1) / n);
      } while (++i < n);
      if (apk) { if (!LzNative.saveEnd(true)) throw new Error('Le fichier n\'a pas pu être enregistré.'); return T('Enregistré dans Téléchargements : ' + name); }
      const blob = new Blob(parts), f = new File([blob], name);
      if (navigator.canShare?.({ files: [f] }) && sz > 0) { try { await navigator.share({ files: [f] }); prog(); busy = false; b.disabled = false; return; } catch {} }
      const a = document.createElement('a'); a.href = URL.createObjectURL(blob); a.download = name; document.body.append(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(a.href), 60000);
      T('Fichier reçu : ' + name);
    } catch (e) { if (apk) LzNative.saveEnd(false); T(e.message || 'Échec.'); } finally { prog(); busy = false; b.disabled = false; }
  });
  $('#xferpick').onclick = () => $('#xferin').click();
  $('#xferin').addEventListener('change', async () => {
    const files = [...$('#xferin').files]; $('#xferin').value = ''; if (!files.length) return; if (busy) return T('Un transfert est déjà en cours : attends la fin ou annule-le.');
    busy = true; halt = false; let ok = 0; const no = [];
    try {
      for (const f of files) {
        if (halt) break;
        const s = await rpc('xferStart', f.name, f.size); if (!s || s.error) { no.push(`${f.name} (${s?.error || 'refusé par le PC'})`); continue; } // les autres partent quand même
        const C = Math.min(s.chunk || 65536, 65536); // petits morceaux : la connexion du téléphone les accepte toujours
        try {
          for (let pos = 0; pos < f.size; pos += C) {
            if (halt) throw new Error('Envoi annulé.');
            const u = new Uint8Array(await f.slice(pos, pos + C).arrayBuffer()); let bin = ''; for (let k = 0; k < u.length; k += 8192) bin += String.fromCharCode.apply(null, u.subarray(k, k + 8192));
            const r = await rpc('xferPut', s.id, btoa(bin)); if (!r || r.error) throw new Error(r?.error || 'Échec.');
            prog(`Envoi de ${f.name}…`, Math.min(1, (pos + C) / f.size));
          }
          const e = await rpc('xferEnd', s.id); if (!e || e.error) throw new Error(e?.error || 'Échec.'); ok++;
        } catch (err) { rpc('xferEnd', s.id, true).catch(() => {}); throw err; }
      }
      if (halt) return T(`Envoi arrêté : ${ok} sur ${files.length} envoyé(s).`);
      if (no.length) return alert(`${ok} fichier(s) envoyé(s), ${no.length} refusé(s) :\n${no.join('\n')}`);
      T(ok > 1 ? `${ok} fichiers envoyés au PC (Téléchargements › Lazuli).` : 'Envoyé au PC (Téléchargements › Lazuli).');
    } catch (e) { T((e.message || 'Échec.') + (files.length > 1 ? ` ${ok} sur ${files.length} envoyé(s).` : '')); } finally { prog(); busy = false; }
  });
})();
