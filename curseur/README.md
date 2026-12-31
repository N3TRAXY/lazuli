# Curseur chat pour Lazuli

Le chat animé de la vidéo TikTok. C'est [CatCursor Native](https://github.com/Nemo-TuTu/CatCursor-Native) (licence MIT), piloté depuis Lazuli.

Dans Lazuli : **Personnalisation › Curseur** (à côté de l'Éclairage RGB, déplacé depuis « Mon PC »). Rien à installer à part : le chat est livré dans Lazuli 1.18.0.

## Reprendre sur le PC

```
git clone -b claude/funny-gates-9s4ucn https://github.com/N3TRAXY/lazuli
```

Ouvrir ce dossier avec Claude Code et dire : « lis curseur/README.md et continue ».

**À faire avant de publier une prochaine version depuis `PC-DASHBOARD`** (sinon elle n'aura pas le chat) :

```
node curseur/integrer.js "%USERPROFILE%\Desktop\PC-DASHBOARD" 1.18.0
```

Le script vérifie tout avant d'écrire et peut être relancé. Le numéro écrit la version dans `package.json` : si le dossier est déjà plus récent que 1.18.0, mettre son numéro à lui.
Tant que `PC-DASHBOARD` est plus ancien que la version installée, Lazuli lance la version installée (`launcher.js`). Le dossier n'est ni modifié ni supprimé.

| Fichier | Rôle |
| --- | --- |
| `lazuli/` | Fichiers ajoutés à Lazuli, aux mêmes chemins |
| `lazuli/feat/curseur.js` | Lance, arrête et règle le chat (`curseurGet`, `curseurSet`, `curseurApercu`) |
| `lazuli/ui/perso/curseur.js` | La page Curseur |
| `lazuli/ui/perso/races.js` | Les 58 races et robes (ajouter une ligne = ajouter un chat, puis `moteur/vignettes.py`) |
| `moteur/src/cat_look.h` | L’apparence libre : couleurs, motif, silhouette, poil, accessoires (16e ligne de `preferences.txt`) |
| `lazuli/tools/curseur/LazuliCurseur.exe` | Le moteur compilé |
| `lazuli/ui/perso/chats.css`, `chats.js`, `chats/` | Clins d’œil discrets aux chats dans toute l’interface (oreilles, chats, pelotes…), aux couleurs du thème, avec un bouton pour les couper |
| `integrer.js` | Copie ces fichiers et modifie le menu, la recherche, l'anglais et « Quoi de neuf » |
| `fabriquer-installateur.py` | Refait `Lazuli-Setup.exe` à partir de l'installateur publié |
| `moteur/` | Code source C++ du moteur |

Recompiler le moteur : `moteur/build-linux.sh` (Linux ou WSL) écrit l'exe dans `lazuli/tools/curseur/`.
Sous Windows, `moteur/build.ps1` (Visual Studio) crée `moteur/CatCursor.exe`, à copier par-dessus.

À savoir :
- Base : CatCursor Native, commit `ecc08c1`. Ajouts dans `moteur/src/main.cpp` : `--quit` (fermeture propre), `--lazuli <pid>` (pas d'icône à part, se ferme avec Lazuli), compilation avec MinGW.
- Dessin du chat : `cat_rig.h`. Animations : `cat_clips.h`. Comportement : `cat_controller.h`.
- Réglages : `preferences.txt` (dossier de données de Lazuli, `curseur/`), une valeur par ligne. Même ordre dans `feat/curseur.js` et `loadPrefsFromFile`. Après une écriture, `LazuliCurseur.exe --reload` les applique sans fermer le chat ; `--preview <png> "<apparence>" [1-4]` dessine un aperçu.
- Pointeur de Windows bloqué ? `LazuliCurseur.exe --restore`.

## Testé et à faire

Testé sous Linux (Wine et Electron) : page, réglages, lancement, arrêt, fermeture si Lazuli disparaît, mise à jour 1.17.2 → 1.18.0.

- [ ] Essayer sur un vrai Windows, surtout « Caché des captures » : l'autotest échoue sur ce point sous Wine.
