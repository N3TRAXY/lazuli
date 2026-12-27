// Lazuli mobile — gestionnaire de mots de passe du téléphone, utilisable sans être connecté au PC.
// - Le téléphone garde sa propre copie CHIFFRÉE du coffre (IndexedDB), au format de synchronisation décrit en tête de vault.js :
//   clé = scrypt(NFC(mot de passe principal), sel commun, N=65536 r=8 p=1, 32 octets) ; données = AES-256-GCM.
//   Le mot de passe principal n'est jamais enregistré ; la clé reste en mémoire tant que le coffre est ouvert (verrouillage auto).
// - Synchro avec le PC de confiance par le relais chiffré (feat/remote.js, « sync »), sans image ni contrôle du PC.
//   Mêmes règles de fusion que le PC (vault.js, mergeSync) : par id, le plus récent gagne, modifié des deux côtés = copie « conflit »,
//   suppressions (tombstones) gardées 180 jours, éléments « pcc-code » jamais synchronisés.
'use strict';
(() => {
  const enc = new TextEncoder(), dec = new TextDecoder(), subtle = () => crypto.subtle;
  const b64 = u => { const a = new Uint8Array(u); let s = ''; for (let i = 0; i < a.length; i += 0x8000) s += String.fromCharCode.apply(null, a.subarray(i, i + 0x8000)); return btoa(s); };
  const ub64 = s => Uint8Array.from(atob(String(s)), c => c.charCodeAt(0));
  const E = s => String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
  const TOMB = 180 * 864e5, AUTOLOCK = 5 * 60e3, PART = 12000;
  const isP = e => e && e.app === 'pcc-code';

  // ---------- Stockage local (IndexedDB, repli localStorage) ----------
  let dbp = null;
  const db = () => dbp ||= new Promise((ok, ko) => { try { const r = indexedDB.open('lazuli', 1); r.onupgradeneeded = () => r.result.createObjectStore('kv'); r.onsuccess = () => ok(r.result); r.onerror = () => ko(r.error); } catch (e) { ko(e); } });
  async function kget(k) { try { const d = await db(); return await new Promise((ok, ko) => { const r = d.transaction('kv').objectStore('kv').get(k); r.onsuccess = () => ok(r.result ?? null); r.onerror = () => ko(r.error); }); } catch { try { return JSON.parse(localStorage.getItem('lz-' + k)); } catch { return null; } } }
  async function kset(k, v) { try { const d = await db(); await new Promise((ok, ko) => { const t = d.transaction('kv', 'readwrite'); v == null ? t.objectStore('kv').delete(k) : t.objectStore('kv').put(v, k); t.oncomplete = ok; t.onerror = () => ko(t.error); }); } catch { try { v == null ? localStorage.removeItem('lz-' + k) : localStorage.setItem('lz-' + k, JSON.stringify(v)); } catch {} } }

  // ---------- Chiffrement (même enveloppe que le PC) ----------
  const derive = async (pw, saltB64, kdf) => new Uint8Array(await self.lzScrypt(enc.encode(String(pw).normalize('NFC')), ub64(saltB64), { N: kdf?.N || 65536, r: kdf?.r || 8, p: kdf?.p || 1, dkLen: 32 }));
  const aesKey = (raw, use) => subtle().importKey('raw', raw, 'AES-GCM', false, [use]);
  async function decBlob(f, raw) { // f = { salt, iv, tag, ct } ; erreur si la clé est fausse
    const ct = ub64(f.ct), tag = ub64(f.tag), all = new Uint8Array(ct.length + tag.length); all.set(ct); all.set(tag, ct.length);
    return JSON.parse(dec.decode(await subtle().decrypt({ name: 'AES-GCM', iv: ub64(f.iv) }, await aesKey(raw, 'decrypt'), all)));
  }
  async function encBlob(d, raw, saltB64, kdf) {
    const iv = crypto.getRandomValues(new Uint8Array(12));
    const plain = JSON.stringify({ ver: 2, kind: 'pcc-vault-sync', updated: Date.now(), device: 'Téléphone', entries: d.entries.filter(e => !isP(e)), tombstones: d.tombstones });
    const all = new Uint8Array(await subtle().encrypt({ name: 'AES-GCM', iv }, await aesKey(raw, 'encrypt'), enc.encode(plain)));
    return JSON.stringify({ v: 2, kind: 'pcc-vault-sync', kdf: kdf || { N: 65536, r: 8, p: 1 }, salt: saltB64, iv: b64(iv), tag: b64(all.slice(-16)), ct: b64(all.slice(0, -16)) });
  }
  const clean = d => ({ entries: (Array.isArray(d?.entries) ? d.entries : []).filter(e => e && e.id && !isP(e)).map(({ breach, breachAt, ...e }) => e), tombstones: (Array.isArray(d?.tombstones) ? d.tombstones : []).filter(t => t && t.id) });

  // ---------- Fusion (copie fidèle de mergeSync de vault.js) ----------
  const stable = o => JSON.stringify(o, (k, v) => (k === 'breach' || k === 'breachAt') ? undefined : (v && typeof v === 'object' && !Array.isArray(v)) ? Object.fromEntries(Object.keys(v).sort().map(x => [x, v[x]])) : v);
  const byId = (a, b) => a.id < b.id ? -1 : a.id > b.id ? 1 : 0;
  const canon = (entries, tombs) => stable({ e: [...entries].sort(byId), t: [...tombs].map(t => ({ id: t.id, deleted: t.deleted })).sort(byId) });
  const sha1 = async s => Array.from(new Uint8Array(await subtle().digest('SHA-1', enc.encode(s))), b => b.toString(16).padStart(2, '0')).join('');
  const dmy = t => { const d = new Date(t); return String(d.getUTCDate()).padStart(2, '0') + '/' + String(d.getUTCMonth() + 1).padStart(2, '0') + '/' + d.getUTCFullYear(); };
  async function merge(local, remote, base) {
    const now = Date.now();
    const L = new Map(local.entries.map(e => [e.id, e])), R = new Map(remote.entries.map(e => [e.id, e]));
    const TL = new Map(local.tombstones.map(t => [t.id, t])), TR = new Map(remote.tombstones.map(t => [t.id, t]));
    const out = new Map(), tombs = new Map(), extra = [], st = { added: 0, updated: 0, removed: 0, conflicts: 0 };
    for (const id of new Set([...L.keys(), ...R.keys(), ...TL.keys(), ...TR.keys()])) {
      const l = L.get(id), r = R.get(id), tl = TL.get(id), tr = TR.get(id), t = tl && tr ? (tl.deleted >= tr.deleted ? tl : tr) : (tl || tr);
      let w = l || r;
      if (l && r && stable(l) !== stable(r)) {
        const b = base[id] || 0, newerL = l.updated > r.updated || (l.updated === r.updated && stable(l) >= stable(r)); w = newerL ? l : r;
        if (b && l.updated > b && r.updated > b) {
          const lo = newerL ? r : l, h = await sha1(id + '|' + stable(lo)), cid = [h.slice(0, 8), h.slice(8, 12), '4' + h.slice(13, 16), '8' + h.slice(17, 20), h.slice(20, 32)].join('-');
          extra.push({ ...lo, id: cid, site: String(lo.site || '').slice(0, 200) + ' (conflit du ' + dmy(lo.updated) + ')', fav: false, conflictOf: id }); st.conflicts++;
        }
      }
      if (t && (!w || w.updated <= t.deleted)) { if (now - t.deleted < TOMB) tombs.set(id, t); if (l) st.removed++; continue; }
      if (!w) continue;
      if (w === r && l) { out.set(id, r); st.updated++; } else { out.set(id, w); if (!l) st.added++; }
    }
    for (const c of extra) if (!out.has(c.id)) out.set(c.id, c);
    const keep = [], seen = new Set();
    for (const e of local.entries) if (out.has(e.id)) { keep.push(out.get(e.id)); seen.add(e.id); }
    for (const [id, e] of out) if (!seen.has(id)) keep.push(e);
    const tl2 = [...tombs.values()].map(t => ({ id: t.id, deleted: t.deleted, site: t.site || '' }));
    return { entries: keep, tombstones: tl2, base: Object.fromEntries(keep.map(e => [e.id, e.updated || 0])), localChanged: canon(keep, tl2) !== canon(local.entries, local.tombstones), stats: st };
  }

  // ---------- État ----------
  // st (enregistré) = { blob, pc, pcName, base, last, inbox, note } ; K = clé en mémoire ; D = coffre ouvert { entries, tombstones }
  let st = null, K = null, D = null, lockT = null, view = { mode: 'list', id: null, q: '' }, syncing = null, syncT = null;
  const load = async () => (st ||= (await kget('pv')) || {});
  const keep = () => kset('pv', st);
  const blobF = () => { try { return st.blob ? JSON.parse(st.blob) : null; } catch { return null; } };
  async function persist() { const f = blobF(); st.blob = await encBlob(D, K, f.salt, f.kdf); await keep(); }
  let used = 0; // dernière utilisation : le téléphone gèle les minuteurs en arrière-plan, on revérifie au retour
  function touch() { clearTimeout(lockT); used = Date.now(); if (K) lockT = setTimeout(lock, AUTOLOCK); }
  function lock() { K = null; D = null; clearTimeout(lockT); view = { mode: 'list', id: null, q: '' }; if (!$('#pv').hidden) draw(); }
  document.addEventListener('visibilitychange', () => { if (document.hidden && K) { clearTimeout(lockT); used = Date.now(); lockT = setTimeout(lock, 60e3); } else if (K && Date.now() - used > 60e3) lock(); else touch(); });

  async function unlock(pw) {
    const f = blobF(); if (!f) throw new Error('Pas de coffre sur ce téléphone.');
    let k; try { k = await derive(pw, f.salt, f.kdf); D = clean(await decBlob(f, k)); } catch { D = null; if (!await unlockNew(pw)) throw new Error('Mot de passe principal incorrect.'); sched(300); return; }
    K = k; touch();
    if (st.inbox) { const ib = st.inbox; st.inbox = null; try { await takeRemote(JSON.parse(ib), null); } catch {} await keep(); }
    sched(300);
  }
  // Le mot de passe principal a changé sur le PC : le coffre reçu (inbox) s'ouvre avec le nouveau.
  // Verrouillé : il remplace celui du téléphone, sauf si des changements d'ici ne sont pas encore partis. Ouvert (ancien mot de passe) : on fusionne.
  async function unlockNew(pw) {
    let f; try { f = JSON.parse(st.inbox || 'null'); } catch {} if (!f?.salt || f.salt === blobF()?.salt) return false;
    let k, d; try { k = await derive(pw, f.salt, f.kdf); d = clean(await decBlob(f, k)); } catch { return false; }
    if (!D && st.dirty) throw new Error('Ce téléphone a des changements pas encore envoyés au PC : ouvre d\'abord avec l\'ancien mot de passe, le nouveau sera demandé ensuite.');
    if (D) { const m = await merge(D, d, st.base || {}); D = { entries: m.entries, tombstones: m.tombstones }; st.base = m.base; }
    else { D = d; st.base = Object.fromEntries(d.entries.map(e => [e.id, e.updated || 0])); }
    K = k; st.blob = await encBlob(D, K, f.salt, f.kdf); st.inbox = null; st.note = ''; await keep(); touch(); return true;
  }
  // fusion d'un coffre venu du PC (format synchro ou vault.pcc : on ne lit que entries et tombstones)
  async function takeRemote(f, pw) {
    if (f.salt !== blobF()?.salt) { // le mot de passe principal a changé sur le PC
      if (!pw) { st.inbox = JSON.stringify(f); st.note = 'Le mot de passe principal a changé sur le PC : tape le nouveau.'; return; }
      const k = await derive(pw, f.salt, f.kdf), remote = clean(await decBlob(f, k));
      const m = await merge(D || { entries: [], tombstones: [] }, remote, st.base || {});
      K = k; D = { entries: m.entries, tombstones: m.tombstones }; st.base = m.base;
      st.blob = await encBlob(D, K, f.salt, f.kdf); return m;
    }
    const remote = clean(await decBlob(f, K)), m = await merge(D, remote, st.base || {});
    D = { entries: m.entries, tombstones: m.tombstones }; st.base = m.base; await persist(); return m;
  }

  // ---------- Synchro avec le PC (relais chiffré, sans image) ----------
  const trusted = () => { const l = pcs().filter(p => p.trust); return l.find(p => p.code === st?.pc) || l[0] || null; };
  async function talk(rec, blob) { // → réponse du PC { proof, pc, blob?, locked?, salt?, error? }
    const dst = 'lazuli2-' + rec.code, s = new LZ.Sig('lzp' + LZ.hex(10)), box = []; let nudge = null;
    s.onmsg = (src, d) => { if (src === dst && d && typeof d === 'object') { box.push(d); nudge?.(); } };
    s.onexpire = src => { if (src === dst) { box.push({ lz: 'gone' }); nudge?.(); } };
    const get = ms => new Promise((ok, ko) => { const t = setTimeout(() => { nudge = null; ko(new Error('Le PC ne répond pas.')); }, ms); nudge = () => { if (box.length) { clearTimeout(t); nudge = null; ok(box.shift()); } }; nudge(); });
    try {
      await s.open();
      const me = await LZ.ecdhNew(); s.send(dst, { lz: 'hello', v: 2, pub: me.pub });
      let m = await get(12000);
      if (m.lz === 'gone') throw new Error('Le PC ne répond pas. Sur le PC : Lazuli doit être ouvert, et dans Connexions, « Autoriser les connexions à ce PC » doit être activé.');
      if (m.lz === 'err') throw new Error(m.msg || 'Refusé par le PC.');
      if (m.lz !== 'chal') throw new Error('Réponse inattendue du PC.');
      const ctx = m.nonce + '|' + me.pub + '|' + m.pub, k = await LZ.ecdhKey(me, m.pub, 'lz2|' + ctx);
      const body = JSON.stringify({ dev: devId(), name: devName(), trust: await LZ.hmac(rec.trust, 'lzt|' + ctx), blob }), n = Math.max(1, Math.ceil(body.length / PART));
      for (let i = 0; i < n; i++) { s.send(dst, { lz: 'sync', i, n, box: await LZ.seal(k, body.slice(i * PART, (i + 1) * PART), 'lz2s|' + ctx + '|' + i + '|' + n) }); if (i % 8 === 7) await new Promise(z => setTimeout(z, 60)); }
      const parts = []; let total = 0;
      for (;;) {
        m = await get(45000);
        if (m.lz === 'err') throw new Error(m.msg || 'Refusé par le PC.');
        if (m.lz === 'gone') throw new Error('Le PC s\'est déconnecté du relais.');
        if (m.lz !== 'syncr' || !Number.isInteger(m.i) || !Number.isInteger(m.n) || m.n < 1 || m.n > 3000) continue;
        if (parts[m.i] === undefined) { parts[m.i] = await LZ.open(k, m.box, 'lz2r|' + ctx + '|' + m.i + '|' + m.n); total++; }
        if (total >= m.n) break;
      }
      const r = JSON.parse(parts.join(''));
      if (!LZ.eq(await LZ.hmac(rec.trust, 'lztpc|' + ctx), r.proof)) throw new Error('Le PC n\'a pas pu prouver son identité.');
      return r;
    } finally { s.close('fin'); }
  }
  function sched(ms = 2000) { clearTimeout(syncT); syncT = setTimeout(() => sync().catch(() => {}), ms); }
  async function sync(first) { // first = { pw } pour récupérer le coffre du PC la première fois
    while (syncing) await syncing.catch(() => {}); // une synchro à la fois ; celle-ci repart après, avec les derniers changements
    syncing = (async () => {
      await load(); const rec = trusted(); if (!rec) throw new Error('Aucun PC de confiance.');
      st.state = 'sync'; soft(); const e0 = edits;
      try {
        const r = await talk(rec, first ? null : st.blob || null);
        if (r.error) throw new Error(r.error);
        const f = JSON.parse(r.blob || 'null'); if (!f || !f.salt || !f.ct) throw new Error('Réponse du PC illisible.');
        st.pc = rec.code; st.pcName = r.pc || rec.name || 'PC';
        if (first) { // installation : on ouvre le coffre du PC avec le mot de passe principal, puis on le garde chiffré ici
          let k, d; try { k = await derive(first.pw, f.salt, f.kdf); d = clean(await decBlob(f, k)); } catch { throw new Error('Mot de passe principal incorrect.'); }
          K = k; D = d; st.base = Object.fromEntries(D.entries.map(e => [e.id, e.updated || 0])); st.blob = await encBlob(D, K, f.salt, f.kdf); touch();
        } else if (K) await takeRemote(f, null);
        else st.inbox = r.blob; // coffre du téléphone verrouillé : fusion à l'ouverture
        st.last = Date.now(); st.err = ''; st.pcLocked = !!r.locked; if (!st.inbox) { st.note = ''; if (K && edits === e0) st.dirty = false; }
      } catch (e) { st.err = e.message; throw e; }
      finally { st.state = ''; await keep(); soft(); }
    })();
    const me = syncing; try { return await me; } finally { if (syncing === me) syncing = null; }
  }
  let edits = 0; // changements faits pendant une synchro : elle ne les a pas envoyés
  const changed = async () => { edits++; st.dirty = true; await persist(); touch(); sched(1500); };

  // ---------- Codes 2FA (TOTP) ----------
  function parseTotp(s) {
    s = String(s || '').trim(); if (!s) return null; let secret = s, digits = 6, period = 30, algo = 'SHA-1';
    if (/^otpauth:\/\//i.test(s)) { let u; try { u = new URL(s); } catch { return null; } secret = u.searchParams.get('secret') || ''; digits = +u.searchParams.get('digits') || 6; period = +u.searchParams.get('period') || 30; const a = String(u.searchParams.get('algorithm') || 'SHA1').toUpperCase().replace('-', ''); algo = a === 'SHA256' ? 'SHA-256' : a === 'SHA512' ? 'SHA-512' : 'SHA-1'; }
    secret = secret.replace(/[\s-]/g, '').toUpperCase().replace(/=+$/, ''); if (!/^[A-Z2-7]{8,}$/.test(secret)) return null;
    return { secret, digits, period, algo };
  }
  const b32 = s => { const A = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ234567', out = []; let bits = 0, v = 0; for (const c of s) { v = (v << 5) | A.indexOf(c); bits += 5; if (bits >= 8) { out.push((v >>> (bits - 8)) & 255); bits -= 8; } } return new Uint8Array(out); };
  async function totp(spec) {
    const now = Date.now(), step = Math.floor(now / 1000 / spec.period), b = new Uint8Array(8), dv = new DataView(b.buffer);
    dv.setUint32(0, Math.floor(step / 2 ** 32)); dv.setUint32(4, step % 2 ** 32);
    const key = await subtle().importKey('raw', b32(spec.secret), { name: 'HMAC', hash: spec.algo }, false, ['sign']), h = new Uint8Array(await subtle().sign('HMAC', key, b)), o = h[h.length - 1] & 15;
    const n = ((h[o] & 127) << 24 | h[o + 1] << 16 | h[o + 2] << 8 | h[o + 3]) % 10 ** spec.digits;
    return { code: String(n).padStart(spec.digits, '0'), left: spec.period - Math.floor(now / 1000) % spec.period };
  }

  // ---------- Générateur ----------
  function gen(len = 20) {
    const sets = ['ABCDEFGHJKLMNPQRSTUVWXYZ', 'abcdefghijkmnpqrstuvwxyz', '23456789', '!@#$%&*-_=+?'], all = sets.join('');
    const r = n => { const a = new Uint32Array(1), lim = 2 ** 32 - (2 ** 32 % n); do crypto.getRandomValues(a); while (a[0] >= lim); return a[0] % n; };
    const out = sets.map(s => s[r(s.length)]); while (out.length < len) out.push(all[r(all.length)]);
    for (let i = out.length - 1; i > 0; i--) { const j = r(i + 1); [out[i], out[j]] = [out[j], out[i]]; }
    return out.join('');
  }

  // ---------- Interface ----------
  const ICO = { login: '🌐', card: '💳', note: '📝', identity: '🪪', wifi: '📶', passkey: '🔐' };
  const TNAME = { login: 'Identifiant', card: 'Carte', note: 'Note', identity: 'Identité', wifi: 'Wi-Fi', passkey: 'Clé d\'accès' };
  const toast = t => { const d = document.createElement('div'); d.className = 'lztoast'; d.textContent = t; document.body.append(d); setTimeout(() => d.remove(), 2400); };
  const ago = t => { if (!t) return 'jamais'; const m = Math.round((Date.now() - t) / 60000); return m < 1 ? 'à l\'instant' : m < 60 ? `il y a ${m} min` : m < 1440 ? `il y a ${Math.round(m / 60)} h` : `il y a ${Math.round(m / 1440)} j`; };
  // Copie : un secret est effacé du presse-papiers après 30 s. Le navigateur ne laisse toucher au presse-papiers que si la page
  // est au premier plan : si l'appli est en arrière-plan à ce moment-là, l'effacement se fait dès qu'on y revient (dans les 10 min).
  let clipV = null, clipAt = 0, clipT = null;
  async function clipClear() {
    if (clipV == null || !document.hasFocus()) return;
    const v = clipV, fresh = Date.now() - clipAt < 10 * 60e3; clipV = null; clearTimeout(clipT);
    if (!fresh) return;
    let cur = null; try { cur = await navigator.clipboard.readText(); } catch { cur = v; } // lecture refusée : on efface quand même (prévenu au moment de la copie)
    if (cur === v) try { await navigator.clipboard.writeText(''); } catch { clipV = v; }
  }
  async function copy(v, secret) {
    try { await navigator.clipboard.writeText(v); } catch { return toast('Copie impossible.'); }
    try { navigator.vibrate?.(15); } catch {}
    toast(secret ? 'Copié (effacé dans 30 s).' : 'Copié.');
    clearTimeout(clipT); clipV = secret ? v : null;
    if (secret) { clipAt = Date.now(); clipT = setTimeout(clipClear, 30000); }
  }
  // ---------- Remplissage automatique Android (appli native, dossier android/) ----------
  // Une page web ne peut pas être un service de remplissage Android : l'appli native « Lazuli Remplissage » s'en charge.
  // Elle reçoit ici, une seule fois, de quoi se synchroniser seule avec le PC : le coffre (déjà chiffré) et le jeton de l'appareil de
  // confiance. Le tout est re-chiffré avec la clé du coffre (AES-256-GCM, données associées « lazuli-android-v1 ») : sans le mot de
  // passe principal, le fichier est illisible, même s'il traîne dans les téléchargements.
  async function androidPack() {
    const rec = trusted(), f = blobF();
    if (!K || !f || !rec?.trust) throw new Error('Ouvre le coffre et relie ce téléphone à ton PC (appareil de confiance) d\'abord.');
    const plain = JSON.stringify({ v: 1, kind: 'lazuli-android', made: Date.now(), dev: devId(), name: devName(), pc: { code: rec.code, name: st.pcName || rec.name || 'PC', trust: rec.trust }, blob: st.blob });
    const iv = crypto.getRandomValues(new Uint8Array(12));
    const all = new Uint8Array(await subtle().encrypt({ name: 'AES-GCM', iv, additionalData: enc.encode('lazuli-android-v1') }, await aesKey(K, 'encrypt'), enc.encode(plain)));
    return JSON.stringify({ v: 1, kind: 'lazuli-android', kdf: f.kdf || { N: 65536, r: 8, p: 1 }, salt: f.salt, iv: b64(iv), tag: b64(all.slice(-16)), ct: b64(all.slice(0, -16)) });
  }
  async function androidSend() {
    if (window.LzNative?.importPack) { LzNative.importPack(await androidPack()); return; } // appli Android Lazuli : copié directement, le téléphone demande le mot de passe principal
    if (!confirm('Envoyer le coffre à l\'appli Android « Lazuli Remplissage » ?\n\nLe fichier est chiffré par ton mot de passe principal. Dans le menu de partage, choisis « Lazuli Remplissage » (ou enregistre le fichier, puis ouvre-le depuis l\'appli).')) return;
    const file = new File([await androidPack()], 'lazuli-android.txt', { type: 'text/plain' });
    try { if (navigator.canShare?.({ files: [file] })) { await navigator.share({ files: [file], title: 'Lazuli Remplissage' }); return; } }
    catch (e) { if (e?.name === 'AbortError') return; }
    const a = document.createElement('a'); a.href = URL.createObjectURL(file); a.download = file.name; document.body.append(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 60e3); toast('Fichier enregistré : ouvre-le depuis l\'appli Lazuli Remplissage.');
  }
  { const s = document.createElement('style'); s.textContent = '.pvrw{display:flex;align-items:stretch;gap:4px}.pvrw .pvi{flex:1;min-width:0}.pvqk{flex:none;min-width:44px;border:0;border-radius:10px;background:rgba(127,127,127,.12);font-size:18px;cursor:pointer}.pvqk:active{transform:scale(.94)}.pvand{text-align:center;margin:14px 0}'; document.head.append(s); }
  window.addEventListener('focus', () => { if (clipV != null && Date.now() - clipAt >= 30000) clipClear(); });
  document.addEventListener('visibilitychange', () => { if (!document.hidden && clipV != null && Date.now() - clipAt >= 30000) setTimeout(clipClear, 300); });
  const root = document.createElement('main'); root.id = 'pv'; root.className = 'page pv'; root.hidden = true; document.body.append(root);
  let totpT = null;
  function statusLine() {
    if (!st) return '';
    if (st.state === 'sync') return '🔄 Synchronisation avec le PC…';
    const pc = E(st.pcName || 'le PC');
    if (st.err) return `⚠️ ${E(st.err)}${st.last ? ` · dernière synchro ${ago(st.last)}` : ''}`;
    if (st.note) return '⚠️ ' + E(st.note);
    if (st.last) return `✅ Synchronisé avec ${pc} ${ago(st.last)}${st.pcLocked ? ' (coffre verrouillé sur le PC : tes changements y seront ajoutés à son ouverture)' : ''}`;
    return '';
  }
  // synchro en fond : une fiche en cours de saisie n'est jamais redessinée
  function soft() { const p = $('#pv .pvst'), a = document.activeElement; if (K && p && (view.mode === 'edit' || (a?.tagName === 'INPUT' && a.closest('#pv')))) { p.innerHTML = statusLine(); if ($('#pvl')) drawList(); return; } draw(); }
  function draw() {
    drawHome(); if (root.hidden) return; clearInterval(totpT); totpT = null;
    const f = blobF(), head = (title, back) => `<header class="pvh">${back ? '<button class="pvb" data-a="back" aria-label="Retour">‹</button>' : '<button class="pvb" data-a="close" aria-label="Fermer">‹</button>'}<b>${title}</b><span>${f && trusted() ? '<button class="pvb" data-a="sync" aria-label="Synchroniser">🔄</button>' : ''}${K ? '<button class="pvb" data-a="lock" aria-label="Verrouiller">🔒</button>' : ''}</span></header><p class="pvst muted small">${statusLine()}</p>`;
    if (!f) { // pas encore de coffre sur le téléphone
      const rec = trusted();
      root.innerHTML = head('Mots de passe') + (rec
        ? `<section class="card"><h2>Récupérer le coffre de ${E(rec.name || 'ton PC')}</h2><p class="muted small">Le coffre de Lazuli sur ton PC est copié sur ce téléphone, chiffré. Ensuite il marche même sans le PC, et les deux restent synchronisés.<br>Lazuli doit être ouvert sur le PC, avec « Autoriser les connexions à ce PC » activé (onglet Connexions).</p>
           <form id="pvset"><input type="password" id="pvpw" placeholder="Mot de passe principal du coffre" autocomplete="current-password" style="max-width:100%;width:100%;box-sizing:border-box"><button class="btn p big" id="pvgo">Récupérer le coffre</button></form></section>`
        : `<section class="card"><h2>Relie d'abord ce téléphone à ton PC</h2><p class="muted small">1. Connecte-toi une fois à ton PC avec son code (écran d'accueil).<br>2. Sur le PC, accepte la demande et choisis <b>« Toujours accepter cet appareil »</b>.<br>3. Reviens ici : le coffre du PC pourra être copié sur ce téléphone.</p></section>`);
      return;
    }
    if (!K) {
      root.innerHTML = head('Mots de passe') + `<section class="card"><h2>🔒 Coffre verrouillé</h2><form id="pvun"><input type="password" id="pvpw" placeholder="Mot de passe principal" autocomplete="current-password" style="max-width:100%;width:100%;box-sizing:border-box"><button class="btn p big" id="pvgo">Ouvrir</button></form></section>`;
      setTimeout(() => $('#pvpw')?.focus(), 50); return;
    }
    const e = view.id && D.entries.find(x => x.id === view.id);
    if (view.mode === 'edit') return drawEdit(e, head);
    if (view.mode === 'item' && e) return drawItem(e, head);
    const nk = (() => { try { const x = JSON.parse(st.inbox || 'null'); return !!x?.salt && x.salt !== f.salt; } catch { return false; } })();
    root.innerHTML = head('Mots de passe') + (nk ? `<section class="card"><h2>Nouveau mot de passe principal</h2><p class="muted small">Il a changé sur le PC. Tape le nouveau pour reprendre la synchronisation.</p><form id="pvnew"><input type="password" id="pvpw" placeholder="Nouveau mot de passe principal" autocomplete="current-password" style="max-width:100%;width:100%;box-sizing:border-box"><button class="btn p big" id="pvgo">Valider</button></form></section>` : '') + `<div class="pvbar"><input type="search" id="pvq" placeholder="Rechercher…" value="${E(view.q)}" autocomplete="off" autocapitalize="off" spellcheck="false"><button class="btn p" data-a="new">＋</button></div><div id="pvl"></div>`
      + (/Android/i.test(navigator.userAgent) && trusted() ? '<p class="pvand"><button class="btn" data-a="android">📲 Remplissage automatique Android…</button></p>' : '');
    drawList();
  }
  function drawList() {
    const q = view.q.trim().toLowerCase();
    const l = D.entries.filter(e => !q || [e.site, e.user, e.url].join(' ').toLowerCase().includes(q))
      .sort((a, b) => (!!b.fav - !!a.fav) || String(a.site || '').localeCompare(String(b.site || ''), 'fr'));
    // copie rapide en un toucher : 👤 identifiant, 🔑 mot de passe (effacé du presse-papiers après 30 s)
    const quick = e => `${e.user ? `<button class="pvqk" data-a="qcopy" data-id="${E(e.id)}" data-f="user" aria-label="Copier l'identifiant">👤</button>` : ''}${e.pass ? `<button class="pvqk" data-a="qcopy" data-id="${E(e.id)}" data-f="pass" aria-label="Copier le mot de passe">🔑</button>` : ''}`;
    $('#pvl').innerHTML = l.length ? l.slice(0, 300).map(e => `<div class="pvrw"><button class="pvi" data-id="${E(e.id)}"><span class="pvic">${ICO[e.type] || '🔑'}</span><span><b>${E(e.site || '(sans nom)')}${e.fav ? ' ★' : ''}</b><small class="muted">${E(e.user || (e.type === 'card' && e.card?.number ? '•••• ' + String(e.card.number).replace(/\D/g, '').slice(-4) : TNAME[e.type] || ''))}</small></span></button>${quick(e)}</div>`).join('')
      : `<p class="muted pvmsg">${D.entries.length ? 'Rien ne correspond.' : 'Le coffre est vide. Touche ＋ pour ajouter un mot de passe.'}</p>`;
  }
  function row(label, value, f, secret) {
    if (value == null || value === '') return '';
    return `<div class="pvr"><small class="muted">${label}</small><div><span class="pvv${secret ? ' sec' : ''}" data-v="${E(value)}">${secret ? '••••••••••' : E(value)}</span>${secret ? `<button class="pvb" data-a="eye">👁</button>` : ''}<button class="pvb" data-a="copy" data-f="${f}" data-s="${secret ? 1 : ''}">Copier</button></div></div>`;
  }
  async function drawItem(e, head) {
    const c = e.card || {}, w = e.ident || {};
    root.innerHTML = head(`${ICO[e.type] || '🔑'} ${E(e.site || '(sans nom)')}`, true) + `<section class="card pvd">
      ${row('Identifiant', e.user, 'user')}${row('Mot de passe', e.pass, 'pass', true)}${e.totp ? '<div class="pvr"><small class="muted">Code 2FA</small><div><span class="pvv pvtotp">…</span><button class="pvb" data-a="copy" data-f="totp">Copier</button></div></div>' : ''}
      ${row('Site', e.url, 'url')}${(e.urls || []).map(u => row('Autre adresse', u, 'url')).join('')}
      ${e.type === 'card' ? row('Titulaire', c.holder, 'c') + row('Numéro', c.number, 'c', true) + row('Expiration', c.exp, 'c') + row('Code de sécurité', c.cvc, 'c', true) + row('Code PIN', c.pin, 'c', true) : ''}
      ${e.type === 'identity' ? Object.entries(w).map(([k, v]) => row(k, v, 'i')).join('') : ''}
      ${(e.fields || []).map(x => row(E(x.k || 'Champ'), x.v, 'x', x.secret)).join('')}
      ${e.note ? `<div class="pvr"><small class="muted">Note</small><div class="pvnote">${E(e.note)}</div></div>` : ''}
      <p class="muted small">${TNAME[e.type] || ''}${e.updated ? ' · modifié ' + ago(e.updated) : ''}</p></section>
      <div class="pvacts"><button class="btn" data-a="fav">${e.fav ? '★ Favori' : '☆ Favori'}</button>${['login', 'note', 'wifi', 'card'].includes(e.type) ? '<button class="btn" data-a="edit">Modifier</button>' : ''}<button class="btn pvdel" data-a="del">Supprimer</button></div>`;
    if (e.totp) { const spec = parseTotp(e.totp); const tick = async () => { const el = $('.pvtotp'); if (!el) return clearInterval(totpT); if (!spec) { el.textContent = 'clé illisible'; return; } const t = await totp(spec); el.textContent = t.code.replace(/(\d{3})(?=\d)/, '$1 ') + `  (${t.left} s)`; el.dataset.v = t.code; }; tick(); totpT = setInterval(tick, 1000); }
  }
  function drawEdit(e, head) {
    const t = e?.type || 'login', c = e?.card || {};
    const inp = (id, label, v, type = 'text', extra = '') => `<label class="pvf"><small class="muted">${label}</small><input id="${id}" type="${type}" value="${E(v || '')}" autocomplete="off" autocapitalize="off" spellcheck="false" ${extra}></label>`;
    root.innerHTML = head(e ? 'Modifier' : 'Nouveau', true) + `<form id="pvedit" class="card" novalidate>
      ${e ? '' : `<label class="pvf"><small class="muted">Type</small><select id="pvt">${['login', 'note', 'wifi', 'card'].map(x => `<option value="${x}">${TNAME[x]}</option>`).join('')}</select></label>`}
      ${inp('pvsite', t === 'wifi' ? 'Nom du réseau' : 'Nom', e?.site)}
      <div class="pvk" data-k="login">${inp('pvurl', 'Adresse du site', e?.url, 'text', 'inputmode="url"')}${inp('pvuser', 'Identifiant / e-mail', e?.user)}</div>
      <div class="pvk" data-k="login wifi"><label class="pvf"><small class="muted">Mot de passe</small><span class="pvpw"><input id="pvpass" type="text" value="${E(e?.pass || '')}" autocomplete="off" autocapitalize="off" spellcheck="false"><button type="button" class="pvb" data-a="gen">🎲</button></span></label></div>
      <div class="pvk" data-k="login">${inp('pvtotp', 'Clé 2FA (facultatif)', e?.totp)}</div>
      <div class="pvk" data-k="card">${inp('pvch', 'Titulaire', c.holder)}${inp('pvcn', 'Numéro', c.number, 'text', 'inputmode="numeric"')}${inp('pvcm', 'Expiration (MM/AA)', c.exp, 'text', 'inputmode="numeric"')}${inp('pvcc', 'Code de sécurité', c.cvc, 'text', 'inputmode="numeric"')}${inp('pvcp', 'Code PIN', c.pin, 'text', 'inputmode="numeric"')}</div>
      <label class="pvf"><small class="muted">Note</small><textarea id="pvnote" rows="3">${E(e?.note || '')}</textarea></label>
      <button class="btn p big">Enregistrer</button></form>`;
    const kind = () => e?.type || $('#pvt').value; const show = () => $$('#pvedit .pvk').forEach(d => { d.hidden = !d.dataset.k.split(' ').includes(kind()); }); show(); $('#pvt')?.addEventListener('change', show);
  }
  async function saveEdit() {
    const old = view.id && D.entries.find(x => x.id === view.id), type = old?.type || $('#pvt').value, now = Date.now(), v = id => ($('#' + id)?.value ?? '').trim();
    let site = v('pvsite'); const url = v('pvurl'), pass = $('#pvpass')?.value ?? '', tt = v('pvtotp');
    if (!site && type === 'login' && url) { try { site = new URL(/^\w+:\/\//.test(url) ? url : 'https://' + url).hostname.replace(/^www\./, ''); } catch {} }
    if (!site) return toast('Donne un nom à cet élément.');
    if (type === 'login' && !pass && !tt) return toast('Mot de passe vide.');
    if (tt && type === 'login' && !parseTotp(tt)) return toast('Clé 2FA illisible.');
    const o = old || { id: crypto.randomUUID(), type, created: now, passAt: now, history: [], url: '', user: '', note: '' };
    if (old && (type === 'login' || type === 'wifi') && old.pass && old.pass !== pass) { o.history = [{ pass: old.pass, until: now }, ...(o.history || [])].slice(0, 10); o.passAt = now; }
    Object.assign(o, { site: site.slice(0, 200), note: ($('#pvnote').value || '').slice(0, 20000), updated: now });
    if (type === 'login') Object.assign(o, { url: url.slice(0, 500), user: v('pvuser').slice(0, 500), pass, totp: tt });
    if (type === 'wifi') Object.assign(o, { pass, wifi: o.wifi || { enc: 'WPA', hidden: false } });
    if (type === 'card') o.card = { ...(o.card || {}), holder: v('pvch'), number: v('pvcn'), exp: v('pvcm'), cvc: v('pvcc'), pin: v('pvcp') };
    if (!old) D.entries.push(o);
    await changed(); view = { mode: 'item', id: o.id, q: view.q }; draw(); toast('Enregistré.');
  }
  root.addEventListener('input', ev => { if (ev.target.id === 'pvq') { view.q = ev.target.value; drawList(); } touch(); });
  root.addEventListener('submit', async ev => {
    ev.preventDefault(); touch();
    const b = $('#pvgo'); if (ev.target.id === 'pvedit') return saveEdit();
    const pw = $('#pvpw').value; if (!pw) return; b.disabled = true; const t = b.textContent; b.textContent = ev.target.id === 'pvset' ? 'Récupération…' : 'Ouverture…';
    try { if (ev.target.id === 'pvset') await sync({ pw }); else if (ev.target.id === 'pvnew') { if (!await unlockNew(pw)) throw new Error('Ce n\'est pas le nouveau mot de passe principal du PC.'); sched(300); } else await unlock(pw); draw(); }
    catch (e) { toast(e.message); b.disabled = false; b.textContent = t; }
  });
  root.addEventListener('click', async ev => {
    touch(); const b = ev.target.closest('button'), it = ev.target.closest('.pvi'); if (!b) return;
    if (it) { view = { mode: 'item', id: it.dataset.id, q: view.q }; return draw(); }
    const e = view.id && D?.entries.find(x => x.id === view.id);
    switch (b.dataset.a) {
      case 'close': root.hidden = true; $('#home').hidden = false; clearInterval(totpT); return;
      case 'back': view = view.mode === 'edit' && view.id ? { mode: 'item', id: view.id, q: view.q } : { mode: 'list', id: null, q: view.q }; return draw();
      case 'lock': lock(); return;
      case 'sync': try { await sync(); toast('Synchronisé.'); } catch (x) { toast(x.message); } return;
      case 'new': view = { mode: 'edit', id: null, q: view.q }; return draw();
      case 'edit': view = { mode: 'edit', id: view.id, q: view.q }; return draw();
      case 'gen': $('#pvpass').value = gen(20); return;
      case 'qcopy': { const x = D?.entries.find(y => y.id === b.dataset.id), v = x && (b.dataset.f === 'pass' ? x.pass : x.user); if (v) copy(String(v), b.dataset.f === 'pass'); return; }
      case 'android': try { await androidSend(); } catch (x) { toast(x.message); } return;
      case 'eye': { const s = b.parentElement.querySelector('.pvv'); s.textContent = s.textContent.startsWith('•') ? s.dataset.v : '••••••••••'; return; }
      case 'copy': { const s = b.parentElement.querySelector('.pvv'); if (s?.dataset.v) copy(s.dataset.v, b.dataset.s || b.dataset.f === 'totp' || b.dataset.f === 'pass'); return; }
      case 'fav': if (e) { e.fav = !e.fav; e.updated = Date.now(); await changed(); draw(); } return;
      case 'del': if (e && confirm(`Supprimer « ${e.site} » ? Il sera aussi supprimé sur le PC.`)) { D.entries = D.entries.filter(x => x !== e); D.tombstones = D.tombstones.filter(t => t.id !== e.id); D.tombstones.push({ id: e.id, deleted: Date.now(), site: String(e.site || '').slice(0, 200) }); await changed(); view = { mode: 'list', id: null, q: view.q }; draw(); toast('Supprimé.'); } return;
    }
  });

  // ---------- Carte de l'écran d'accueil ----------
  function drawHome() {
    const c = $('#pvc'); if (!c) return;
    const f = st && blobF();
    c.hidden = !(f || trusted());
    $('#pvcs').innerHTML = f ? (statusLine() || (st.inbox ? 'Nouveautés du PC à ajouter à l\'ouverture.' : 'Coffre chiffré sur ce téléphone.')) : 'Copie le coffre de ton PC sur ce téléphone : il marche ensuite même sans le PC.';
    $('#pvopen').textContent = f ? (K ? 'Ouvrir mes mots de passe' : '🔒 Ouvrir mes mots de passe') : 'Récupérer le coffre du PC';
  }
  window.lzVault = {
    open() { $('#home').hidden = true; root.hidden = false; view = { mode: 'list', id: null, q: '' }; draw(); window.scrollTo(0, 0); },
    refresh: () => drawHome(),
  };
  $('#pvopen')?.addEventListener('click', () => window.lzVault.open());
  // au démarrage : la carte, puis une synchro discrète si un PC de confiance existe
  load().then(() => { drawHome(); if (blobF() && trusted()) sched(1500); }).catch(() => {});
  if (location.search.includes('pvtest')) window.__pv = { merge, encBlob, decBlob, derive, clean, get st() { return st; }, get D() { return D; }, sync, unlock, lock, gen, parseTotp, totp, changed, androidPack };
})();
