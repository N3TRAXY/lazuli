// Curseur chat : un petit chat animé suit la souris (moteur natif tools/curseur/LazuliCurseur.exe, dérivé de CatCursor Native, licence MIT).
// Le moteur est copié dans le dossier de données de Lazuli et lancé là : ses réglages (preferences.txt) restent à côté de lui
// et survivent aux mises à jour. Ce fichier est la source de vérité unique, car le menu du chat (près de l'horloge) l'écrit aussi.
const fs = require('fs'), path = require('path');
const { spawn } = require('child_process');
const EXE = 'LazuliCurseur.exe';
let F = null, cfg = { on: false }, child = null, stopping = false, error = '', queue = Promise.resolve();
const dir = () => path.join(F.dir(), 'curseur'), exe = () => path.join(dir(), EXE);
const cfgFile = () => path.join(dir(), 'curseur.json'), prefFile = () => path.join(dir(), 'preferences.txt');
const saveCfg = () => { try { fs.mkdirSync(dir(), { recursive: true }); fs.writeFileSync(cfgFile(), JSON.stringify(cfg)); } catch {} };

// ---- preferences.txt : une valeur par ligne, dans l'ordre lu par loadPrefsFromFile (moteur/src/main.cpp) ----
const KEYS = ['coat', 'size', 'fps', 'pointer', 'fullscreen', 'yarn', 'hideCapture', 'fun', 'fadeText', 'lang', 'opacity', 'speed', 'pawprints', 'pads', 'hotkey'];
const DEF = ['black', '78', '0', '0', '1', '0', '0', '1', '1', '2', '100', '100', '0', '1', '0']; // chat noir et jouet vert, comme dans la vidéo
const OK = { coat: ['black', 'orange', 'calico', 'jianzhou'], size: ['55', '78', '116'], pointer: ['0', '1', '3', '4'], pawprints: ['0', '1'], fun: ['0', '1'], fullscreen: ['0', '1'], hideCapture: ['0', '1'] };
function readPrefs() {
  let l = []; try { l = fs.readFileSync(prefFile(), 'utf8').replace(/^\uFEFF/, '').split(/\r?\n/).map(s => s.trim()); } catch {}
  return Object.fromEntries(KEYS.map((k, i) => [k, l[i] && (!OK[k] || OK[k].includes(l[i])) ? l[i] : DEF[i]]));
}
function writePrefs(p) { fs.mkdirSync(dir(), { recursive: true }); fs.writeFileSync(prefFile() + '.tmp', KEYS.map(k => p[k]).join('\n') + '\n'); fs.renameSync(prefFile() + '.tmp', prefFile()); }

const state = () => { const p = readPrefs(); return { on: cfg.on, running: !!child, error, ...Object.fromEntries(Object.keys(OK).map(k => [k, p[k]])) }; };
const tell = () => F.send('curseur', state());

function install() { // copie le moteur s'il manque ou s'il a changé
  const src = path.join(F.root, 'tools', 'curseur', EXE), want = fs.readFileSync(src);
  let have = null; try { have = fs.readFileSync(exe()); } catch {}
  if (!have || !have.equals(want)) { fs.mkdirSync(dir(), { recursive: true }); fs.writeFileSync(exe(), want); }
  if (!fs.existsSync(prefFile())) writePrefs(readPrefs());
}
// --quit : le chat se ferme lui-même et remet le pointeur de Windows. Marche aussi pour un chat resté ouvert après un plantage de Lazuli.
const tool = arg => new Promise(r => {
  if (!fs.existsSync(exe())) return r();
  let done = false; const end = () => { if (done) return; done = true; clearTimeout(t); r(); };
  const t = setTimeout(end, 4500), p = spawn(exe(), [arg], { windowsHide: true, stdio: 'ignore' });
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
    const p = spawn(exe(), [], { cwd: dir(), detached: true, stdio: 'ignore' }); child = p; p.unref();
    const t = setTimeout(r, 1200); // encore ouvert après 1,2 s : lancé
    const ended = (code, e) => {
      clearTimeout(t); if (child !== p) return r(); child = null;
      if (!stopping) { if (code === 0) { cfg.on = false; saveCfg(); } else error = 'Le chat s’est arrêté' + (e ? ' : ' + e.message : ` (code ${code}).`); } // code 0 : fermé par son propre menu
      tell(); r();
    };
    p.on('error', e => ended(-1, e)); p.on('exit', c => ended(c));
  });
}
const run = f => (queue = queue.then(f, f)); // une action à la fois : jamais deux chats

module.exports = {
  handlers: {
    curseurGet: async () => (F ? state() : { on: false }),
    curseurSet: (o = {}) => run(async () => {
      const ch = Object.entries(o).filter(([k, v]) => OK[k] && OK[k].includes(String(v)));
      if (o.on !== undefined) { cfg.on = !!o.on; saveCfg(); }
      if (ch.length || !cfg.on) await stop();
      if (ch.length) { const p = readPrefs(); for (const [k, v] of ch) p[k] = String(v); writePrefs(p); }
      if (cfg.on && !child) await launch();
      tell(); return state();
    }),
  },
  start(FEAT) {
    F = FEAT; try { cfg = { on: false, ...JSON.parse(fs.readFileSync(cfgFile(), 'utf8')) }; } catch {}
    if (process.env.PCC_SHOT) return; // test isolé : l'affichage seulement
    F.onQuit(() => run(stop));
    if (cfg.on) run(launch).then(tell);
  },
  inTest: true,
};
