// Curseur chat : un petit chat animé suit la souris (moteur natif tools/curseur/LazuliCurseur.exe, dérivé de CatCursor Native, licence MIT).
// Le moteur est copié dans le dossier de données de Lazuli et lancé là : ses réglages (preferences.txt) restent à côté de lui
// et survivent aux mises à jour. « --lazuli <pid> » : pas d'icône à part, et le chat se ferme si Lazuli disparaît.
const fs = require('fs'), path = require('path');
const { spawn } = require('child_process');
const EXE = 'LazuliCurseur.exe';
let F = null, cfg = { on: false }, child = null, stopping = false, error = '', queue = Promise.resolve();
const dir = () => path.join(F.dir(), 'curseur'), exe = () => path.join(dir(), EXE);
const cfgFile = () => path.join(dir(), 'curseur.json'), prefFile = () => path.join(dir(), 'preferences.txt');
const saveCfg = () => { try { fs.mkdirSync(dir(), { recursive: true }); fs.writeFileSync(cfgFile(), JSON.stringify(cfg)); } catch {} };

// ---- preferences.txt : une valeur par ligne, dans l'ordre lu par loadPrefsFromFile (moteur/src/main.cpp) ----
const KEYS = ['coat', 'size', 'fps', 'pointer', 'fullscreen', 'yarn', 'hideCapture', 'fun', 'fadeText', 'lang', 'opacity', 'speed', 'pawprints', 'pads', 'hotkey', 'look'];
const DEF = ['custom', '78', '0', '0', '1', '0', '0', '1', '1', '2', '100', '100', '0', '1', '0', ''];
const bool = ['0', '1'], entre = (a, b) => v => /^\d+$/.test(v) && +v >= a && +v <= b;
const OK = { size: entre(40, 160), speed: entre(50, 300), opacity: entre(20, 100), pointer: ['0', '1', '3', '4'], yarn: ['0', '1', '2'], pads: bool, pawprints: bool, fun: bool, fullscreen: bool, hideCapture: bool };
const good = (k, v) => (typeof OK[k] === 'function' ? OK[k](v) : OK[k].includes(v));
// ---- apparence : la 16e ligne, dans l'ordre de CatLook::parse (moteur/src/cat_look.h). Chat noir par défaut, comme dans la vidéo ----
const LOOK = [['motif', 8, 0], ['pelage', 'x', '050505'], ['c2', 'x', '050505'], ['c3', 'x', '050505'], ['oeilD', 'x', 'eab73c'], ['oeilG', 'x', 'eab73c'], ['coussin', 'x', 'ec93a8'],
  ['oreilles', 4, 0], ['queue', 3, 0], ['poil', 100, 20], ['pattes', 1, 0], ['chapeau', 11, 0], ['cou', 4, 0], ['lunettes', 2, 0], ['accent', 'x', 'e5484d'], ['pelote', 'x', 'e9b53a'], ['yeux', 1, 0], ['ebouriffe', 100, 0]];
const goodLook = ([, m], v) => (m === 'x' ? /^[0-9a-f]{6}$/i.test(v) : /^\d+$/.test(v) && +v <= m);
const lookLine = o => LOOK.map(d => (goodLook(d, String(o[d[0]] ?? '')) ? String(o[d[0]]).toLowerCase() : d[2])).join(' ');
const lookObj = l => { const v = String(l || '').trim().split(/\s+/); return Object.fromEntries(LOOK.map((d, i) => [d[0], v[i] && goodLook(d, v[i]) ? v[i].toLowerCase() : String(d[2])])); };
function readPrefs() {
  let l = []; try { l = fs.readFileSync(prefFile(), 'utf8').replace(/^\uFEFF/, '').split(/\r?\n/).map(s => s.trim()); } catch {}
  const p = Object.fromEntries(KEYS.map((k, i) => [k, l[i] && (!OK[k] || good(k, l[i])) ? l[i] : DEF[i]]));
  p.coat = 'custom'; p.look = lookLine(lookObj(p.look)); return p;
}
function writePrefs(p) { fs.mkdirSync(dir(), { recursive: true }); fs.writeFileSync(prefFile() + '.tmp', KEYS.map(k => p[k]).join('\n') + '\n'); fs.renameSync(prefFile() + '.tmp', prefFile()); }

const state = () => { const p = readPrefs(); return { on: cfg.on, running: !!child, error, race: cfg.race || 'noir', look: lookObj(p.look), ...Object.fromEntries(Object.keys(OK).map(k => [k, p[k]])) }; };
const tell = () => F.send('curseur', state());

