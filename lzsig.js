// Lazuli — accès depuis internet : signalisation + chiffrement, partagé entre le téléphone (navigateur) et le PC (Electron, processus principal).
// - Signalisation : serveur public gratuit PeerJS (sans compte). Il refuse les messages qui ne ressemblent pas à ceux de la
//   bibliothèque officielle : on envoie donc une « offre » au format officiel et nos données voyagent dans « metadata ».
// - Pas de mot de passe : le PC demande l'accord à chaque appareil inconnu. Le téléphone et le PC fabriquent une clé commune
//   (échange ECDH P-256) ; tout ce qui passe ensuite par le relais est chiffré (AES-GCM), et les empreintes DTLS des deux côtés
//   sont dans les blocs chiffrés. Un « code de vérification » à 4 chiffres, tiré de cette clé, s'affiche sur le PC et sur le
//   téléphone : s'ils sont identiques, personne ne s'est glissé au milieu. Les appareils de confiance prouvent qu'ils ont leur jeton.
(function (root) {
  'use strict';
  const SERVER = 'wss://0.peerjs.com:443/peerjs';
  const enc = new TextEncoder(), dec = new TextDecoder();
  const subtle = () => { const s = globalThis.crypto && globalThis.crypto.subtle; if (!s) throw new Error('Chiffrement indisponible : ouvre l\'appli en HTTPS.'); return s; };
  const b64 = u => { const a = new Uint8Array(u); let s = ''; for (let i = 0; i < a.length; i++) s += String.fromCharCode(a[i]); return btoa(s); };
  const ub64 = s => Uint8Array.from(atob(String(s)), c => c.charCodeAt(0));
  const rnd = n => globalThis.crypto.getRandomValues(new Uint8Array(n));
  const hex = n => Array.from(rnd(n), b => b.toString(16).padStart(2, '0')).join('');

  // échange de clés : chacun crée une paire éphémère, envoie sa clé publique, et calcule le même secret
  async function ecdhNew() { const kp = await subtle().generateKey({ name: 'ECDH', namedCurve: 'P-256' }, false, ['deriveBits']); return { kp, pub: b64(await subtle().exportKey('raw', kp.publicKey)) }; }
  async function ecdhKey(me, otherPub, ctx) {
    const o = await subtle().importKey('raw', ub64(otherPub), { name: 'ECDH', namedCurve: 'P-256' }, false, []);
    return hmac(b64(await subtle().deriveBits({ name: 'ECDH', public: o }, me.kp.privateKey, 256)), ctx);
  }
  const sas = async k => { const h = ub64(await hmac(k, 'lazuli-sas')); return String(((h[0] << 16) | (h[1] << 8) | h[2]) % 10000).padStart(4, '0'); };
  async function hmac(k, msg) {
    const key = await subtle().importKey('raw', ub64(k), { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
    return b64(await subtle().sign('HMAC', key, enc.encode(msg)));
  }
  const aes = async (k, use) => subtle().importKey('raw', ub64(await hmac(k, 'lazuli-enc-v1')), 'AES-GCM', false, [use]);
  async function seal(k, text, aad) {
    const iv = rnd(12), c = await subtle().encrypt({ name: 'AES-GCM', iv, additionalData: enc.encode(aad) }, await aes(k, 'encrypt'), enc.encode(text));
    return b64(iv) + '.' + b64(c);
  }
  async function open(k, box, aad) { // lève une erreur si la clé (le mot de passe) est fausse ou si le bloc a été modifié
    const [iv, c] = String(box).split('.');
    return dec.decode(await subtle().decrypt({ name: 'AES-GCM', iv: ub64(iv), additionalData: enc.encode(aad) }, await aes(k, 'decrypt'), ub64(c)));
  }
  const fp = sdp => (String(sdp).match(/^a=fingerprint:.+$/gm) || []).map(s => s.trim().toLowerCase()).sort().join(',');
  const eq = (a, b) => { if (typeof a !== 'string' || typeof b !== 'string' || a.length !== b.length) return false; let x = 0; for (let i = 0; i < a.length; i++) x |= a.charCodeAt(i) ^ b.charCodeAt(i); return x === 0; };

  // Connexion au relais. onmsg(src, data) ; onexpire(src) : destinataire absent ; onclose(raison) : une seule fois.
  class Sig {
    constructor(id, token, server) { this.id = id; this.token = token || hex(12); this.server = server || SERVER; this.ws = null; this.hb = null; this.closed = false; this.onmsg = null; this.onexpire = null; this.onclose = null; }
    open(timeout = 12000) {
      return new Promise((ok, ko) => {
        let done = false; const fin = (e) => { if (done) return; done = true; clearTimeout(t); e ? ko(e) : ok(this); };
        const t = setTimeout(() => { fin(new Error('Le relais ne répond pas.')); this.close('timeout'); }, timeout);
        let ws;
        try { ws = this.ws = new WebSocket(`${this.server}?key=peerjs&id=${encodeURIComponent(this.id)}&token=${encodeURIComponent(this.token)}&version=1.5.4`); }
        catch (e) { fin(e); return this.close('error'); }
        ws.onmessage = e => {
          let m; try { m = JSON.parse(e.data); } catch { return; }
          if (m.type === 'OPEN') { fin(); this.hb = setInterval(() => this.raw({ type: 'HEARTBEAT' }), 5000); return; }
          if (m.type === 'ID-TAKEN') { fin(new Error('Ce code est déjà utilisé.')); return this.close('taken'); }
          if (m.type === 'ID-TAKEOVER') return this.close('takeover'); // une autre connexion avec le même code a pris le relais
          if (m.type === 'ERROR') { fin(new Error((m.payload && m.payload.msg) || 'Erreur du relais.')); return this.close('error'); }
          if (m.type === 'EXPIRE') return this.onexpire && this.onexpire(m.src);
          if (m.type === 'OFFER' && m.payload && m.payload.metadata && typeof m.src === 'string') this.onmsg && this.onmsg(m.src, m.payload.metadata);
        };
        ws.onclose = () => { fin(new Error('Relais injoignable.')); this.close('closed'); };
        ws.onerror = () => {};
      });
    }
    raw(o) { try { if (this.ws && this.ws.readyState === 1) { this.ws.send(JSON.stringify(o)); return true; } } catch {} return false; }
    send(dst, data) {
      return this.raw({ type: 'OFFER', payload: { sdp: { type: 'offer', sdp: 'v=0\r\n' }, type: 'data', connectionId: 'dc_lz' + hex(6), label: 'lz', reliable: true, serialization: 'binary', metadata: data }, dst });
    }
    close(why) {
      if (this.closed) return; this.closed = true; clearInterval(this.hb);
      try { this.ws && this.ws.close(); } catch {}
      this.onclose && this.onclose(why || 'closed');
    }
  }

  const L = { SERVER, Sig, ecdhNew, ecdhKey, sas, hmac, seal, open, fp, eq, hex, b64 };
  if (typeof module === 'object' && module.exports) module.exports = L; else root.LZ = L;
})(typeof self !== 'undefined' ? self : this);
