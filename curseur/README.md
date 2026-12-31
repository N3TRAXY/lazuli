# Curseur chat pour Lazuli

Le chat animé de la vidéo TikTok. C'est [CatCursor Native](https://github.com/Nemo-TuTu/CatCursor-Native) (licence MIT), piloté depuis Lazuli.

## L'installer dans Lazuli

1. Sur GitHub, branche `claude/funny-gates-9s4ucn` : **Code › Download ZIP**, puis extraire tout.
2. Double-clic sur `curseur/installer.bat`. Il vise `Bureau\PC-DASHBOARD` s'il existe, sinon la version installée.
   Autre emplacement : glisser le dossier de Lazuli sur `installer.bat`.
3. Quitter Lazuli (clic droit près de l'horloge › Quitter), le relancer.
4. Réglages › Lazuli › Autres › **Curseur chat**.

Pour l'enlever : éteindre le chat, puis `installer.bat --retirer`.
Dans la version installée (sans PC-DASHBOARD), une mise à jour de Lazuli efface l'ajout : relancer `installer.bat`.

## Reprendre le projet

```
git clone -b claude/funny-gates-9s4ucn https://github.com/N3TRAXY/lazuli
```

Ouvrir ce dossier avec Claude Code et dire par exemple : « lis curseur/README.md et continue ».

| Dossier | Rôle |
| --- | --- |
| `lazuli/` | Fichiers copiés tels quels dans Lazuli, aux mêmes chemins |
| `lazuli/feat/curseur.js` | Lance, arrête et règle le chat (`curseurGet`, `curseurSet`) |
| `lazuli/ui/reglages/curseur.js` | La carte dans les réglages |
| `lazuli/tools/curseur/LazuliCurseur.exe` | Le moteur compilé |
| `moteur/` | Code source C++ du moteur |
| `installer.js`, `installer.bat` | Copie les fichiers et ajoute une ligne dans `ui/index.html` (copie d'avant : `index.html.avant-curseur`) |

Recompiler le moteur : `moteur/build-linux.sh` (Linux ou WSL) écrit directement l'exe dans `lazuli/tools/curseur/`.
Sous Windows, `moteur/build.ps1` (Visual Studio) crée `moteur/CatCursor.exe`, à copier par-dessus `LazuliCurseur.exe`.

À savoir :
- Base : CatCursor Native, commit `ecc08c1`. Changements dans `moteur/src/main.cpp` : option `--quit` et compilation avec MinGW.
- Dessin du chat : `cat_rig.h`. Animations : `cat_clips.h`. Comportement : `cat_controller.h`.
- Les réglages sont dans `preferences.txt` (dossier de données de Lazuli, `curseur/`), une valeur par ligne. L'ordre doit rester le même dans `feat/curseur.js` et dans `loadPrefsFromFile`.
- Le pointeur de Windows reste bloqué ? `LazuliCurseur.exe --restore`.

## Testé et à faire

Testé sous Linux (Wine et Electron) avec le code de Lazuli 1.17.2 : lancement, réglages, arrêt, installation, retrait.

- [ ] Essayer sur un vrai Windows, surtout « Caché des captures » : l'autotest échoue sur ce point sous Wine.
- [ ] Traduire en français le menu du chat près de l'horloge (anglais pour l'instant, `moteur/src/tray_menu.h`).
- [ ] Ajouter les textes de la carte à `ui/langue-en.js`.
- [ ] Publier dans une version de Lazuli : les fichiers doivent d'abord être dans `PC-DASHBOARD`.
