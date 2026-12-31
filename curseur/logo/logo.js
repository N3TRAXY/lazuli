// Logo de Lazuli : la patoune du chat du curseur joue avec une petite fleur, dans la gemme aux couleurs de chaque thème.
// node logo.js <dossier de sortie>   (demande playwright ; écrit les SVG, PNG et ICO aux mêmes noms que ceux de Lazuli)
const fs = require('fs'), path = require('path');
const T = { pro: ['#b3a7ff', '#8b7bff', '#4b38c9'], rubis: ['#ff5f7f', '#e3264f', '#8f0f2c'], acier: ['#ffcf7d', '#f0a63a', '#a8640c'], verre: ['#b3cbff', '#7aa2ff', '#3a5fc4'], bordeaux: ['#ff86bd', '#e8458f', '#8e1f55'], clair: ['#86a6ff', '#3b6ef5', '#1c3fae'], edito: ['#f0a488', '#d97757', '#8f4227'], marque: ['#7f9dff', '#2b5cff', '#1431a8'] };
// petit = 16 à 32 px : fleur et coussinets plus gros, sans tige ni feuille
function svg([a, b, c], petit) {
  const el = (x, y, rx, ry, r = 0) => `<ellipse cx="${x}" cy="${y}" rx="${rx}" ry="${ry}"${r ? ` transform="rotate(${r} ${x} ${y})"` : ''}/>`;
  const patte = el(-10.8, -5, 5, 6.2, -24) + el(-3.9, -11, 5, 6.4, -7) + el(3.9, -11, 5, 6.4, 7) + el(10.8, -5, 5, 6.2, 24) + el(0, 3, 13.4, 11.5) + '<path d="M-10 6H10L11.5 50H-11.5Z"/>';
  const q = petit ? 1.18 : 1, rose = el(-10.4, -5.4, 2.5 * q, 3.3 * q, -24) + el(-3.8, -11.4, 2.5 * q, 3.4 * q, -7) + el(3.8, -11.4, 2.5 * q, 3.4 * q, 7) + el(10.4, -5.4, 2.5 * q, 3.3 * q, 24) + '<path d="M0 -3.2C3.6 -3.2 5.2 .2 7 2.4C9.2 5.2 7.4 9 4 8.6C2.4 8.4 1.4 7.8 0 7.8C-1.4 7.8 -2.4 8.4 -4 8.6C-7.4 9 -9.2 5.2 -7 2.4C-5.2 .2 -3.6 -3.2 0 -3.2Z"/>';
  const petales = [0, 72, 144, 216, 288].map(r => `<ellipse cx="0" cy="-5.2" rx="3.9" ry="4.6" transform="rotate(${r})"/>`).join('');
  const fleur = `${petit ? '' : '<path d="M1 4C4 14 4.5 24 0 36" fill="none" stroke="#0b0b0d" stroke-width="5" stroke-linecap="round"/><path d="M1 4C4 14 4.5 24 0 36" fill="none" stroke="#5fd38a" stroke-width="2.4" stroke-linecap="round"/><path d="M3.4 19C6 13.5 10 13 12.5 14C11.5 18.5 8 20.5 3.4 19Z" fill="#5fd38a" stroke="#0b0b0d" stroke-width="1.3"/>'}<g fill="#0b0b0d" stroke="#0b0b0d" stroke-width="${petit ? 3 : 2.8}">${petales}</g><g fill="#fff">${petales}</g><circle r="3.3" fill="#ffc83d"/>`;
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64"><defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="${a}"/><stop offset=".45" stop-color="${b}"/><stop offset="1" stop-color="${c}"/></linearGradient><clipPath id="c"><path d="M20 2H44L62 20V44L44 62H20L2 44V20Z"/></clipPath></defs>
  <g clip-path="url(#c)"><path d="M0 0H64V64H0Z" fill="url(#g)"/>
  <path d="M20 2H44L32 16ZM62 20V44L48 32Z" fill="#fff" fill-opacity=".16"/><path d="M20 62H44L32 48ZM2 20V44L16 32Z" fill="#000" fill-opacity=".14"/>
  <g transform="translate(26 36) rotate(24)"><g fill="#fff" stroke="#fff" stroke-width="${petit ? 5 : 4.6}" stroke-linejoin="round">${patte}</g><g fill="#0b0b0d">${patte}</g><g fill="#ff9fb8">${rose}</g></g>
  <g transform="translate(${petit ? '47 17.5' : '47.5 18'}) rotate(14) scale(${petit ? 1.12 : .95})">${fleur}</g></g></svg>
`;
}
function ico(l) { const h = Buffer.alloc(6 + 16 * l.length); h.writeUInt16LE(1, 2); h.writeUInt16LE(l.length, 4); let o = h.length; l.forEach(([s, b], i) => { const p = 6 + 16 * i; h[p] = h[p + 1] = s & 255; h.writeUInt16LE(1, p + 4); h.writeUInt16LE(32, p + 6); h.writeUInt32LE(b.length, p + 8); h.writeUInt32LE(o, p + 12); o += b.length; }); return Buffer.concat([h, ...l.map(x => x[1])]); }
(async () => {
  const out = process.argv[2]; if (!out) throw new Error('dossier de sortie ?');
  const br = await require('playwright').chromium.launch(), pg = await br.newPage();
  const png = async (id, s, fond) => { await pg.setViewportSize({ width: s, height: s }); const m = fond ? s * .17 : 0; await pg.setContent(`<style>*{margin:0}html{background:${fond || 'transparent'}}svg{position:absolute;left:${m}px;top:${m}px;width:${s - 2 * m}px;height:${s - 2 * m}px}</style>` + svg(T[id], s <= 32)); return pg.screenshot({ omitBackground: !fond }); };
  const w = (f, d) => { const p = path.join(out, f); fs.mkdirSync(path.dirname(p), { recursive: true }); fs.writeFileSync(p, d); };
  const icons = async id => { const l = []; for (const s of [16, 24, 32, 48, 64, 128, 256]) l.push([s, await png(id, s)]); return ico(l); };
  for (const id in T) {
    const u = id === 'marque' ? 'ui/' : `ui/icones/${id}`;
    w(id === 'marque' ? 'ui/logo.svg' : u + '.svg', svg(T[id])); w(id === 'marque' ? 'ui/icon.ico' : u + '.ico', await icons(id));
    const t = id === 'marque' ? 'ui/tray' : u + '-tray'; w(t + '.png', await png(id, 16)); w(t + '@2x.png', await png(id, 32));
  }
  w('ui/icon.png', await png('marque', 256)); w('ui/mobile/icon.svg', svg(T.marque)); w('ui/mobile/icon-192.png', await png('marque', 192)); w('ui/mobile/icon-512.png', await png('marque', 512)); w('ui/mobile/icon-maskable.png', await png('marque', 512, '#070a1a'));
  for (const s of [16, 32, 48, 128]) w(`extension/icon${s}.png`, await png('marque', s)); w('extension/icon.png', await png('marque', 128));
  await br.close();
})().catch(e => { console.error(e.message); process.exit(1); });
