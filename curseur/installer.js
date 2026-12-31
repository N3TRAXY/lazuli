// Ajoute le curseur chat à Lazuli : copie les nouveaux fichiers et ajoute une ligne dans ui/index.html.
// Usage : node installer.js [dossier de Lazuli] [--retirer]     (installer.bat le lance avec le Lazuli.exe installé)
const fs = require('fs'), path = require('path'), os = require('os');
const undo = process.argv.includes('--retirer'), arg = process.argv.slice(2).find(a => !a.startsWith('--'));
const SRC = path.join(__dirname, 'lazuli');
const FILES = ['feat/curseur.js', 'ui/reglages/curseur.js', ...['black', 'orange', 'calico', 'jianzhou'].map(c => `ui/reglages/curseur-${c}.png`), 'tools/curseur/LazuliCurseur.exe', 'tools/curseur/LICENCES.txt'];
const isLz = d => d && ['main.js', 'preload.js', 'feat', 'ui/index.html'].every(f => fs.existsSync(path.join(d, f)));
// Même ordre que launcher.js : le dossier de travail du Bureau d'abord, sinon la version installée
const installed = process.versions.electron || process.env.ELECTRON_RUN_AS_NODE ? path.join(path.dirname(process.execPath), 'resources', 'app') : '';
const dest = (arg ? [path.resolve(arg)] : [path.join(os.homedir(), 'Desktop', 'PC-DASHBOARD'), installed]).find(isLz);
const TAG = '<script src="reglages/curseur.js"></script>', AFTER = '<script src="reglages/ile-alertes.js"></script>';
function main() {
  if (!dest) throw new Error('Dossier de Lazuli introuvable. Glisse le dossier PC-DASHBOARD sur installer.bat.');
  const idx = path.join(dest, 'ui', 'index.html'), html = fs.readFileSync(idx, 'utf8');
  let out = html;
  if (undo) out = html.replace(new RegExp(TAG.replace(/[.*+?^${}()|[\]\\/]/g, '\\$&') + '\\r?\\n?'), '');
  else if (!html.includes(TAG)) {
    if (!html.includes(AFTER)) throw new Error('ui/index.html a changé : ajoute à la main la ligne ' + TAG + ' avant socle/sommaire.js. Rien n’a été modifié.');
    out = html.replace(AFTER, AFTER + (html.includes('\r\n') ? '\r\n' : '\n') + TAG);
  }
  if (!undo) for (const f of FILES) { const to = path.join(dest, f); fs.mkdirSync(path.dirname(to), { recursive: true }); fs.writeFileSync(to, fs.readFileSync(path.join(SRC, f))); }
  if (out !== html) { if (!fs.existsSync(idx + '.avant-curseur')) fs.writeFileSync(idx + '.avant-curseur', html); fs.writeFileSync(idx, out); }
  if (undo) { for (const f of FILES) fs.rmSync(path.join(dest, f), { force: true }); try { fs.rmdirSync(path.join(dest, 'tools', 'curseur')); } catch {} fs.rmSync(idx + '.avant-curseur', { force: true }); }
  console.log((undo ? 'Curseur chat retiré de ' : 'Curseur chat ajouté dans ') + dest);
  console.log('Quitte Lazuli (clic droit près de l’horloge > Quitter) puis relance-le.' + (undo ? '' : ' Ensuite : Réglages > Lazuli > Autres > Curseur chat.'));
}
try { main(); } catch (e) { console.error('ERREUR : ' + e.message); process.exitCode = 1; }
