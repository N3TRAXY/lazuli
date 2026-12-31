#!/bin/sh
# Compile le moteur pour Windows depuis Linux / WSL (paquet g++-mingw-w64-x86-64).
set -e
cd "$(dirname "$0")"; mkdir -p build
x86_64-w64-mingw32-windres -I src src/resource.rc -o build/res.o
x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -ffast-math -municode -mwindows -DUNICODE -D_UNICODE -DNDEBUG -static -s \
  src/main.cpp build/res.o -o ../lazuli/tools/curseur/LazuliCurseur.exe \
  -lgdi32 -luser32 -lshell32 -lole32 -luuid -ldwmapi -luxtheme -ladvapi32 -lwinhttp -limm32 -lwinmm -lpsapi
