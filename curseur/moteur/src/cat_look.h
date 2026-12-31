// Ajout Lazuli : apparence libre du chat (couleurs, motif, race, accessoires).
// Une seule ligne de preferences.txt (la 16e) : motif fur m1 m2 oeil oeilG coussinets oreilles queue poil pattes chapeau cou lunettes accessoire pelote yeux ébouriffé
#pragma once

#include "canvas2d.h"
#include <cstdio>
#include <sstream>
#include <string>

namespace cat {

enum LookPattern { PAT_SOLID = 0, PAT_TABBY = 1, PAT_CALICO = 2, PAT_TABBY_WHITE = 3, PAT_POINT = 4, PAT_TUXEDO = 5, PAT_SPOTTED = 6, PAT_VAN = 7, PAT_STAR = 8, PAT_COUNT };

struct CatLook {
    int pattern = PAT_SOLID;
    uint32_t fur = 0x050505, m1 = 0x000000, m2 = 0x000000, eyeR = 0xEAB73C, eyeL = 0xEAB73C, pad = 0xEC93A8;
    int ears = 0;    // 0 normales, 1 grandes, 2 petites, 3 pliées, 4 recourbées
    int tail = 0;    // 0 normale, 1 touffue, 2 courte, 3 fine
    int coat = 20;   // longueur du poil, 0 à 100 : 0 ras, 20 court (chat d'origine), 100 boule de poils
    int legs = 0;    // 0 normales, 1 courtes
    int hat = 0;     // 1 nœud, 2 couronne, 3 fête, 4 sorcier, 5 Noël, 6 fleur, 7 auréole, 8 haut-de-forme, 9 béret, 10 cornes, 11 antennes
    int neck = 0;    // 1 grelot, 2 nœud papillon, 3 écharpe, 4 gros nœud étoilé
    int glasses = 0; // 1 rondes, 2 soleil
    uint32_t accent = 0xE5484D, yarn = 0xE9B53A;
    int eyes = 0;    // 0 normaux, 1 gros yeux noirs étoilés
    int mess = 0;    // poil ébouriffé, 0 à 100 : mèches qui dépassent

    double fluff() const { return coat > 20 ? (coat - 20) / 80.0 : 0.0; } // 0 à 1 au-delà du poil court
    double messy() const { return mess / 100.0; }
    double bulk() const { return coat < 20 ? 0.88 + 0.006 * coat : 1.0 + 0.42 * fluff(); }

    // Tout ou rien : une ligne abîmée laisse l'apparence d'avant.
    bool parse(const std::string& line) {
        std::istringstream f(line);
        CatLook n;
        auto num = [&](int& v, int max) { return static_cast<bool>(f >> std::dec >> v) && v >= 0 && v <= max; };
        auto hex = [&](uint32_t& v) { return static_cast<bool>(f >> std::hex >> v) && v <= 0xFFFFFF; };
        if (!(num(n.pattern, PAT_COUNT - 1) && hex(n.fur) && hex(n.m1) && hex(n.m2) && hex(n.eyeR) && hex(n.eyeL) && hex(n.pad) &&
              num(n.ears, 4) && num(n.tail, 3) && num(n.coat, 100) && num(n.legs, 1) &&
              num(n.hat, 11) && num(n.neck, 4) && num(n.glasses, 2) && hex(n.accent) && hex(n.yarn) && num(n.eyes, 1) && num(n.mess, 100))) return false;
        *this = n;
        return true;
    }
    std::string str() const {
        char b[200];
        std::snprintf(b, sizeof b, "%d %06x %06x %06x %06x %06x %06x %d %d %d %d %d %d %d %06x %06x %d %d", pattern, fur, m1, m2, eyeR, eyeL, pad,
                      ears, tail, coat, legs, hat, neck, glasses, accent, yarn, eyes, mess);
        return b;
    }
};

inline CatLook g_look; // une seule apparence par processus

inline double lum(RGBA c) { return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b; }
// f < 0 : vers le noir, f > 0 : vers le blanc
inline RGBA shade(RGBA c, double f) {
    double t = f < 0 ? 0.0 : 255.0, a = f < 0 ? -f : f;
    auto m = [&](uint8_t v) { return static_cast<uint8_t>(std::lround(v + (t - v) * a)); };
    return RGBA{m(c.r), m(c.g), m(c.b), c.a};
}

} // namespace cat
