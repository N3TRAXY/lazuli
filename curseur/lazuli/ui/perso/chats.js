// ===== Petits clins d'œil aux chats dans l'interface =====  dessins et placement : perso/chats.css. Chargé dans l'en-tête, pour que le réglage compte dès l'écran de démarrage.
// lzChats() : affichés ou non.   lzChats(true/false) : change le réglage (Personnalisation → Curseur).
(() => {
  const on = () => { try { return localStorage.chats !== '0'; } catch { return true; } };
  const paint = () => document.documentElement.classList.toggle('sans-chats', !on());
  window.lzChats = v => { if (v !== undefined) { try { localStorage.chats = v ? '1' : '0'; } catch {} paint(); } return on(); };
  paint();
})();
