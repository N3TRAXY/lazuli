@echo off
chcp 65001 >nul
rem Ajoute le curseur chat a Lazuli. Glisser un dossier dessus = installer dans ce dossier. "installer.bat --retirer" = enlever.
setlocal
set "ELECTRON_RUN_AS_NODE=1"
set "LZ=%LOCALAPPDATA%\Programs\Lazuli\Lazuli.exe"
if not exist "%LZ%" set "LZ=%ProgramFiles%\Lazuli\Lazuli.exe"
if not exist "%LZ%" set "LZ=node"
"%LZ%" "%~dp0installer.js" %* 2>&1 | findstr "^"
pause