function install() { // copie le moteur s'il manque ou s'il a changé
  const src = path.join(F.root, 'tools', 'curseur', EXE), want = fs.readFileSync(src);
  let have = null; try { have = fs.readFileSync(exe()); } catch {}
  if (!have || !have.equals(want)) { fs.mkdirSync(dir(), { recursive: true }); fs.writeFileSync(exe(), want); }
  writePrefs(readPrefs());
}
// --quit : le chat se ferme lui-même et remet le pointeur de Windows. Marche aussi pour un chat resté ouvert après un plantage de Lazuli.
const tool = arg => new Promise(r => {
  if (!fs.existsSync(exe())) return r();
  let done = false; const end = code => { if (done) return; done = true; clearTimeout(t); r(code); };
  const t = setTimeout(end, 4500), p = spawn(exe(), [].concat(arg), { windowsHide: true, stdio: 'ignore' });
  p.on('error', end); p.on('exit', end);
});
const gone = (p, ms) => new Promise(r => { const over = () => p.exitCode !== null || p.signalCode !== null; if (over()) return r(true); const t = setTimeout(() => r(over()), ms); p.once('exit', () => { clearTimeout(t); r(true); }); });
async function stop() {
  stopping = true; const p = child; await tool('--quit');
  // fermé pendant son démarrage : sa fenêtre n'existait pas encore, --quit n'a rien trouvé. On réessaie, puis on force et on remet le pointeur.
  if (p && !await gone(p, 700)) { await tool('--quit'); if (!await gone(p, 700)) { try { p.kill(); } catch {} await tool('--restore'); } }
  child = null;
}
async function launch() {
  await stop(); error = '';
  try { install(); } catch (e) { error = 'Moteur du chat introuvable ou bloqué (antivirus ?) : ' + e.message; return; }
  stopping = false;
  await new Promise(r => {
    const p = spawn(exe(), ['--lazuli', String(process.pid)], { cwd: dir(), detached: true, stdio: 'ignore' }); child = p; p.unref();
    const t = setTimeout(r, 1200); // encore ouvert après 1,2 s : lancé
    const ended = (code, e) => {
      clearTimeout(t); if (child !== p) return r(); child = null;
      if (!stopping) { if (code === 0) { cfg.on = false; saveCfg(); } else error = 'Le chat s’est arrêté' + (e ? ' : ' + e.message : ` (code ${code}).`); }
      tell(); r();
    };
    p.on('error', e => ended(-1, e)); p.on('exit', c => ended(c));
  });
}
// Image du chat tel qu'il sera à l'écran, dessinée par le moteur lui-même (4 poses, fond transparent).
let dessin = Promise.resolve(), voulu = 0;
const apercu = look => { const n = ++voulu; return dessin = dessin.then(async () => {
  if (n !== voulu) return null; // une couleur plus récente attend déjà
  const f = path.join(dir(), 'apercu.png');
  try { if (!child) install(); if (await tool(['--preview', f, lookLine(look), '4']) !== 0) return null; return 'data:image/png;base64,' + fs.readFileSync(f).toString('base64'); } catch { return null; }
}); };
const run = f => (queue = queue.then(f, f)); // une action à la fois : jamais deux chats

module.exports = {
  handlers: {
    curseurGet: async () => (F ? state() : { on: false }),
    curseurSet: (o = {}) => run(async () => {
      const ch = Object.entries(o).filter(([k, v]) => OK[k] && good(k, String(v))), look = o.look && typeof o.look === 'object' ? o.look : null;
      if (o.on !== undefined) cfg.on = !!o.on;
      if (look && typeof o.race === 'string') cfg.race = o.race.slice(0, 40);
      if (o.on !== undefined || look) saveCfg();
      if (!cfg.on) await stop();
      if (ch.length || look) { const p = readPrefs(); for (const [k, v] of ch) p[k] = String(v); if (look) p.look = lookLine({ ...lookObj(p.look), ...look }); writePrefs(p); }
      // chat déjà là : il relit ses réglages sans disparaître
      if (cfg.on && (!child || ((ch.length || look) && await tool('--reload') !== 0))) await launch();
      tell(); return state();
    }),
    curseurApercu: look => (F && !process.env.PCC_SHOT && look && typeof look === 'object' ? apercu(look) : null),
  },
  start(FEAT) {
    F = FEAT; try { cfg = { on: false, ...JSON.parse(fs.readFileSync(cfgFile(), 'utf8')) }; } catch {}
    if (process.env.PCC_SHOT) return; // test isolé : l'affichage seulement
    F.onQuit(() => run(stop));
    if (cfg.on) run(launch).then(tell);
  },
  inTest: true,
};
