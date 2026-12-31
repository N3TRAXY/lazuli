// Intègre le curseur chat et la rubrique « Personnalisation » dans un dossier de code de Lazuli (ex. PC-DASHBOARD).
// node integrer.js <dossier> [version]      version : à écrire dans package.json (fabrication d'une version seulement)
// Tout est vérifié avant la première écriture : si un repère a changé, rien n'est modifié. Relançable sans doublon.
const fs = require('fs'), path = require('path');
const [dest, version] = process.argv.slice(2), SRC = path.join(__dirname, 'lazuli');
if (!dest || !fs.existsSync(path.join(dest, 'ui', 'index.html'))) { console.error('Usage : node integrer.js <dossier de Lazuli> [version]'); process.exit(1); }
// [fichier, texte déjà présent si c'est fait, repère, remplacement]
const EDITS = [
  ['ui/index.html', 'perso/curseur.js', '<script src="rgb/ambiances.js"></script>', '<script src="rgb/ambiances.js"></script>\n<script src="perso/curseur.js"></script>'],
  ['ui/index.html', 'perso/races.js', '<script src="perso/curseur.js"></script>', '<script src="perso/races.js"></script><script src="perso/curseur.js"></script>'],
  ['ui/index.html', 'perso/chats.js', '<script src="langue.js"></script>', '<script src="langue.js"></script><link rel="stylesheet" href="perso/chats.css"><script src="perso/chats.js"></script>'],
  ['ui/socle/navigation.js', "['curseur', 'Curseur']", "['rgb', 'Éclairage RGB', [['rgb', 'Éclairage']]]", "['perso', 'Personnalisation', [['rgb', 'Éclairage RGB'], ['curseur', 'Curseur']]]"],
  ['ui/socle/menu.js', "['perf', 'audio', 'maint']", "['perf', 'audio', 'rgb', 'maint']", "['perf', 'audio', 'maint']"],
  ['ui/socle/icones.js', 'perso:', '    rgb: ', `    perso: '<circle cx="13.5" cy="6.5" r=".6"/><circle cx="17.5" cy="10.5" r=".6"/><circle cx="8.5" cy="7.5" r=".6"/><circle cx="6.5" cy="12.5" r=".6"/><path d="M12 2a10 10 0 1 0 0 20c.9 0 1.6-.7 1.6-1.7 0-.4-.2-.8-.4-1.1-.3-.3-.5-.7-.5-1.1a1.6 1.6 0 0 1 1.7-1.7h2A5.6 5.6 0 0 0 22 10.8C22 6 17.5 2 12 2z"/>',\n    rgb: `],
  ['ui/socle/regles.js', 'curseur: {', `    rgb: { d: "L'éclairage de tous tes appareils au même endroit." },`, `    rgb: { d: "L'éclairage de tous tes appareils au même endroit." }, curseur: { d: 'Un petit chat qui suit ta souris.' },`],
  ['ui/socle/cartes.js', "'curseur'", "new Set(['perf', 'rgb',", "new Set(['perf', 'rgb', 'curseur',"],
  ['feat/search.js', "['curseur'", "  ['rgb','Éclairage RGB','rgb eclairage led couleurs'],", "  ['rgb','Personnalisation : Éclairage RGB','rgb eclairage led couleurs'],\n  ['curseur','Personnalisation : Curseur','curseur souris pointeur chat animal'],"],
];
const EN = {
  "Gris aux grands yeux": "Big-eyed gray",
  "Ébouriffé": "Messy", "À gauche il est bien coiffé, à droite il a les poils en bataille.": "Left is well groomed, right is all ruffled.",
  "Alien": "Alien", "Étoile": "Star", "Yeux": "Eyes", "Normaux": "Normal", "Étoilés": "Starry", "Antennes": "Antennae", "Nœud étoilé": "Star bow",
  "Fluffy": "Fluffy", "À gauche il est tout fin, à droite tout rond et tout doux.": "Left is slim, right is round and soft.",
  "Race": "Breed", "Couleurs": "Colors", "Motif": "Pattern", "Silhouette": "Shape", "Accessoires": "Accessories", "Comportement": "Behavior", "Chats de gouttière": "House cats", "Chats de race": "Pedigree cats",
  "Chats imaginaires": "Imaginary cats", "Aperçu de ton chat": "Preview of your cat", "Au hasard": "Random", "Retirer les accessoires": "Remove accessories", "Couleurs d’origine": "Original colors", "Pars d’une race, puis change ce que tu veux.": "Start from a breed, then change whatever you like.", "Deuxième couleur": "Second color", "Troisième couleur": "Third color",
  "Œil droit": "Right eye", "Œil gauche": "Left eye", "Coussinets": "Paw pads", "Pelote": "Yarn ball", "Uni": "Solid", "Tigré": "Tabby", "Tigré et blanc": "Tabby and white", "Siamois": "Siamese",
  "Smoking": "Tuxedo", "Léopard": "Leopard", "Van": "Van", "Oreilles": "Ears", "Normales": "Normal", "Grandes": "Large", "Petites": "Small", "Pliées": "Folded",
  "Recourbées": "Curled", "Queue": "Tail", "Normale": "Normal", "Touffue": "Fluffy", "Courte": "Short", "Fine": "Thin", 
  "Pattes": "Legs", "Courtes": "Short", "Tête": "Head", "Rien": "None", "Nœud": "Bow", "Fleur": "Flower",
  "Couronne": "Crown", "Fête": "Party", "Sorcier": "Wizard", "Noël": "Christmas", "Haut-de-forme": "Top hat", "Béret": "Beret", "Auréole": "Halo", "Cornes": "Horns",
  "Cou": "Neck", "Grelot": "Bell", "Nœud papillon": "Bow tie", "Écharpe": "Scarf", "Lunettes": "Glasses", "Rondes": "Round", "De soleil": "Sunglasses", "Vitesse": "Speed",
  "À quelle allure il te rattrape.": "How fast it catches up with you.", "Opacité": "Opacity", "Plus bas, il devient transparent.": "Lower makes it see-through.", "Elle apparaît quand tu glisses la souris bouton enfoncé.": "It appears when you drag the mouse with the button held.", "Toujours": "Always", "Sauf avec un fichier": "Except with a file", "Jamais": "Never", "Visibles quand il lève la patte.": "Visible when it lifts a paw.",
  "Noir": "Black", "Roux tigré": "Ginger tabby", "Blanc": "White", "Blanc aux yeux vairons": "Odd-eyed white", "Noir et blanc": "Black and white", "Écaille de tortue": "Tortoiseshell", "Gris tigré": "Gray tabby", "Brun tigré": "Brown tabby",
  "Roux et blanc": "Ginger and white", "Crème": "Cream", "Siamois bleu": "Blue Siamese", "Thaï chocolat": "Chocolate Thai", "Sacré de Birmanie": "Birman", "Persan": "Persian", "Persan fumé": "Smoke Persian", "Maine coon roux": "Ginger Maine coon",
  "Norvégien": "Norwegian forest", "Sibérien": "Siberian", "Angora turc": "Turkish Angora", "Turc de Van": "Turkish Van", "Bleu russe": "Russian Blue", "British lilas": "Lilac British", "Scottish fold tigré": "Tabby Scottish fold", "Munchkin noir et blanc": "Black and white Munchkin",
  "Bengal des neiges": "Snow Bengal", "Ocicat argenté": "Silver Ocicat", "Abyssin": "Abyssinian", "Tonkinois": "Tonkinese", "Sphynx gris": "Gray Sphynx", "Bobtail japonais": "Japanese bobtail", "Fantôme": "Ghost", "Barbe à papa": "Cotton candy",
  "Rose": "Pink", "Menthe": "Mint", "Lavande": "Lavender", "Galaxie": "Galaxy", "Lave": "Lava",
  'Personnalisation': 'Personalization', 'Curseur': 'Cursor', 'Curseur chat': 'Cat cursor', 'Afficher le chat': 'Show the cat', 'Pelage': 'Coat', 'Trois couleurs': 'Calico', 'Gris et blanc': 'Gray and white',
  'Un petit chat qui suit ta souris.': 'A little cat that follows your mouse.',
  'Il suit ta souris, réagit aux clics, joue avec une pelote et s’endort quand tu ne bouges plus.': 'It follows your mouse, reacts to clicks, plays with a ball of yarn and falls asleep when you stop moving.',
  'Taille du chat': 'Cat size',
  'Ce que le chat poursuit': 'What the cat chases', 'Remplace la flèche de Windows, sauf si tu gardes « Flèche ».': 'Replaces the Windows arrow, unless you keep “Arrow”.', 'Jouet vert': 'Green toy', 'Point rouge': 'Red dot', 'Point noir': 'Black dot', 'Flèche': 'Arrow',
  'Traces de pattes': 'Paw prints', 'De petites empreintes s’effacent derrière lui.': 'Little prints fade away behind it.', 'Petites scènes': 'Little scenes', 'Il se lave, s’étire et court après sa queue.': 'It grooms, stretches and chases its tail.',
  'Caché en plein écran': 'Hidden in full screen', 'Pendant un jeu ou une vidéo en plein écran.': 'During a full-screen game or video.', 'Caché des captures': 'Hidden from captures', 'Tu le vois, mais il n’apparaît pas dans tes captures ni en direct.': 'You see it, but it doesn’t show in your captures or streams.',
  'Chat d’après CatCursor Native, de Nemo (licence MIT).': 'Cat based on CatCursor Native by Nemo (MIT license).', 'Le curseur chat ne répond pas.': 'The cat cursor is not responding.',
  'Un petit chat animé suit ta souris : 58 races et robes, tes propres couleurs, un poil plus ou moins fluffy ou ébouriffé, des chapeaux, des colliers et des lunettes. À activer dans Personnalisation › Curseur.': 'A little animated cat follows your mouse: 58 breeds and coats, your own colors, adjustable fluffiness and messy fur, hats, collars and glasses. Turn it on in Personalization › Cursor.',
  'Clins d’œil aux chats': 'Cat touches', 'Dans l’interface': 'In the interface', 'Des oreilles, des chats et des pelotes, discrets, aux couleurs de ton thème.': 'Subtle ears, cats and yarn balls in your theme colors.',
  'Des chats dans Lazuli': 'Cats in Lazuli', "Des oreilles, des chats et des pelotes discrets un peu partout. À couper dans Personnalisation › Curseur.": 'Subtle ears, cats and yarn balls here and there. Turn them off in Personalization › Cursor.',
  'Rubrique Personnalisation': 'Personalization section', "L'éclairage RGB et le curseur sont réunis au même endroit, dans le menu de gauche.": 'RGB lighting and the cursor are now together in the left menu.',
};
const cache = {}, rd = f => cache[f] ??= fs.readFileSync(path.join(dest, f), 'utf8'), err = [];
for (const [f, done, a, b] of EDITS) { const s = rd(f); if (s.includes(done)) continue; if (s.split(a).length !== 2) { err.push(f + ' : repère introuvable → ' + a.trim().slice(0, 80)); continue; } cache[f] = s.replace(a, () => s.includes('\r\n') ? b.replace(/\n/g, '\r\n') : b); }
{ const f = 'ui/langue-en.js', s = rd(f), i = s.lastIndexOf('});'), add = Object.entries(EN).filter(([k]) => !s.includes(JSON.stringify(k) + ':')); if (i < 0) err.push(f + ' : fin introuvable'); else if (add.length) { const head = s.slice(0, i).trimEnd(); cache[f] = head + (head.endsWith(',') ? '' : ',') + '\n' + add.map(([k, v]) => `  ${JSON.stringify(k)}: ${JSON.stringify(v)},\n`).join('') + s.slice(i); } }
if (version) {
  const p = rd('package.json'); cache['package.json'] = p.replace(/("version":\s*")[^"]+/, '$1' + version);
  const n = rd('ui/reglages/nouveautes.js'), a = 'const WHATSNEW = {'; if (!n.includes(a)) err.push('nouveautes.js : repère introuvable');
  else if (n.includes('Un petit chat animé suit ta souris')) cache['ui/reglages/nouveautes.js'] = n.replace(/Un petit chat animé suit ta souris[^"]*/, 'Un petit chat animé suit ta souris : 58 races et robes, tes propres couleurs, un poil plus ou moins fluffy ou ébouriffé, des chapeaux, des colliers et des lunettes. À activer dans Personnalisation › Curseur.'); // texte d'un essai précédent
  else if (!n.includes(`'${version}': [`)) cache['ui/reglages/nouveautes.js'] = n.replace(a, () => a + `\n    '${version}': [\n      ["Curseur chat", "Un petit chat animé suit ta souris : 58 races et robes, tes propres couleurs, un poil plus ou moins fluffy ou ébouriffé, des chapeaux, des colliers et des lunettes. À activer dans Personnalisation › Curseur."],\n      ["Rubrique Personnalisation", "L'éclairage RGB et le curseur sont réunis au même endroit, dans le menu de gauche."],\n      ["Des chats dans Lazuli", "Des oreilles, des chats et des pelotes discrets un peu partout. À couper dans Personnalisation › Curseur."],\n    ],`);
  // Dossier de travail du Bureau plus ancien que la version installée : on lance la version installée. Sinon il cacherait la mise à jour, qui se réinstallerait à chaque démarrage.
  const l = rd('launcher.js'), la = "    const src = fs.readFileSync(liveMain, 'utf8');";
  if (!l.includes('plus ancien que la version installée')) { if (l.split(la).length !== 2) err.push('launcher.js : repère introuvable'); else cache['launcher.js'] = l.replace(la, () => `    const ver = d => JSON.parse(fs.readFileSync(path.join(d, 'package.json'), 'utf8')).version.split('.').map(Number), a = ver(LIVE), b = ver(__dirname);\n    for (let i = 0; i < 3; i++) if (a[i] !== b[i]) { if (a[i] < b[i]) { console.log('[lazuli] dossier du Bureau plus ancien que la version installée : ignoré'); return false; } break; }\n` + la); }
}
if (err.length) { console.error('Rien n’a été modifié :\n- ' + err.join('\n- ')); process.exit(1); }
for (const f in cache) if (cache[f] !== fs.readFileSync(path.join(dest, f), 'utf8')) { fs.writeFileSync(path.join(dest, f), cache[f]); console.log('modifié', f); }
for (const f of ['curseur-black.png', 'curseur-orange.png', 'curseur-calico.png', 'curseur-jianzhou.png', 'chats/patte.svg', 'chats/decor.svg']) fs.rmSync(path.join(dest, 'ui', 'perso', f), { force: true }); // images d'un essai précédent
fs.cpSync(SRC, dest, { recursive: true }); console.log('curseur chat intégré dans ' + dest);
