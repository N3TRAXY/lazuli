#pragma once

#include "canvas2d.h"
#include "cat_pose.h"
#include "cat_look.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace cat {

enum class CatCoat {
    Black = 0,
    Orange = 1,
    Calico = 2,
    Jianzhou = 3,
    Custom = 4 // Ajout Lazuli : dessiné d'après g_look (cat_look.h)
};

struct CoatPalette {
    RGBA fur, rim, eye, lid, mouth, stripe, pad;
    bool hasPupil;
    RGBA pupil;
    bool hasStripe;
    uint8_t spin0[3], spin1[3];
    // Ajout Lazuli : couleurs des taches, réglables pour une robe libre
    RGBA patch1 = RGBA::fromHex(0xEE8E35), patch2 = RGBA::fromHex(0x231F1E), tabby = RGBA::fromHex(0xA38B73), eyeL = eye;
    double eyeW = 1.0;
};

// Exact port of CatRig from Resources/cat.js (3D IK + metaball SDF + marching squares
// + shadow + orange tabby stripes + face decals + rim highlights + all FX).
// Uses persistent scratch buffers so steady-state frame rendering does ZERO heap allocations.
class CatRig {
public:
    static constexpr double ELEV = 22.0 * DEG;
    static constexpr double SE = 0.3746065934159120; // sin(22 deg)
    static constexpr double CE = 0.9271838545667874; // cos(22 deg)

    struct DrawOpts {
        double x = 0;
        double y = 0;
        double scale = 1.0;
        CatCoat coat = CatCoat::Black;
        bool hasView = false;
        double view[4] = {0, 0, 0, 0};
        bool shadow = true;
        bool outline = true;
        bool rim = true;
        bool fx = true;
        bool showPawPads = true;    // user toggleable 3D pink paw pads
        double clipNoteAlpha = 0.0; // >0: cat holds a tiny sticker paper note in mouth (Ctrl+C)
        double clipNoteToss = 0.0;  // 0..1: tossing note forward on Ctrl+V paste
    };

    CatRig() {
        for (int i = 0; i < L_ANG; ++i) {
            cosTbl_[i] = std::cos(static_cast<double>(i) / L_ANG * TAU);
            sinTbl_[i] = std::sin(static_cast<double>(i) / L_ANG * TAU);
            cosTblF_[i] = static_cast<float>(cosTbl_[i]);
            sinTblF_[i] = static_cast<float>(sinTbl_[i]);
        }
    }

    void draw(Canvas2D& ctx, const CatPose& pose, const DrawOpts& opts) {
        CatPose Q = pose;
        if (opts.coat == CatCoat::Custom && g_look.legs == 1) { // pattes courtes : le corps descend, les pieds ne bougent pas
            double d = 9.0 * smooth(std::min(Q.pelvis.y, Q.chest.y), 12.0, 24.0);
            Q.pelvis.y -= d; Q.chest.y -= d; Q.head.y -= d;
        }
        custom_ = (opts.coat == CatCoat::Custom);
        const CoatPalette pal = custom_ ? customPalette()
                               : (opts.coat == CatCoat::Orange) ? ORANGE_PAL
                               : (opts.coat == CatCoat::Calico) ? CALICO_PAL
                               : (opts.coat == CatCoat::Jianzhou) ? JIANZHOU_PAL
                                                                : BLACK_PAL;
        const CatCoat coat = !custom_ ? opts.coat : (g_look.pattern == PAT_TABBY_WHITE ? CatCoat::Jianzhou : opts.coat);
        double J = opts.scale;
        double G = J * std::max(1.0, ctx.getTransformScale());
        bool hi = (G > 3.0);
        int angStep = hi ? 1 : 2;

        SolvedRig rig = solvePose(Q, coat);
        buildAccessories(rig, Q);
        buildEllipsoids(rig, Q, false);

        ctx.save();
        ctx.translate(opts.x, opts.y);
        ctx.scale(J, J);

        if (opts.shadow) drawShadow(ctx, Q, hi);
        if (opts.fx) drawFx(ctx, Q, rig, -1, false, nullptr);

        if (hi) buildEllipsoids(rig, Q, true);
        precomputeSupport(angStep);
        buildSDF(G, angStep, rig, Q);

        if (opts.outline) {
            ctx.setFillStyle(COL_STICKER);
            marchingSquares(xA_.data(), OUTLINE_ISO, 6, nullptr);
            traceContours(ctx);
            ctx.fill();
            outlineAccessories(ctx);
        }
        fillAccessories(ctx, true);

        ctx.setFillStyle(pal.fur);
        marchingSquares(xA_.data(), 0.0, 1, nullptr);
        traceContours(ctx);
        ctx.fill();

        if (pal.hasStripe) {
            ctx.save();
            ctx.clip();
            drawStripes(ctx, rig, Q, pal, hi);
            ctx.restore();
        } else if (opts.coat == CatCoat::Calico || opts.coat == CatCoat::Jianzhou || (custom_ && g_look.pattern != PAT_SOLID && g_look.pattern != PAT_STAR)) {
            ctx.save();
            ctx.clip();
            drawPatchedCoat(ctx, rig, pal, hi);
            ctx.restore();
        }

        if (custom_) drawNeck(ctx, rig);
        drawFace(ctx, rig, Q, pal, G, hi);
        if (opts.showPawPads) drawPawPads(ctx, rig, Q, pal);
        if (opts.rim) drawRim(ctx, G, rig, pal);
        if (custom_) { drawGlasses(ctx, rig, hi); fillAccessories(ctx, false); }
        if (opts.clipNoteAlpha > 0.01) drawClipNote(ctx, rig, Q, opts.clipNoteAlpha, opts.clipNoteToss);

        if (opts.fx) {
            double localView[4];
            if (opts.hasView) {
                localView[0] = (opts.view[0] - opts.x) / J;
                localView[1] = (opts.view[1] - opts.y) / J;
                localView[2] = (opts.view[2] - opts.x) / J;
                localView[3] = (opts.view[3] - opts.y) / J;
            }
            drawFx(ctx, Q, rig, +1, opts.hasView, opts.hasView ? localView : nullptr);
        }

        ctx.restore();
    }

    // Dainty soft-pink blossom pawprint (梅花爪印) with crisp separated beans that read clearly
    // on both light and dark screens. Drawn at full internal alpha; callers fade via window alpha.
    static void drawPawprint(Canvas2D& ctx, double cx, double cy, double angle, double scale) {
        double r = 6.8 * std::clamp(scale, 0.45, 1.45);
        ctx.save();
        ctx.translate(cx, cy);
        ctx.rotate(angle);
        ctx.scale(1.0, 0.88); // subtle isometric ground foreshortening matching the cat's 22 deg view

        auto traceMainPad = [&]() {
            double rx = 0.54 * r;
            double ry = 0.42 * r;
            double oy = 0.32 * r;
            ctx.beginPath();
            ctx.moveTo(0.0, oy - ry * 0.92);
            ctx.bezierCurveTo( rx * 0.72, oy - ry * 0.90,  rx * 1.15, oy - ry * 0.05,  rx * 0.88, oy + ry * 0.62);
            ctx.bezierCurveTo( rx * 0.62, oy + ry * 1.14,  rx * 0.18, oy + ry * 0.92,  0.0,       oy + ry * 0.70);
            ctx.bezierCurveTo(-rx * 0.18, oy + ry * 0.92, -rx * 0.62, oy + ry * 1.14, -rx * 0.88, oy + ry * 0.62);
            ctx.bezierCurveTo(-rx * 1.15, oy - ry * 0.05, -rx * 0.72, oy - ry * 0.90,  0.0,       oy - ry * 0.92);
            ctx.closePath();
        };

        struct ToeSpec { double x, y, rx, ry, rot; };
        const ToeSpec toes[4] = {
            {-0.70 * r, -0.14 * r, 0.20 * r, 0.26 * r, -0.44},
            {-0.26 * r, -0.58 * r, 0.21 * r, 0.28 * r, -0.14},
            { 0.26 * r, -0.58 * r, 0.21 * r, 0.28 * r,  0.14},
            { 0.70 * r, -0.14 * r, 0.20 * r, 0.26 * r,  0.44},
        };

        // Crisp luminous sakura pink beans (zero muddy halo so toes stay cleanly separated on dark & light screens!)
        ctx.setFillStyle(RGBA::fromHex(0xF79BB0));
        traceMainPad();
        ctx.fill();
        for (const auto& t : toes) {
            ctx.beginPath();
            ctx.ellipse(t.x, t.y, t.rx, t.ry, t.rot, 0.0, TAU);
            ctx.fill();
        }

        // Gentle warm-rose center tint on the main cushion for soft plush depth
        ctx.setFillStyle(RGBA::fromFloatAlpha(228, 124, 150, 0.34));
        ctx.beginPath();
        ctx.ellipse(0.0, 0.38 * r, 0.28 * r, 0.19 * r, 0.0, 0.0, TAU);
        ctx.fill();

        ctx.restore();
    }

private:
    struct Vec3 {
        double x = 0, y = 0, z = 0;
    };

    struct Proj2 {
        double x = 0, y = 0, depth = 0;
    };


    static inline bool custom_ = false; // la robe libre est en cours de dessin

    static constexpr RGBA COL_INK     = RGBA::fromHex(0x050505);
    static constexpr RGBA COL_STICKER = RGBA::fromHex(0xF6F6F3);
    static constexpr RGBA COL_RIM_BLK = RGBA::fromHex(0x414141);
    static constexpr RGBA COL_AMBER   = RGBA::fromHex(0xEAB73C);
    static constexpr RGBA COL_GREY    = RGBA::fromHex(0x8D8D8D);

    static constexpr CoatPalette BLACK_PAL = {
        RGBA::fromHex(0x050505), RGBA::fromHex(0x414141),
        RGBA::fromHex(0xEAB73C), RGBA::fromHex(0xEAB73C),
        RGBA::fromHex(0xA32A38), RGBA::fromHex(0x000000),
        RGBA::fromHex(0xEC93A8), // warm dusty-rose beans on pitch-black fur
        false, RGBA::fromHex(0x000000), false,
        {255, 255, 255}, {62, 62, 62}
    };
    static constexpr CoatPalette ORANGE_PAL = {
        RGBA::fromHex(0xEE8E35), RGBA::fromHex(0xB4520F),
        RGBA::fromHex(0xFFF3D6), RGBA::fromHex(0x4A1F06),
        RGBA::fromHex(0x6B1420), RGBA::fromHex(0xC55F14),
        RGBA::fromHex(0xFFD0DC), // bright pastel sakura-pink beans that pop cleanly on warm orange fur!
        true, RGBA::fromHex(0x1D0D04), true,
        {255, 255, 255}, {190, 92, 20}
    };
    static constexpr CoatPalette CALICO_PAL = {
        RGBA::fromHex(0xEBE5D9), RGBA::fromHex(0xABA193),
        RGBA::fromHex(0xEAB73C), RGBA::fromHex(0x3B281C),
        RGBA::fromHex(0x7A1E2A), RGBA::fromHex(0xEE8E35),
        RGBA::fromHex(0xF48FA6), // crisp sakura-pink beans on creamy-white mittens
        true, RGBA::fromHex(0x1D0D04), false,
        {255, 255, 255}, {140, 102, 68}
    };

    static constexpr CoatPalette JIANZHOU_PAL = {
        RGBA::fromHex(0xEBE5D9), RGBA::fromHex(0x9B8D7E),
        RGBA::fromHex(0xC9D97A), RGBA::fromHex(0x382A21),
        RGBA::fromHex(0x7A1E2A), RGBA::fromHex(0x4C3A2E),
        RGBA::fromHex(0xF48FA6), // crisp sakura-pink beans on creamy-white mittens
        true, RGBA::fromHex(0x1D1612), false,
        {255, 255, 255}, {122, 100, 82}
    };
    static constexpr double HEAD_SCALE = 0.8;
    static constexpr double HEAD_PULL = 0.85;
    static constexpr double SKULL[3] = {26.0, 20.0, 21.5};
    static constexpr double THIGH = 11.5, SHIN = 11.0, UPPER = 10.5, FORE = 10.5;
    static constexpr int TAIL_N = 12;
    static constexpr double TAIL_LEN = 52.0, TAIL_R0 = 4.5, TAIL_R1 = 1.7;
    static constexpr double OUTLINE_ISO = 3.1;
    static constexpr double EYE_AZ = 0.485, EYE_EL = 0.12, EYE_R = 5.6, EYE_W = 1.5;
    static constexpr double SPIN_EL = 0.99, SPIN_R = 7.4, SPOKE_L = 5.4, SPOKE_W = 3.5;
    static constexpr double EAR_MELT = 2.0;

    static constexpr int PART_BODY = 0;
    // 1..4 = legs FL, FR, BL, BR
    static constexpr int PART_TAIL = 5;
    static constexpr int PART_SKULL = 6;
    static constexpr int PART_EARL = 7;
    static constexpr int PART_EARR = 8;

    static constexpr int MAX_ELL = 150;
    static constexpr int L_ANG = 48;
    static constexpr double SDF_PAD = 7.0;
    static constexpr float SDF_INF = 30.0f;

    static inline double clamp(double o, double lo, double hi) { return o < lo ? lo : (o > hi ? hi : o); }
    static inline double smooth(double o, double lo, double hi) {
        double t = clamp((o - lo) / (hi - lo), 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }
    static inline double mix(double a, double b, double t) { return a + (b - a) * t; }
    static inline Vec3 add(Vec3 a, Vec3 b, double s = 1.0) { return {a.x + b.x * s, a.y + b.y * s, a.z + b.z * s}; }
    static inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    static inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static inline double vlen(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
    static inline Vec3 nrm(Vec3 a, Vec3 fallback = {0, 0, 1}) {
        double l = vlen(a);
        return l > 1e-6 ? Vec3{a.x / l, a.y / l, a.z / l} : fallback;
    }
    static inline Vec3 lerpV(Vec3 a, Vec3 b, double t) { return {mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t)}; }
    static inline Vec3 cross(Vec3 a, Vec3 b) {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }
    static inline Vec3 bez(Vec3 a, Vec3 b, Vec3 c, double t) {
        double u = 1.0 - t, u2 = u * u, uv = 2.0 * u * t, t2 = t * t;
        return {a.x * u2 + b.x * uv + c.x * t2, a.y * u2 + b.y * uv + c.y * t2, a.z * u2 + b.z * uv + c.z * t2};
    }
    static inline Vec3 rotAxis(Vec3 v, Vec3 axis, double ang) {
        double c = std::cos(ang), s = std::sin(ang);
        double d = dot(v, axis) * (1.0 - c);
        Vec3 k = cross(axis, v);
        return {v.x * c + k.x * s + axis.x * d, v.y * c + k.y * s + axis.y * d, v.z * c + k.z * s + axis.z * d};
    }
    static inline Proj2 project(Vec3 o) {
        return {o.x, o.z * SE - o.y * CE, o.z * CE + o.y * SE};
    }

    struct RootFrame {
        double lift = 0, kx = 1, sq = 1, pivotY = 0;
        double ox = 0, oy = 0, oz = 0;
        double cy = 1, sy = 0, cp = 1, sp = 0, cr = 1, sr = 0;

        Vec3 rot(double p, double T, double R) const {
            double iA = p * cr - T * sr;
            double W = p * sr + T * cr;
            double b = W * cp - R * sp;
            double qA = W * sp + R * cp;
            return {iA * cy + qA * sy, b, -iA * sy + qA * cy};
        }
        Vec3 dir(Vec3 p) const { return rot(p.x, p.y, p.z); }
        Vec3 vec(Vec3 p) const { return rot(p.x * kx, p.y * sq, p.z * kx); }
        Vec3 pt(Vec3 p) const {
            Vec3 T = rot(p.x * kx, p.y * sq - pivotY, p.z * kx);
            return {T.x + ox, T.y + pivotY + oy + lift, T.z + oz};
        }
    };

    struct SolvedLeg {
        Vec3 hip, knee, paw, foot, toe, dir;
        double side = 1.0;
        bool front = false;
    };

    struct SolvedRig {
        bool jianzhou = false;
        RootFrame F;
        Vec3 root, pelvis, spine, chest, neck, head, mid, neckCtl, back;
        Vec3 hx, hy, hz;
        Vec3 earLTip, earRTip;
        SolvedLeg legs[4]; // FL, FR, BL, BR
        Vec3 tail[TAIL_N + 1];
        double up = 0, sl = 0;
        int chestAt = 0;

        Vec3 hp(double x, double y, double z) const {
            return {head.x + hx.x * x + hy.x * y + hz.x * z,
                    head.y + hx.y * x + hy.y * y + hz.y * z,
                    head.z + hx.z * x + hy.z * y + hz.z * z};
        }
        static double tailR(double i) {
            double r = mix(TAIL_R0, TAIL_R1, std::pow(i / TAIL_N, 0.9));
            if (!custom_) return r;
            { // poil long : queue en plumeau, ronde au bout
                double t = clamp(i / TAIL_N, 0.0, 1.0), gros = g_look.tail == 1 ? 4.2 : (g_look.tail == 2 ? 3.5 : 8.0);
                r += gros * g_look.fluff() * std::sin(PI * std::pow(0.04 + 0.80 * t, 1.25));
            }
            switch (g_look.tail) {
                case 1: return r + 4.6 * std::sin(PI * clamp(std::pow(i / TAIL_N, 0.85), 0.0, 1.0)) + 1.6 * i / TAIL_N;
                case 2: return mix(TAIL_R0, 3.4, i / TAIL_N);
                case 3: return r * 0.72;
                default: return r;
            }
        }
    };

    struct EarSlice {
        double x, y, z, hw, th, a, b;
    };

    static EarSlice earSample(double side, const CatPose::Ear& ear, double y) {
        auto curve = [](double o, double Q, double p) {
            return Q * std::pow(1.0 - std::pow(1.0 - std::min(o / 34.0, 1.0), p), 0.86);
        };
        double fo = 1.0 + curve(y, 10.4, 1.9);
        double fi = 1.0 + curve(y, 12.5, 1.6);
        double th = 1.0 + curve(y, 9.5, 1.5);
        double J = smooth(-y, -34.0, -10.0);
        double G = 15.5 + (fo - fi) * 0.5;
        double X = 41.0 - y;
        double A = -2.5 + 0.06 * y;
        if (custom_ && g_look.ears) {
            double u = std::max(0.0, 25.0 - y) / 25.0; // 0 à la base, 1 à la pointe
            switch (g_look.ears) {
                case 1: X = 16.0 + (X - 16.0) * 1.28; fo *= 1.22; fi *= 1.22; G += 1.0 + 3.0 * u; break;
                case 2: X = 16.0 + (X - 16.0) * 0.62; fo *= 0.86; fi *= 0.86; G += 1.5; break;
                case 3: X = 15.5 + (X - 16.0) * 0.50; fo *= 0.96; fi *= 0.96; A += 8.0 * u; G += 2.0 * u; break;
                default: X = 16.0 + (X - 16.0) * 0.84; A -= 9.0 * u * u; G += 5.0 * u * u; break;
            }
        }
        const double e = 15.0, a = 13.0, c = -2.0;
        double h = -ear.pitch * J;
        double p = -ear.splay * J;
        double T = G - e, R = X - a, iA = A - c;
        double W = R * std::cos(h) - iA * std::sin(h);
        iA = R * std::sin(h) + iA * std::cos(h);
        R = W;
        W = T * std::cos(p) - R * std::sin(p);
        R = T * std::sin(p) + R * std::cos(p);
        T = W;
        return {side * (e + T), a + R, c + iA, (fo + fi) * 0.5, th, h, side * p};
    }

    static std::pair<Vec3, Vec3> solveTwoBoneIK(Vec3 hip, Vec3 target, double l1, double l2, Vec3 bend) {
        Vec3 G = sub(target, hip);
        double X = vlen(G);
        double A = (l1 + l2) * 0.985;
        Vec3 paw = target;
        if (X > A) {
            double R = std::min(X / A, 1.7);
            l1 *= R; l2 *= R;
            if (X > A * 1.7) {
                paw = add(hip, G, A * 1.7 / X);
                G = sub(paw, hip);
                X = A * 1.7;
            }
        }
        Vec3 a = nrm(G, {0, -1, 0});
        double c = std::max(X, std::fabs(l1 - l2) + 0.5);
        Vec3 h = add(bend, a, -dot(bend, a));
        if (vlen(h) < 0.05) h = add({0, 1, 0}, a, -a.y);
        h = nrm(h, {0, 1, 0});
        double p = clamp((l1 * l1 - l2 * l2 + c * c) / (2.0 * c), -l1, l1);
        double T = std::sqrt(std::max(0.0, l1 * l1 - p * p));
        return {add(add(hip, a, p), h, T), paw};
    }

    SolvedRig solvePose(const CatPose& Q, CatCoat coat) const {
        SolvedRig res;
        res.jianzhou = (coat == CatCoat::Jianzhou);
        RootFrame y;
        y.sq = clamp(Q.root.squash, 0.4, 2.0);
        y.kx = 1.0 / std::sqrt(y.sq);
        y.pivotY = Q.root.pivotY;
        y.ox = Q.root.x; y.oy = Q.root.y; y.oz = Q.root.z;
        y.cy = std::cos(Q.root.yaw); y.sy = std::sin(Q.root.yaw);
        y.cp = std::cos(Q.root.pitch); y.sp = std::sin(Q.root.pitch);
        y.cr = std::cos(Q.root.roll); y.sr = std::sin(Q.root.roll);

        Vec3 F{Q.pelvis.x, Q.pelvis.y, Q.pelvis.z};
        Vec3 J{Q.chest.x, Q.chest.y, Q.chest.z};
        Vec3 G = sub(J, F);
        Vec3 X = nrm(G);
        double A = vlen(G);
        double e = smooth(X.y, 0.05, 0.85);
        Vec3 a = nrm({G.x, 0.0, std::max(G.z, -6.0) + 9.0 + 6.0 * e});
        Vec3 c{a.z, 0.0, -a.x};

        auto hipOff = [&](Vec3 base, double side, double sq, double Vq, double Mq, double roll) {
            double cs = std::cos(roll), sn = std::sin(roll);
            double cV = side * sq, UV = -Vq;
            double dV = cV * cs - UV * sn;
            double GV = cV * sn + UV * cs;
            return add(add({base.x, base.y + GV, base.z}, c, dV), a, Mq);
        };

        Vec3 p{-a.x * e, 1.0 - e, -a.z * e};
        p = nrm(add(p, X, -dot(p, X)), {0, 1, 0});
        double T = clamp(1.5 + (28.0 - A) * 0.35, -2.0, 7.0) + Q.spineBend;
        Vec3 R = add(lerpV(F, J, 0.5), p, T);
        double iA = 8.0 - std::min(y.pt(F).y - Q.root.y, y.pt(J).y - Q.root.y);
        y.lift = std::max(0.0, iA);

        const auto& W = Q.head;
        double hb = std::cos(W.yaw), hqA = std::sin(W.yaw);
        double hi = std::cos(W.pitch), hI = std::sin(W.pitch);
        double hE = std::cos(W.roll), hS = std::sin(W.roll);
        auto headRot = [&](double x, double yy, double z) -> Vec3 {
            double Vq = x * hE - yy * hS;
            double Mq = x * hS + yy * hE;
            double Jq = Mq * hi - z * hI;
            double sV = Mq * hI + z * hi;
            return {Vq * hb + sV * hqA, Jq, -Vq * hqA + sV * hb};
        };
        Vec3 D = y.vec(headRot(HEAD_SCALE, 0, 0));
        Vec3 u = y.vec(headRot(0, HEAD_SCALE, 0));
        Vec3 k = y.vec(headRot(0, 0, HEAD_SCALE));
        Vec3 f = y.pt(lerpV(J, {W.x, W.y, W.z}, HEAD_PULL));
        double BA = std::sqrt((D.y * SKULL[0]) * (D.y * SKULL[0]) +
                              (u.y * SKULL[1]) * (u.y * SKULL[1]) +
                              (k.y * SKULL[2]) * (k.y * SKULL[2]));
        f.y += std::max(0.0, BA - (f.y - Q.root.y));

        res.F = y;
        res.root = {Q.root.x, Q.root.y, Q.root.z};
        res.pelvis = y.pt(F);
        res.chest = y.pt(J);
        res.spine = y.pt(lerpV(lerpV(F, J, 0.5), R, 0.5));
        res.mid = y.pt(R);
        Vec3 Dq = add(J, X, 6.0);
        res.neckCtl = y.pt(Dq);
        res.neck = lerpV(res.neckCtl, f, 0.45);
        res.head = f;
        res.hx = D; res.hy = u; res.hz = k;
        res.back = y.dir(p);
        res.up = e;
        res.sl = A;

        // Legs
        for (int idx = 0; idx < 4; ++idx) {
            bool isFront = idx < 2;
            double side = (idx % 2 == 0) ? 1.0 : -1.0;
            const auto& Vq = Q.leg(idx);
            Vec3 Mq = isFront
                ? hipOff(J, side, 8.6, 5.0 + 1.0 * e, 1.0 + 9.5 * e, Q.chest.roll)
                : hipOff(F, side, 9.2 + 2.0 * e, 5.0 - 4.0 * e, 2.5 * e, Q.pelvis.roll);
            double Jq = smooth(Vq.y, 4.0, 16.0);
            double sV = clamp(Vq.curl, 0.0, 1.0);
            Vec3 CV = nrm(add({0.1 * side, 0.0, 1.0}, a, 0.6));
            Vec3 cV{Vq.x, Vq.y + 4.6, Vq.z};
            Vec3 UV = nrm(sub(cV, Mq), {0, -1, 0});
            Vec3 dV = cross(UV, c);
            double GV = isFront ? -1.0 : 1.0;
            double uc = dot(UV, c);
            Vec3 FV = add(add({dV.x * GV, dV.y * GV, dV.z * GV},
                              isFront ? Vec3{0, 1, 0} : a, 0.7 * GV * uc * uc),
                          c, 0.28 * side);
            auto [knee, paw] = isFront
                ? solveTwoBoneIK(Mq, cV, UPPER, FORE, FV)
                : solveTwoBoneIK(Mq, cV, THIGH, SHIN, FV);
            Vec3 LV = nrm(add(nrm(sub(paw, knee), {0, -1, 0}), a, isFront ? 0.9 : 0.0));
            Vec3 fV = nrm(lerpV(CV, LV, Jq * 0.85), CV);
            fV = nrm(lerpV(fV, {0, -1, -0.25}, sV * 0.8), CV);
            Vec3 TV = add(paw, fV, 1.8);
            TV.y -= 0.2;
            res.legs[idx] = {y.pt(Mq), y.pt(knee), y.pt(paw), y.pt(TV), y.pt(add(TV, fV, 6.5)), fV, side, isFront};
        }

        // Tail (12 segments + ground collision)
        const auto& O = Q.tail;
        double aA = TAIL_LEN / TAIL_N * (custom_ && g_look.tail == 2 ? 0.30 : 1.0);
        Vec3 MA{-a.x * std::cos(O.lift), std::sin(O.lift), -a.z * std::cos(O.lift)};
        Vec3 tx{a.x * std::sin(O.lift), std::cos(O.lift), a.z * std::sin(O.lift)};
        MA = rotAxis(MA, {0, 1, 0}, -O.side);
        tx = rotAxis(tx, {0, 1, 0}, -O.side);
        Vec3 gA = add(add(add(F, X, -9.0 - 1.0 * e), a, -3.0 - 7.0 * e), p, 3.0 * (1.0 - e));
        MA = y.dir(MA);
        tx = y.dir(tx);
        res.tail[0] = y.pt(gA);
        double NA = Q.root.y;
        double Cq = clamp(O.ground, 0.0, 1.0);
        if (Cq > 0.0) {
            res.tail[0].y = std::max(res.tail[0].y, mix(res.tail[0].y, NA + SolvedRig::tailR(0), Cq));
        }
        double sA = 0.0;
        double dAx = 0.0, dAz = 1.0;
        {
            Vec3 Yq = y.dir(rotAxis({-a.x, 0.0, -a.z}, {0, 1, 0}, -O.side));
            double CA = std::hypot(Yq.x, Yq.z);
            if (CA > 0.05) { dAx = Yq.x / CA; dAz = Yq.z / CA; }
        }
        for (int i = 1; i <= TAIL_N; ++i) {
            Vec3 CA = cross(tx, MA);
            double sq = static_cast<double>(i) / TAIL_N;
            double Vq = O.wave * std::sin(O.phase - 3.6 * sq) * (0.15 + 0.85 * sq);
            double Mq = O.curlSide / TAIL_N + (Vq - sA);
            double Jq = O.curlUp / TAIL_N;
            sA = Vq;
            Vec3 sV = nrm(add(MA, CA, -std::tan(clamp(Mq, -1.2, 1.2))));
            Vec3 CV = add({sV.x * std::cos(Jq), sV.y * std::cos(Jq), sV.z * std::cos(Jq)}, tx, std::sin(Jq));
            tx = nrm(add(tx, sV, -std::sin(Jq) / std::max(0.2, std::cos(Jq))));
            MA = nrm(CV);
            tx = nrm(add(tx, MA, -dot(tx, MA)));
            Vec3 cV = res.tail[i - 1];
            Vec3 UV = add(cV, MA, aA);
            double dV = NA + SolvedRig::tailR(i);
            if (Cq > 0.0 && UV.y < dV) {
                Vec3 GV = UV, FV = tx;
                double KV = std::min(1.0, (dV - UV.y) / aA);
                double LV = mix(UV.y, dV, Cq);
                double fV = clamp(LV - cV.y, -aA, aA);
                double TV = std::sqrt(std::max(0.05, aA * aA - fV * fV));
                double ZV = std::max(0.0, 0.45 - (MA.x * dAx + MA.z * dAz));
                double zV = MA.x + dAx * ZV, WV = MA.z + dAz * ZV;
                double jV = std::hypot(zV, WV);
                if (jV > 1e-9) { zV /= jV; WV /= jV; }
                UV = {cV.x + zV * TV, LV, cV.z + WV * TV};
                MA = nrm(sub(UV, cV));
                tx = add(tx, {0, 1, 0}, 3.0 * KV * Cq);
                tx = nrm(add(tx, MA, -dot(tx, MA)), {0, 1, 0});
                if (Cq < 1.0) {
                    UV = lerpV(GV, UV, Cq);
                    MA = nrm(sub(UV, cV));
                    tx = lerpV(FV, tx, Cq);
                    tx = nrm(add(tx, MA, -dot(tx, MA)), FV);
                }
            }
            double GV = std::hypot(MA.x, MA.z);
            double FV = dAx * (1.0 - GV) + MA.x;
            double KV = dAz * (1.0 - GV) + MA.z;
            double LV = std::hypot(FV, KV);
            if (LV < 1e-9) LV = 1.0;
            dAx = FV / LV; dAz = KV / LV;
            res.tail[i] = UV;
        }

        EarSlice elTip = earSample(1.0, Q.earL, 0.0);
        EarSlice erTip = earSample(-1.0, Q.earR, 0.0);
        res.earLTip = res.hp(elTip.x, elTip.y, elTip.z);
        res.earRTip = res.hp(erTip.x, erTip.y, erTip.z);
        return res;
    }

    struct PartRange {
        int part, a, b, rim;
    };

    int pushEllipsoid(int part, Vec3 Q, double xx, double xy, double xz, double yy, double yz, double zz, bool hasFloor, double floorY) {
        int a = ellCount_++;
        if (hasFloor) {
            double E = std::sqrt(yy);
            double S = Q.y - floorY;
            if (S < E) {
                double U = std::max(0.3, S / E);
                double m = std::pow(U, -0.22);
                xy *= U * m; yz *= U * m; yy *= U * U;
                xx *= m * m; xz *= m * m; zz *= m * m;
            }
        }
        part_[a] = static_cast<uint8_t>(part);
        py3_[a] = Q.y;
        ex_[a] = Q.x;
        ey_[a] = Q.z * SE - Q.y * CE;
        ez_[a] = Q.z * CE + Q.y * SE;

        double c = xx;
        double h = xz * SE - xy * CE;
        double p = zz * SE * SE - 2.0 * yz * SE * CE + yy * CE * CE;
        double T = xz * CE + xy * SE;
        double R = zz * SE * CE + yz * (SE * SE - CE * CE) - yy * SE * CE;
        double iA = zz * CE * CE + 2.0 * yz * SE * CE + yy * SE * SE;

        cXX_[a] = c; cXY_[a] = h; cYY_[a] = p;
        double det = std::max(c * p - h * h, 1e-6);
        invXX_[a] = p / det; invXY_[a] = -h / det; invYY_[a] = c / det;
        dzX_[a] = invXX_[a] * T + invXY_[a] * R;
        dzY_[a] = invXY_[a] * T + invYY_[a] * R;
        dzVar_[a] = std::max(0.0, iA - (dzX_[a] * T + dzY_[a] * R));
        rSqSum_[a] = c + p;
        rAvg_[a] = std::sqrt((c + p) * 0.5);

        constexpr double L = 0.34, P = 0.13, EA = 34.0;
        double b = std::exp(-std::max(0.0, Q.y) / EA);
        double qA = L * b, i = P * b, I = EA * (1.0 - b);
        shX_[a] = Q.x + L * I;
        shZ_[a] = Q.z + P * I;
        shXX_[a] = xx + 2.0 * qA * xy + qA * qA * yy;
        shXZ_[a] = xz + qA * yz + i * xy + qA * i * yy;
        shZZ_[a] = zz + 2.0 * i * yz + i * i * yy;
        double mid = (shXX_[a] + shZZ_[a]) * 0.5;
        double rad = std::hypot((shXX_[a] - shZZ_[a]) * 0.5, shXZ_[a]);
        shMinR_[a] = std::sqrt(std::max(0.0, part >= PART_EARL ? mid + rad : mid - rad));
        return a;
    }

    void buildEllipsoids(SolvedRig& rig, const CatPose& Q, bool hi) {
        ellCount_ = 0;
        parts_.clear();
        const auto& J = rig.F;
        double G = rig.up;
        double X = Q.root.y;

        Vec3 A = J.vec({1, 0, 0}), e = J.vec({0, 1, 0}), a = J.vec({0, 0, 1});
        double p[6] = {
            A.x * A.x + e.x * e.x + a.x * a.x,
            A.x * A.y + e.x * e.y + a.x * a.y,
            A.x * A.z + e.x * e.z + a.x * a.z,
            A.y * A.y + e.y * e.y + a.y * a.y,
            A.y * A.z + e.y * e.z + a.y * a.z,
            A.z * A.z + e.z * e.z + a.z * a.z
        };
        auto pushSphere = [&](int part, Vec3 pos, double rad, bool hasFloor, double floorY) {
            double r2 = rad * rad;
            return pushEllipsoid(part, pos, p[0] * r2, p[1] * r2, p[2] * r2, p[3] * r2, p[4] * r2, p[5] * r2, hasFloor, floorY);
        };
        auto pushAxisEll = [&](int part, Vec3 pos, Vec3 ax, Vec3 ay, Vec3 az, double rx, double ry, double rz) {
            double nx = rx * rx, ny = ry * ry, nz = rz * rz;
            return pushEllipsoid(part, pos,
                ax.x * ax.x * nx + ay.x * ay.x * ny + az.x * az.x * nz,
                ax.x * ax.y * nx + ay.x * ay.y * ny + az.x * az.y * nz,
                ax.x * ax.z * nx + ay.x * ay.z * ny + az.x * az.z * nz,
                ax.y * ax.y * nx + ay.y * ay.y * ny + az.y * az.y * nz,
                ax.y * ax.z * nx + ay.y * ay.z * ny + az.y * az.z * nz,
                ax.z * ax.z * nx + ay.z * ay.z * ny + az.z * az.z * nz,
                false, 0.0);
        };

        // Torso & neck
        int b = ellCount_;
        double qA = clamp(std::pow(28.0 / std::max(rig.sl, 8.0), 0.25), 0.93, 1.13);
        double I = mix(14.8, 19.0, G) * qA;
        double E = mix(14.4, 19.0, G) * qA;
        double bulk = custom_ ? g_look.bulk() : 1.0;
        I *= bulk; E *= bulk;
        double S = mix(14.6, 16.4, G) * qA * bulk;
        double U = mix(10.6, 12.6, G) * bulk;
        int m = hi ? 10 : 5, D = hi ? 8 : 3;
        torso_.clear();
        for (int N = 0; N <= m; ++N) {
            double O = static_cast<double>(N) / m;
            double H = (1 - O) * (1 - O) * I + 2 * O * (1 - O) * E + O * O * S;
            pushSphere(PART_BODY, bez(rig.pelvis, rig.mid, rig.chest, O), H, true, X);
            if (custom_ && (!hi || N % 2 == 0)) torso_.push_back({bez(rig.pelvis, rig.mid, rig.chest, O), H});
        }
        for (int N = 1; N <= D; ++N) {
            double O = static_cast<double>(N) / D;
            pushSphere(PART_BODY, bez(rig.chest, rig.neckCtl, rig.head, O), mix(S, U, std::sqrt(O)), true, X);
        }
        parts_.push_back({PART_BODY, b, ellCount_ - 1, 0});
        rig.chestAt = b + m;

        // 4 Legs + feet
        for (int idx = 0; idx < 4; ++idx) {
            const auto& H = rig.legs[idx];
            Vec3 aA = lerpV(H.hip, H.front ? rig.chest : rig.pelvis, 0.22);
            b = ellCount_;
            Vec3 MA{H.knee.x * 1.7 - (H.hip.x + H.paw.x) * 0.35,
                    H.knee.y * 1.7 - (H.hip.y + H.paw.y) * 0.35,
                    H.knee.z * 1.7 - (H.hip.z + H.paw.z) * 0.35};
            double x = H.front ? 7.4 : mix(8.6, 12.0, G);
            double gA = H.front ? 6.4 : mix(7.2, 9.5, G);
            double TA = 5.1;
            if (custom_) { x *= bulk; gA *= bulk; TA *= mix(1.0, bulk, 0.5); }
            int NA = hi ? 8 : 4;
            for (int Dq = 0; Dq <= NA; ++Dq) {
                double bq = static_cast<double>(Dq) / NA;
                pushSphere(1 + idx, bez(aA, MA, H.paw, bq), (1 - bq) * (1 - bq) * x + 2 * bq * (1 - bq) * gA + bq * bq * TA, true, X);
            }
            Vec3 Cq = J.vec(H.dir);
            double K = 4.5 * 4.5, sA = 7.0 * 7.0 - K;
            Vec3 dA = nrm(cross({0, 1, 0}, H.dir), {1, 0, 0});
            Vec3 sd = J.vec(dA);
            double KA = 5.2 * 5.2 - K;
            pushEllipsoid(1 + idx, H.foot,
                p[0] * K + Cq.x * Cq.x * sA + sd.x * sd.x * KA,
                p[1] * K + Cq.x * Cq.y * sA + sd.x * sd.y * KA,
                p[2] * K + Cq.x * Cq.z * sA + sd.x * sd.z * KA,
                p[3] * K + Cq.y * Cq.y * sA + sd.y * sd.y * KA,
                p[4] * K + Cq.y * Cq.z * sA + sd.y * sd.z * KA,
                p[5] * K + Cq.z * Cq.z * sA + sd.z * sd.z * KA,
                true, X);
            parts_.push_back({1 + idx, b, ellCount_ - 1, 1});
        }

        // Tail
        b = ellCount_;
        for (int N = 0; N <= TAIL_N; ++N) {
            pushSphere(PART_TAIL, rig.tail[N], SolvedRig::tailR(N), false, 0.0);
            if (hi && N < TAIL_N) {
                Vec3 O = rig.tail[std::max(0, N - 1)];
                Vec3 H = rig.tail[N];
                Vec3 aA = rig.tail[N + 1];
                Vec3 MA = rig.tail[std::min(TAIL_N, N + 2)];
                pushSphere(PART_TAIL, {(9 * (H.x + aA.x) - O.x - MA.x) / 16.0,
                                       (9 * (H.y + aA.y) - O.y - MA.y) / 16.0,
                                       (9 * (H.z + aA.z) - O.z - MA.z) / 16.0},
                           SolvedRig::tailR(N + 0.5), false, 0.0);
            }
        }
        parts_.push_back({PART_TAIL, b, ellCount_ - 1, 1});

        // Skull
        b = ellCount_;
        const double fl = custom_ ? g_look.fluff() : 0.0; // poil long : joues rondes
        const bool fluffy = fl > 0.0;
        const double jr = mix(0.72, 1.30, fl);
        if (fluffy) pushAxisEll(PART_SKULL, rig.hp(15.5, -8.5, -1.0), rig.hx, rig.hy, rig.hz, 13.5 * jr, 10.0 * jr, 12.0 * jr);
        pushAxisEll(PART_SKULL, rig.head, rig.hx, rig.hy, rig.hz, SKULL[0], SKULL[1], SKULL[2]);
        if (fluffy) pushAxisEll(PART_SKULL, rig.hp(-15.5, -8.5, -1.0), rig.hx, rig.hy, rig.hz, 13.5 * jr, 10.0 * jr, 12.0 * jr);
        parts_.push_back({PART_SKULL, b, ellCount_ - 1, 2});

        // Ears (left & right)
        for (int ei = 0; ei < 2; ++ei) {
            int partId = ei == 0 ? PART_EARL : PART_EARR;
            double side = ei == 0 ? 1.0 : -1.0;
            const auto& ear = ei == 0 ? Q.earL : Q.earR;
            b = ellCount_;
            int MA = hi ? 12 : 6;
            for (int x = 0; x < MA; ++x) {
                double gA = static_cast<double>(x) / (MA - 1);
                double TA = 25.0 * (0.4 * gA + 0.6 * gA * gA);
                EarSlice es = earSample(side, ear, TA);
                double ca = std::cos(es.a), sa = std::sin(es.a);
                double cb = std::cos(es.b), sb = std::sin(es.b);
                auto rotE = [&](double ex, double ey, double ez) -> Vec3 {
                    double QV = ey * ca - ez * sa;
                    double hV = ey * sa + ez * ca;
                    double Yq = ex * cb - QV * sb;
                    double CA = ex * sb + QV * cb;
                    return {rig.hx.x * Yq + rig.hy.x * CA + rig.hz.x * hV,
                            rig.hx.y * Yq + rig.hy.y * CA + rig.hz.y * hV,
                            rig.hx.z * Yq + rig.hy.z * CA + rig.hz.z * hV};
                };
                pushAxisEll(partId, rig.hp(es.x, es.y, es.z),
                            rotE(1, 0, 0), rotE(0, 1, 0), rotE(0, 0, 1),
                            es.hw, 1.0 + 0.03 * TA, es.th);
            }
            parts_.push_back({partId, b, ellCount_ - 1, 3});
            b = ellCount_ - 1;
            pushAxisEll(PART_SKULL, rig.head, rig.hx, rig.hy, rig.hz, SKULL[0] * 0.995, SKULL[1] * 0.995, SKULL[2] * 0.995);
            parts_.push_back({partId, b, ellCount_ - 1, 0});
        }
    }

    void precomputeSupport(int step) {
        for (int Q = 0; Q < ellCount_; ++Q) {
            double y = cXX_[Q], F = cXY_[Q], J = cYY_[Q], G = ex_[Q], X = ey_[Q];
            int A = Q * L_ANG;
            for (int e = 0; e < L_ANG; e += step) {
                double a = cosTbl_[e], c = sinTbl_[e];
                double h = y * a + F * c, p = F * a + J * c;
                double T = std::sqrt(h * a + p * c);
                supX_[A + e] = G + h / T;
                supY_[A + e] = X + p / T;
                supD_[A + e] = G * a + X * c + T;
            }
        }
    }

    double depthAt(double x, double y, int skipMask) const {
        double best = -1e9;
        for (int J = 0; J < ellCount_; ++J) {
            if ((skipMask >> part_[J]) & 1) continue;
            double G = x - ex_[J], X = y - ey_[J];
            if (G * G + X * X > rSqSum_[J]) continue;
            double A = 1.0 - (G * G * invXX_[J] + 2.0 * G * X * invXY_[J] + X * X * invYY_[J]);
            if (A <= 0.0) continue;
            double e = ez_[J] + dzX_[J] * G + dzY_[J] * X + std::sqrt(A * dzVar_[J]);
            if (e > best) best = e;
        }
        return best;
    }

    // C1-continuous occlusion in [0, 1] from ellipsoids matching includeMask against a sample at (x, y, z).
    // Unlike hard depthAt() (which jumps from rimDepth to -1e9 at q2 == 1.0), this smoothly tapers
    // silhouette coverage across sqrt(q2) in [1.0, 1.28], eliminating single-frame circle pops when
    // tucked legs or curled tails graze body/skull rims during sleeping breathing (Issue #18).
    double occlusionAt(double x, double y, double z, int includeMask, double zHalfBand = 2.5) const {
        double maxOcc = 0.0;
        for (int J = 0; J < ellCount_; ++J) {
            if (!((includeMask >> part_[J]) & 1)) continue;
            double G = x - ex_[J], X = y - ey_[J];
            if (G * G + X * X > rSqSum_[J] * 1.75) continue;
            double q2 = G * G * invXX_[J] + 2.0 * G * X * invXY_[J] + X * X * invYY_[J];
            if (q2 >= 1.64) continue;
            double edgeCov = (q2 <= 1.0) ? 1.0 : (1.0 - smooth(std::sqrt(q2), 1.0, 1.28));
            if (edgeCov <= maxOcc) continue;
            double surfD = ez_[J] + dzX_[J] * G + dzY_[J] * X +
                           ((q2 < 1.0) ? std::sqrt((1.0 - q2) * dzVar_[J]) : 0.0);
            double occ = smooth(surfD - z, -zHalfBand, zHalfBand) * edgeCov;
            if (occ > maxOcc) {
                maxOcc = occ;
                if (maxOcc >= 0.999) return 1.0;
            }
        }
        return maxOcc;
    }

    void drawShadow(Canvas2D& ctx, const CatPose& Q, bool hi) {
        double F = clamp(Q.shadow.alpha, 0.0, 1.0) * 0.16;
        if (F <= 0.002) return;
        double J = Q.shadow.scale;
        int G = hi ? 11 : 8;
        double X = Q.root.x, A = Q.root.z;
        constexpr int step = 4;

        ctx.save();
        ctx.transform(1.0, 0.0, 0.0, SE, 0.0, 0.0);
        for (int a = 0; a < ellCount_; ++a) {
            int c = a * L_ANG;
            double h = X + (shX_[a] - X) * J;
            double p = A + (shZ_[a] - A) * J;
            double T = shXX_[a] * J * J, R = shXZ_[a] * J * J, iA = shZZ_[a] * J * J;
            for (int W = 0; W < L_ANG; W += step) {
                double b = cosTbl_[W], qA = sinTbl_[W];
                double i = T * b + R * qA, I = R * b + iA * qA;
                double E = std::sqrt(i * b + I * qA);
                supX_[c + W] = h + i / E;
                supY_[c + W] = p + I / E;
                supD_[c + W] = h * b + p * qA + E;
                shCap_[c + W] = E * 0.95;
            }
        }
        double layerAlpha = 1.0 - std::pow(1.0 - F, 1.0 / G);
        ctx.setFillStyle(RGBA::fromFloatAlpha(0, 0, 0, layerAlpha));
        for (int a = 0; a < G; ++a) {
            double c = mix(-4.5, 4.5, static_cast<double>(a) / (G - 1));
            ctx.beginPath();
            for (const auto& h : parts_) {
                int p = (h.part >= PART_EARL && h.b > h.a) ? (h.b - h.a)
                      : (h.a == h.b ? 1 : (h.part == PART_TAIL ? 2 : 1));
                int T = std::max(h.b, h.a + 1);
                for (int R = h.a; R < T; R += p) {
                    int iA = std::min(R + p, h.b);
                    int W = R * L_ANG, b = iA * L_ANG;
                    double qA = c * (0.55 + std::max(0.0, py3_[R]) / 38.0);
                    double i = c * (0.55 + std::max(0.0, py3_[iA]) / 38.0);
                    if (qA < -shMinR_[R] && i < -shMinR_[iA]) continue;
                    for (int I = 0; I < L_ANG; I += step) {
                        double E = cosTbl_[I], S = sinTbl_[I];
                        double U = supD_[W + I], m = supD_[b + I];
                        double D = std::max(qA, -shCap_[W + I]);
                        double u = std::max(i, -shCap_[b + I]);
                        bool k = (U + D >= m + u);
                        int f = (k ? W : b) + I;
                        double v = k ? D : u;
                        double px = supX_[f] + E * v, py = supY_[f] + S * v;
                        if (I == 0) ctx.moveTo(px, py);
                        else ctx.lineTo(px, py);
                    }
                    ctx.closePath();
                }
            }
            ctx.fill();
        }
        ctx.restore();
    }

    void ensureSDFGrid(double scale) {
        double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
        for (int i = 0; i < ellCount_; ++i) {
            double rx = std::sqrt(cXX_[i]), ry = std::sqrt(cYY_[i]);
            minX = std::min(minX, ex_[i] - rx);
            maxX = std::max(maxX, ex_[i] + rx);
            minY = std::min(minY, ey_[i] - ry);
            maxY = std::max(maxY, ey_[i] + ry);
        }
        if (custom_ && g_look.mess > 0) { minX -= 20; maxX += 20; minY -= 20; maxY += 20; } // place pour les mèches
        uq_ = (scale > 3.0) ? 0.55 : clamp(3.2 / scale, 1.0, 1.25);
        mq_ = std::floor((minX - SDF_PAD) / uq_) * uq_;
        qV_ = std::floor((minY - SDF_PAD) / uq_) * uq_;
        FA_ = static_cast<int>(std::ceil((maxX + SDF_PAD - mq_) / uq_)) + 1;
        pA_ = static_cast<int>(std::ceil((maxY + SDF_PAD - qV_) / uq_)) + 1;
        int G = FA_ * pA_;
        if (G > sdfCap_) {
            sdfCap_ = static_cast<int>(std::ceil(G * 1.3));
            for (int p = 0; p < 9; ++p) partSDF_[p].resize(sdfCap_);
            xA_.resize(sdfCap_);
            eA_.resize(sdfCap_);
            yA_.resize(sdfCap_);
            msNext_.resize(sdfCap_ * 2);
        }
    }

    void stampCapsuleSDF(float* o, int Q, int y, int step, double sminK, double shrink = 0.0) {
        int X = Q * L_ANG, A = y * L_ANG;
        constexpr int a = L_ANG / 8;
        float env[L_ANG];
        for (int D = 0; D < L_ANG; D += step) {
            env[D] = static_cast<float>(std::max(supD_[X + D], supD_[A + D]) - shrink);
        }
        int c = std::max(0, static_cast<int>(std::floor((-env[L_ANG / 2] - SDF_PAD - mq_) / uq_)));
        int h = std::min(FA_ - 1, static_cast<int>(std::ceil((env[0] + SDF_PAD - mq_) / uq_)));
        int p = std::max(0, static_cast<int>(std::floor((-env[L_ANG * 3 / 4] - SDF_PAD - qV_) / uq_)));
        int T = std::min(pA_ - 1, static_cast<int>(std::ceil((env[L_ANG / 4] + SDF_PAD - qV_) / uq_)));

        const float R = env[0], iA = env[a], W = env[2 * a], b = env[3 * a];
        const float qA = env[4 * a], i = env[5 * a], I = env[6 * a], E = env[7 * a];
        const float S = static_cast<float>((ex_[Q] + ex_[y]) * 0.5);
        const float U = static_cast<float>((ey_[Q] + ey_[y]) * 0.5);
        const float m = static_cast<float>(
            std::max(std::sqrt(std::max(cXX_[Q], cYY_[Q]) + std::fabs(cXY_[Q])),
                     std::sqrt(std::max(cXX_[y], cYY_[y]) + std::fabs(cXY_[y]))) +
            std::hypot(ex_[Q] - ex_[y], ey_[Q] - ey_[y]) * 0.5 - shrink);
        constexpr float INV_SQRT2 = 0.70710678f;
        const float fPad = static_cast<float>(SDF_PAD);
        const float fK = static_cast<float>(sminK);
        const float fMq = static_cast<float>(mq_), fQv = static_cast<float>(qV_), fUq = static_cast<float>(uq_);

        for (int D = p; D <= T; ++D) {
            float u = fQv + D * fUq;
            float k = (u - U) * (u - U);
            int rowBase = D * FA_;
            for (int f = c; f <= h; ++f) {
                float v = fMq + f * fUq;
                int BA = rowBase + f;
                float uA = o[BA];
                if (uA < -7.0f) continue;
                float AA = m + (uA + fK < fPad ? uA + fK : fPad);
                if (AA < 0.0f || (v - S) * (v - S) + k > AA * AA) continue;

                float N = (v + u) * INV_SQRT2;
                float O = (u - v) * INV_SQRT2;
                float H = v - R; int aA = 0;
                float MA;
                if ((MA = N - iA) > H) { H = MA; aA = a; }
                if ((MA = u - W) > H) { H = MA; aA = 2 * a; }
                if ((MA = O - b) > H) { H = MA; aA = 3 * a; }
                if ((MA = -v - qA) > H) { H = MA; aA = 4 * a; }
                if ((MA = -N - i) > H) { H = MA; aA = 5 * a; }
                if ((MA = -u - I) > H) { H = MA; aA = 6 * a; }
                if ((MA = -O - E) > H) { H = MA; aA = 7 * a; }
                if (H > uA + fK || H > fPad) continue;

                int x = aA + step; if (x == L_ANG) x = 0;
                float gA = v * cosTblF_[x] + u * sinTblF_[x] - env[x];
                x = aA ? (aA - step) : (L_ANG - step);
                float TA = v * cosTblF_[x] + u * sinTblF_[x] - env[x];
                if (gA > H) {
                    do {
                        TA = H; H = gA;
                        aA = (aA + step == L_ANG) ? 0 : (aA + step);
                        x = (aA + step == L_ANG) ? 0 : (aA + step);
                        gA = v * cosTblF_[x] + u * sinTblF_[x] - env[x];
                    } while (gA > H);
                } else {
                    while (TA > H) {
                        gA = H; H = TA;
                        aA = aA ? (aA - step) : (L_ANG - step);
                        x = aA ? (aA - step) : (L_ANG - step);
                        TA = v * cosTblF_[x] + u * sinTblF_[x] - env[x];
                    }
                }
                float NA = 2.0f * H - TA - gA;
                if (NA > 1e-6f) H += (gA - TA) * (gA - TA) / (8.0f * NA);
                if (fK > 0.0f) {
                    float Cq = std::max(fK - std::fabs(H - uA), 0.0f) / fK;
                    o[BA] = std::min(H, uA) - Cq * Cq * fK * 0.25f;
                } else if (H < uA) {
                    o[BA] = H;
                }
            }
        }
    }

    void blurSDF(float* o, int iters, const int* box) {
        int x0 = box ? box[0] : 0;
        int y0 = box ? box[1] : 0;
        int x1 = box ? box[2] : (FA_ - 1);
        int y1 = box ? box[3] : (pA_ - 1);
        for (; iters > 0; --iters) {
            for (int A = y0; A <= y1; ++A) {
                int e = A * FA_ + x0, a = A * FA_ + x1;
                yA_[e] = o[e];
                yA_[a] = o[a];
                for (int c = e + 1; c < a; ++c) {
                    yA_[c] = (o[c - 1] + 2.0f * o[c] + o[c + 1]) * 0.25f;
                }
            }
            for (int A = y0 + 1; A < y1; ++A) {
                for (int e = A * FA_ + x0, a = A * FA_ + x1; e <= a; ++e) {
                    o[e] = (yA_[e - FA_] + 2.0f * yA_[e] + yA_[e + FA_]) * 0.25f;
                }
            }
        }
    }

    void partBox(int partId, int box[4]) const {
        double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
        for (int G = 0; G < ellCount_; ++G) {
            if (part_[G] == partId || (partId >= PART_EARL && part_[G] == PART_SKULL)) {
                double X = rAvg_[G] * 1.5 + 4.0;
                minX = std::min(minX, ex_[G] - X);
                maxX = std::max(maxX, ex_[G] + X);
                minY = std::min(minY, ey_[G] - X);
                maxY = std::max(maxY, ey_[G] + X);
            }
        }
        box[0] = std::max(0, static_cast<int>(std::floor((minX - mq_) / uq_)));
        box[1] = std::max(0, static_cast<int>(std::floor((minY - qV_) / uq_)));
        box[2] = std::min(FA_ - 1, static_cast<int>(std::ceil((maxX - mq_) / uq_)));
        box[3] = std::min(pA_ - 1, static_cast<int>(std::ceil((maxY - qV_) / uq_)));
    }

    void buildSDF(double scale, int angStep, const SolvedRig& rig, const CatPose& F) {
        ensureSDFGrid(scale);
        int J = FA_ * pA_;
        bool seen[9] = {};
        for (const auto& i : parts_) {
            float* I = partSDF_[i.part].data();
            if (!seen[i.part]) {
                seen[i.part] = true;
                std::fill(I, I + J, SDF_INF);
            }
            int E = std::max(i.b, i.a + 1);
            bool S = (i.rim == 1 && i.part != PART_TAIL);
            for (int U = i.a; U < E; ++U) {
                stampCapsuleSDF(I, U, std::min(U + 1, i.b), angStep, (S && U == E - 1) ? 2.5 : 0.0);
            }
        }

        double X = F.root.y;
        double A = rig.up;
        double e = (1.0 - smooth(rig.pelvis.y - X, 17.0, 24.0)) * (1.0 - smooth(std::fabs(F.root.roll), 0.2, 0.6));
        if (e > 0.02) {
            struct LegEnd { int idx; double up; };
            LegEnd legs[4];
            int cnt = 0;
            for (const auto& I : parts_) {
                if (I.rim == 1 && I.part != PART_TAIL && cnt < 4) {
                    legs[cnt++] = {I.b, std::max(0.0, py3_[I.b] - X - 5.0)};
                }
            }
            for (int I = 0; I < cnt; ++I) {
                for (int E = I + 1; E < cnt; ++E) {
                    stampCapsuleSDF(partSDF_[PART_BODY].data(), legs[I].idx, legs[E].idx, angStep, 0.0,
                                    14.0 * (1.0 - e) + 1.2 * std::max(legs[I].up, legs[E].up));
                }
                if (I < 2 && A > 0.05) {
                    stampCapsuleSDF(partSDF_[PART_BODY].data(), rig.chestAt, legs[I].idx, angStep, 0.0,
                                    14.0 * (1.0 - e * A) + 1.2 * legs[I].up);
                }
            }
        }

        float a = static_cast<float>(0.5 + 4.5 * (1.0 - e));
        auto smin = [](float i, float I, float E) -> float {
            float S = E - std::fabs(i - I);
            return (i < I ? i : I) - (S > 0.0f ? S * S / E * 0.25f : 0.0f);
        };
        auto blurSteps = [&](double r) { return static_cast<int>(std::lround(2.0 * r * r / (uq_ * uq_))); };

        for (int i = 1; i <= 4; ++i) {
            if (seen[i]) {
                int box[4];
                partBox(i, box);
                blurSDF(partSDF_[i].data(), blurSteps(1.1), box);
            }
        }
        const float* c = partSDF_[PART_BODY].data();
        const float* T = partSDF_[PART_SKULL].data();
        const float* R = partSDF_[PART_EARL].data();
        const float* iA = partSDF_[PART_EARR].data();
        const float* W = partSDF_[PART_TAIL].data();
        for (int i = 0; i < J; ++i) {
            float I = c[i];
            float E = smin(I, T[i], 4.0f);
            for (int S = 1; S <= 4; ++S) {
                float U = smin(I, partSDF_[S][i], a);
                if (U < E) E = U;
            }
            xA_[i] = std::min(E, smin(T[i], std::min(R[i], iA[i]), static_cast<float>(EAR_MELT)));
        }
        std::memcpy(eA_.data(), xA_.data(), static_cast<size_t>(J) * sizeof(float));
        blurSDF(xA_.data(), blurSteps(1.7), nullptr);

        Proj2 bTip = project(rig.earLTip);
        Proj2 qATip = project(rig.earRTip);
        for (int i = 0, I = 0; i < pA_; ++i) {
            double U = qV_ + i * uq_;
            for (int E = 0; E < FA_; ++E, ++I) {
                double S = mq_ + E * uq_;
                double m = (S - bTip.x) * (S - bTip.x) + (U - bTip.y) * (U - bTip.y);
                double D = (S - qATip.x) * (S - qATip.x) + (U - qATip.y) * (U - qATip.y);
                double u = m < D ? m : D;
                if (u < 144.0) {
                    xA_[I] = static_cast<float>(mix(eA_[I], xA_[I], smooth(std::sqrt(u), 4.0, 12.0)));
                }
                xA_[I] = smin(xA_[I], W[I], 5.0f);
            }
        }
        blurSDF(xA_.data(), 1, nullptr);
        if (custom_ && g_look.mess > 0) stampTufts(rig, X);
    }

    // Mèches de poil ancrées sur le corps en 3D : seules celles du bord dépassent, sans scintiller quand le chat bouge.
    std::vector<std::pair<Vec3, double>> torso_;
    void stampTufts(const SolvedRig& rig, double floorY) {
        const double f = g_look.messy();
        auto tuft = [&](Vec3 base, Vec3 dir, double len, double w) {
            Vec3 tip = add(base, dir, len);
            tip.y = std::max(tip.y, floorY + 3.0);
            const Proj2 a = project(base), b = project(tip);
            const double bx = b.x - a.x, by = b.y - a.y, bb = std::max(1e-6, bx * bx + by * by), pad = w + 16.0;
            const int x0 = std::max(0, static_cast<int>((std::min(a.x, b.x) - pad - mq_) / uq_)), x1 = std::min(FA_ - 1, static_cast<int>((std::max(a.x, b.x) + pad - mq_) / uq_) + 1);
            const int y0 = std::max(0, static_cast<int>((std::min(a.y, b.y) - pad - qV_) / uq_)), y1 = std::min(pA_ - 1, static_cast<int>((std::max(a.y, b.y) + pad - qV_) / uq_) + 1);
            for (int j = y0; j <= y1; ++j) for (int i = x0; i <= x1; ++i) {
                const double px = mq_ + i * uq_ - a.x, py = qV_ + j * uq_ - a.y, t = clamp((px * bx + py * by) / bb, 0.0, 1.0);
                const double dx = px - t * bx, dy = py - t * by, d = std::sqrt(dx * dx + dy * dy) - w * (1.0 - 0.72 * t);
                float& o = xA_[j * FA_ + i];
                const double k = std::max(0.0, 1.6 - std::fabs(d - o));
                o = static_cast<float>(std::min(static_cast<double>(o), d) - k * k / 6.4);
            }
        };
        // corps : couché vers l'arrière et un peu vers le bas
        const Vec3 ax = nrm(sub(rig.pelvis, rig.chest), {0, 0, -1});
        const Vec3 u = nrm(cross(ax, std::fabs(ax.y) > 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}), {1, 0, 0}), v = cross(ax, u);
        for (size_t r = 0; r < torso_.size(); r += 2) for (int i = 0; i < 8; ++i) {
            const double a = TAU * (i + (r % 4) * 0.25) / 8;
            const Vec3 n = add(add({}, u, std::cos(a)), v, std::sin(a));
            const double R = torso_[r].second;
            tuft(add(torso_[r].first, n, R * 0.72), nrm(add(add(n, ax, 0.75), {0, -1, 0}, 0.35), n), R * 0.32 + 9.5 * f, 8.0);
        }
        // joues, menton et sommet du crâne
        for (double s : {1.0, -1.0}) for (auto [x, y, dx, dy, l] : {std::tuple{18.0, -3.0, 1.0, -0.15, 20.0}, {17.0, -11.0, 1.0, -0.65, 20.0}}) {
            const Vec3 d = sub(rig.hp(s * dx, dy, -0.15), rig.head);
            tuft(rig.hp(s * x, y, y > 0 ? 2.0 : -1.0), nrm(d, {0, 1, 0}), l * (0.35 + 0.55 * f), 7.0);
        }
        // queue : en plumeau vers le bout
        for (int i = 2; i <= TAIL_N; i += 2) {
            const Vec3 t = nrm(sub(rig.tail[i], rig.tail[i - 1]), {0, 1, 0});
            const Vec3 p = nrm(cross(t, std::fabs(t.y) > 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}), {1, 0, 0}), q = cross(t, p);
            const double R = SolvedRig::tailR(i), len = g_look.tail == 2 ? 0.5 : 1.0;
            for (int k = 0; k < 5; ++k) {
                const double a = TAU * (k + (i % 4) * 0.25) / 5;
                const Vec3 n = add(add({}, p, std::cos(a)), q, std::sin(a));
                tuft(add(rig.tail[i], n, R * 0.5), nrm(add(n, t, 1.0), n), R * 0.6 + 6.5 * f * len, std::min(R * 0.7, 5.5));
            }
        }
        blurSDF(xA_.data(), 1, nullptr);
    }

    void marchingSquares(const float* o, double iso, int smoothIters, const int* box) {
        int J = FA_ * pA_;
        std::fill(msNext_.begin(), msNext_.begin() + J * 2, -1);
        int x0 = box ? box[0] : 0;
        int y0 = box ? box[1] : 0;
        int x1 = box ? box[2] : (FA_ - 1);
        int y1 = box ? box[3] : (pA_ - 1);

        for (int c = y0; c < y1; ++c) {
            for (int h = c * FA_ + x0, p = c * FA_ + x1; h < p; ++h) {
                int T = (o[h] < iso ? 1 : 0) | (o[h + 1] < iso ? 2 : 0) |
                        (o[h + FA_ + 1] < iso ? 4 : 0) | (o[h + FA_] < iso ? 8 : 0);
                if (T == 0 || T == 15) continue;
                int R = h * 2, iA = (h + 1) * 2 + 1, W = (h + FA_) * 2, b = h * 2 + 1;
                switch (T) {
                    case 1:  msNext_[b] = R; break;
                    case 2:  msNext_[R] = iA; break;
                    case 3:  msNext_[b] = iA; break;
                    case 4:  msNext_[iA] = W; break;
                    case 6:  msNext_[R] = W; break;
                    case 7:  msNext_[b] = W; break;
                    case 8:  msNext_[W] = b; break;
                    case 9:  msNext_[W] = R; break;
                    case 11: msNext_[W] = iA; break;
                    case 12: msNext_[iA] = b; break;
                    case 13: msNext_[iA] = R; break;
                    case 14: msNext_[R] = b; break;
                    case 5:  msNext_[b] = R; msNext_[iA] = W; break;
                    case 10: msNext_[R] = iA; msNext_[W] = b; break;
                }
            }
        }

        msContourCount_ = 0;
        int endEdge = std::min(J, (y1 + 1) * FA_) * 2;
        for (int c = y0 * FA_ * 2; c < endEdge; ++c) {
            if (msNext_[c] < 0) continue;
            if (msContourCount_ >= msContours_.size()) msContours_.emplace_back();
            auto& p = msContours_[msContourCount_];
            p.clear();
            for (int T = c; T >= 0 && msNext_[T] >= 0;) {
                int R = T >> 1, iA = T & 1;
                double W = o[R], b = o[iA ? R + FA_ : R + 1];
                double denom = b - W;
                double qA = (std::fabs(denom) > 1e-9) ? clamp((iso - W) / denom, 0.0, 1.0) : 0.5;
                int i = R % FA_, I = (R - i) / FA_;
                p.push_back(mq_ + (i + (iA ? 0.0 : qA)) * uq_);
                p.push_back(qV_ + (I + (iA ? qA : 0.0)) * uq_);
                int E = msNext_[T];
                msNext_[T] = -1;
                T = E;
            }
            if (p.size() < 12) continue;
            for (int T = 0; T < smoothIters; ++T) {
                size_t R = p.size();
                msSmoothTmp_.resize(R);
                for (size_t W = 0; W < R; ++W) {
                    msSmoothTmp_[W] = (p[(W + R - 2) % R] + 2.0 * p[W] + p[(W + 2) % R]) * 0.25;
                }
                p.swap(msSmoothTmp_);
            }
            ++msContourCount_;
        }
    }

    void traceContours(Canvas2D& ctx) const {
        ctx.beginPath();
        for (size_t ci = 0; ci < msContourCount_; ++ci) {
            const auto& y = msContours_[ci];
            size_t F = y.size();
            ctx.moveTo((y[F - 2] + y[0]) * 0.5, (y[F - 1] + y[1]) * 0.5);
            for (size_t J = 0; J < F; J += 2) {
                size_t G = (J + 2) % F;
                ctx.quadraticCurveTo(y[J], y[J + 1], (y[J] + y[G]) * 0.5, (y[J + 1] + y[G + 1]) * 0.5);
            }
            ctx.closePath();
        }
    }

    void drawRim(Canvas2D& ctx, double Q, const SolvedRig& rig, const CoatPalette& pal) {
        double F = std::max(0.85, 1.0 / Q);
        ctx.setFillStyle(pal.rim);
        ctx.beginPath();

        for (const auto& J : parts_) {
            if (!J.rim) continue;
            int G = J.rim;
            int X = 1 << J.part;
            int A = (G == 1) ? X : (G == 2 ? (X | (1 << PART_EARL) | (1 << PART_EARR)) : (X | (1 << PART_SKULL)));
            double e = (G == 3) ? 5.0 : (G == 2 ? 0.8 : 0.6);
            double a = (G == 3) ? 14.0 : (G == 2 ? 5.0 : 3.6);
            bool hasEarTip = (G == 3);
            Proj2 cTip = hasEarTip ? project(J.part == PART_EARL ? rig.earLTip : rig.earRTip) : Proj2{};

            int box[4];
            partBox(J.part, box);
            marchingSquares(partSDF_[J.part].data(), 0.0, 3, box);
            for (size_t ci = 0; ci < msContourCount_; ++ci) {
                const auto& h = msContours_[ci];
                int p = static_cast<int>(h.size() / 2);
                rimT_.assign(p, 0.0f);
                rimR_.assign(p, 0.0f);
                rimI_.assign(p, 0.0f);
                auto& T = rimT_; auto& R = rimR_; auto& iA = rimI_;
                bool any = false;
                for (int I = 0; I < p; ++I) {
                    int E = (I - 2 + p) % p, S = (I + 2) % p;
                    double U = h[S * 2] - h[E * 2], m = h[S * 2 + 1] - h[E * 2 + 1];
                    double D = std::hypot(U, m); if (D < 1e-9) D = 1.0;
                    R[I] = static_cast<float>(m / D);
                    iA[I] = static_cast<float>(-U / D);
                    double u = h[I * 2], k = h[I * 2 + 1];
                    double f = 0.0, v = 0.0;
                    for (int AA = J.a; AA <= J.b; ++AA) {
                        double N = u - ex_[AA], O = k - ey_[AA];
                        double H = std::sqrt(N * N + O * O) - rAvg_[AA];
                        if (H > 12.0) continue;
                        double aA = (H > 0.0) ? std::exp(-H / 1.5) : 1.0;
                        f += aA * (ez_[AA] + dzX_[AA] * N + dzY_[AA] * O);
                        v += aA;
                    }
                    if (v < 1e-9) continue;
                    f /= v;
                    double BA = depthAt(u + R[I] * 0.6, k + iA[I] * 0.6, A);
                    int gy = std::clamp(static_cast<int>(std::lround((k - qV_) / uq_)), 0, pA_ - 1);
                    int gx = std::clamp(static_cast<int>(std::lround((u - mq_) / uq_)), 0, FA_ - 1);
                    double uA = -xA_[gy * FA_ + gx];
                    if (BA > -1e8 && BA < f + 0.4) {
                        double val = smooth(f - BA, e, a) * smooth(uA, 0.8, 2.6) *
                                     (hasEarTip ? (1.0 - smooth(std::hypot(u - cTip.x, k - cTip.y), 7.0, 15.0)) : 1.0);
                        T[I] = static_cast<float>(val);
                        if (val > 0.0) any = true;
                    }
                }
                if (!any) continue;
                int b = std::max(1, static_cast<int>(std::lround(2.6 / uq_)));
                auto morph = [&](bool takeMax) {
                    rimTmp_.resize(p);
                    for (int S = 0; S < p; ++S) {
                        float U = T[S];
                        for (int m = -b; m <= b; ++m) {
                            float val = T[(S + m + p) % p];
                            U = takeMax ? std::max(U, val) : std::min(U, val);
                        }
                        rimTmp_[S] = U;
                    }
                    T.swap(rimTmp_);
                };
                morph(true); morph(false); morph(false); morph(true);
                for (int I = 0; I < 2; ++I) {
                    rimTmp_.resize(p);
                    for (int S = 0; S < p; ++S) {
                        float U = 0.0f;
                        for (int m = -b; m <= b; ++m) U += T[(S + m + p) % p];
                        rimTmp_[S] = U / (2 * b + 1);
                    }
                    T.swap(rimTmp_);
                }
                int i = 0;
                while (i < p && T[i] > 0.04f) ++i;
                if (i == p) i = 0;
                for (int I = 0; I < p;) {
                    if (T[(i + I) % p] <= 0.04f) { ++I; continue; }
                    int E = I;
                    double S = 0.0, U = 0.0;
                    while (E < p && T[(i + E) % p] > 0.04f) {
                        int m = (i + E) % p, D = (m + 1) % p;
                        S += std::hypot(h[D * 2] - h[m * 2], h[D * 2 + 1] - h[m * 2 + 1]);
                        U = std::max(U, static_cast<double>(T[m]));
                        ++E;
                    }
                    if (S > 9.0 && U > 0.45) {
                        for (int m = I; m < E; ++m) {
                            int D = (i + m) % p;
                            if (m == I) ctx.moveTo(h[D * 2], h[D * 2 + 1]);
                            else ctx.lineTo(h[D * 2], h[D * 2 + 1]);
                        }
                        for (int m = E - 1; m >= I; --m) {
                            int D = (i + m) % p;
                            double u = T[D] * F;
                            ctx.lineTo(h[D * 2] - R[D] * u, h[D * 2 + 1] - iA[D] * u);
                        }
                        ctx.closePath();
                    }
                    I = E;
                }
            }
        }
        ctx.fill();
    }

    struct BandPt {
        Vec3 p, n, t;
    };

    template <typename Fn>
    void drawStripeBand(Canvas2D& ctx, Fn&& sampleFn, double halfW, int steps, double depthBias, bool taper = true) const {
        struct Node { double k; BandPt s; Proj2 q; int no; };
        auto evalNode = [&](double k) -> Node {
            BandPt T = sampleFn(k);
            Proj2 R = project(T.p);
            int no = (T.n.y * SE + T.n.z * CE < -0.12) ? 1 : (depthAt(R.x, R.y, 0) > R.depth + depthBias ? 2 : 0);
            return {k, T, R, no};
        };
        auto bisect = [&](Node p, Node T) -> std::pair<Node, bool> {
            Node R = p, iA = T;
            for (int W = 0; W < 4; ++W) {
                Node b = evalNode(0.5 * (R.k + iA.k));
                if (b.no) iA = b; else R = b;
            }
            return {R, iA.no == 2};
        };

        std::vector<Node> seg;
        bool startCut = false;
        auto flush = [&](bool endCut) {
            size_t T = seg.size();
            if (T < 2) { seg.clear(); return; }
            std::vector<double> R(T, 0.0);
            for (size_t qA = 1; qA < T; ++qA) {
                R[qA] = R[qA - 1] + std::hypot(seg[qA].q.x - seg[qA - 1].q.x, seg[qA].q.y - seg[qA - 1].q.y);
            }
            double iA = R[T - 1];
            double W = smooth(iA, halfW * 1.4, halfW * 4.0);
            double b = halfW * 4.0;
            if (W > 0.05) {
                std::vector<Proj2> leftSide, rightSide;
                leftSide.reserve(T); rightSide.reserve(T);
                for (size_t S = 0; S < T; ++S) {
                    const auto& E = seg[S];
                    double U = halfW * W * (taper ? std::pow(std::max(0.0, 1.0 - E.k * E.k), 0.6) : 1.0);
                    if (taper && startCut) U *= std::sqrt(std::min(1.0, R[S] / b));
                    if (taper && endCut) U *= std::sqrt(std::min(1.0, (iA - R[S]) / b));
                    leftSide.push_back(project(add(E.s.p, E.s.t, U)));
                    rightSide.push_back(project(add(E.s.p, E.s.t, -U)));
                }
                auto traceSide = [&](const std::vector<Proj2>& pts) {
                    for (size_t S = 1; S < T; ++S) {
                        ctx.quadraticCurveTo(pts[S - 1].x, pts[S - 1].y,
                                             0.5 * (pts[S - 1].x + pts[S].x), 0.5 * (pts[S - 1].y + pts[S].y));
                    }
                    ctx.lineTo(pts[T - 1].x, pts[T - 1].y);
                };
                ctx.moveTo(leftSide[0].x, leftSide[0].y);
                traceSide(leftSide);
                std::reverse(rightSide.begin(), rightSide.end());
                ctx.lineTo(rightSide[0].x, rightSide[0].y);
                traceSide(rightSide);
                ctx.closePath();
            }
            seg.clear();
        };

        bool hasPrev = false;
        Node prev{};
        for (int p = 0; p <= steps; ++p) {
            Node T = evalNode(static_cast<double>(p) / steps * 2.0 - 1.0);
            if (T.no) {
                if (hasPrev && !prev.no) {
                    auto [edge, cut] = bisect(prev, T);
                    if (edge.k != prev.k) seg.push_back(edge);
                    flush(cut);
                }
            } else {
                if (hasPrev && prev.no) {
                    auto [edge, cut] = bisect(T, prev);
                    startCut = cut;
                    if (edge.k != T.k) seg.push_back(edge);
                } else if (!hasPrev) {
                    startCut = false;
                }
                seg.push_back(T);
            }
            prev = T;
            hasPrev = true;
        }
        flush(false);
    }

    void drawStripes(Canvas2D& ctx, const SolvedRig& rig, const CatPose& y, const CoatPalette& pal, bool hi) const {
        int X = hi ? 28 : 16;
        ctx.setFillStyle(pal.stripe);
        ctx.beginPath();

        auto ringFn = [](Vec3 m, Vec3 D, Vec3 u, double k, double f) {
            Vec3 v = nrm(add(u, D, -dot(u, D)), {0, 1, 0});
            Vec3 BA = cross(D, v);
            return [=](double uA) -> BandPt {
                double AA = uA * f;
                Vec3 N = add({v.x * std::cos(AA), v.y * std::cos(AA), v.z * std::cos(AA)}, BA, std::sin(AA));
                return {add(m, N, k), N, D};
            };
        };
        auto bezTan = [](Vec3 m, Vec3 D, Vec3 u, double k) {
            return nrm(sub(bez(m, D, u, std::min(1.0, k + 0.05)), bez(m, D, u, std::max(0.0, k - 0.05))), {0, 0, 1});
        };

        double a = rig.up;
        double c = clamp(std::pow(28.0 / std::max(rig.sl, 8.0), 0.25), 0.93, 1.13) * (custom_ ? g_look.bulk() : 1.0);
        double h = mix(14.8, 19.0, a) * c;
        double p = mix(14.4, 19.0, a) * c;
        double T = mix(14.6, 16.4, a) * c;

        static constexpr double spineBands[5][3] = {
            {-0.02, 1.5, 1.9}, {0.24, 1.95, 2.1}, {0.49, 1.5, 2.1}, {0.74, 1.95, 2.1}, {0.98, 1.45, 1.9}
        };
        for (const auto& sb : spineBands) {
            double m = sb[0], D = sb[1], u = sb[2];
            Vec3 k = bez(rig.pelvis, rig.mid, rig.chest, m);
            double f = (1 - m) * (1 - m) * h + 2 * m * (1 - m) * p + m * m * T;
            drawStripeBand(ctx, ringFn(k, bezTan(rig.pelvis, rig.mid, rig.chest, clamp(m, 0.0, 1.0)), rig.back, f, D), u, X, 4.0);
        }

        for (int idx = 0; idx < 4; ++idx) {
            const auto& D = rig.legs[idx];
            Vec3 u = lerpV(D.hip, D.front ? rig.chest : rig.pelvis, 0.22);
            Vec3 k = rig.F.dir({D.side, 0.0, 0.35});
            Vec3 f{D.knee.x * 1.7 - (D.hip.x + D.paw.x) * 0.35,
                   D.knee.y * 1.7 - (D.hip.y + D.paw.y) * 0.35,
                   D.knee.z * 1.7 - (D.hip.z + D.paw.z) * 0.35};
            double v = D.front ? 7.4 : mix(8.6, 12.0, a);
            double BA = D.front ? 6.4 : mix(7.2, 9.5, a);
            for (double uA : {0.56, 0.86}) {
                double rad = (1 - uA) * (1 - uA) * v + 2 * uA * (1 - uA) * BA + uA * uA * 5.1;
                drawStripeBand(ctx, ringFn(bez(u, f, D.paw, uA), bezTan(u, f, D.paw, uA), k, rad, 1.35), 1.35, 10, 2.5);
            }
        }

        for (double m : {2.5, 4.7, 6.9, 9.1}) {
            int D = static_cast<int>(std::floor(m));
            Vec3 u = lerpV(rig.tail[D], rig.tail[D + 1], m - D);
            Vec3 k = nrm(sub(rig.tail[D + 1], rig.tail[D]), {0, 1, 0});
            drawStripeBand(ctx, ringFn(u, k, {0, SE, CE}, SolvedRig::tailR(m), 1.75), 1.25, 10, 2.0, false);
        }
        ctx.fill();

        // Tail tip stripe cap
        Proj2 tipP = project(rig.tail[TAIL_N]);
        if (depthAt(tipP.x, tipP.y, 1 << PART_TAIL) < tipP.depth + 1.0) {
            ctx.beginPath();
            for (double u : {10.9, 11.4, 12.0}) {
                int k = std::min(TAIL_N - 1, static_cast<int>(std::floor(u)));
                Proj2 f = project(lerpV(rig.tail[k], rig.tail[k + 1], u - k));
                ctx.moveTo(f.x + 3.2, f.y);
                ctx.arc(f.x, f.y, SolvedRig::tailR(u) + 0.9 + (custom_ ? 7.5 * g_look.messy() : 0.0), 0.0, TAU);
            }
            ctx.fill();
        }

        // Head & forehead M-stripes
        Vec3 ax0 = nrm(rig.hx), ax1 = nrm(rig.hy), ax2 = nrm(rig.hz);
        auto skullPt = [&](double az, double el) -> std::pair<Vec3, Vec3> {
            double u = SKULL[0] * std::sin(az);
            double k = SKULL[1] * std::cos(az) * std::sin(el);
            double f = SKULL[2] * std::cos(az) * std::cos(el);
            double v = u / (SKULL[0] * SKULL[0]);
            double BA = k / (SKULL[1] * SKULL[1]);
            double uA = f / (SKULL[2] * SKULL[2]);
            Vec3 n = nrm(add(add({ax0.x * v, ax0.y * v, ax0.z * v}, ax1, BA), ax2, uA));
            return {rig.hp(u, k, f), n};
        };
        auto headStripe = [&](double az0, double el0, double az1, double el1, double w, int steps) {
            drawStripeBand(ctx, [&](double BA) -> BandPt {
                double uA = (BA + 1.0) * 0.5;
                auto [p0, n0] = skullPt(mix(az0, az1, uA), mix(el0, el1, uA));
                auto [p1, n1] = skullPt(mix(az0, az1, uA + 0.03), mix(el0, el1, uA + 0.03));
                return {p0, n0, nrm(cross(sub(p1, p0), n0))};
            }, w, steps, 1.2);
        };

        double S = 1.0 - clamp(y.spinner.alpha, 0.0, 1.0);
        double U = ctx.globalAlpha();
        ctx.beginPath();
        for (double m : {1.0, -1.0}) {
            headStripe(m * 0.98, 0.02, m * 1.5, -0.25, 1.25, 8);
            headStripe(m * 0.94, -0.42, m * 1.42, -0.95, 1.2, 8);
            headStripe(m * 0.36, 1.85, m * 0.42, 2.75, 1.5, 10);
        }
        headStripe(0.0, 1.75, 0.0, 2.95, 1.7, 12);
        ctx.fill();

        if (S > 0.01) {
            ctx.setGlobalAlpha(U * S);
            ctx.beginPath();
            headStripe(0.0, 0.62, 0.0, 1.6, 1.7, 12);
            for (double m : {1.0, -1.0}) {
                headStripe(m * 0.27, 0.68, m * 0.3, 1.5, 1.5, 12);
            }
            ctx.fill();
            ctx.setGlobalAlpha(U);
        }
    }

    // 3D spherical-cap patch projected onto an arbitrary 3D ellipsoid (same math as cat.js LA()/tA()).
    // Ensures calico markings wrap smoothly around the 3D body & skull from every camera angle.
    struct EllipsoidFrame {
        Vec3 q, e1, e2;
        Proj2 center;
        Proj2 ax[3];
        double depth;

        std::pair<double, double> at(double x, double y, double z) const {
            return {center.x + ax[0].x * x + ax[1].x * y + ax[2].x * z,
                    center.y + ax[0].y * x + ax[1].y * y + ax[2].y * z};
        }
        std::pair<double, double> rim(double ang) const {
            double cs = std::cos(ang), sn = std::sin(ang);
            return at(e1.x * cs + e2.x * sn, e1.y * cs + e2.y * sn, e1.z * cs + e2.z * sn);
        }
    };

    static EllipsoidFrame makeEllipsoidFrame(Vec3 center, Vec3 a0, Vec3 a1, Vec3 a2) {
        Vec3 viewDir{0.0, SE, CE};
        double d0 = dot(a0, viewDir) / std::max(1e-9, dot(a0, a0));
        double d1 = dot(a1, viewDir) / std::max(1e-9, dot(a1, a1));
        double d2 = dot(a2, viewDir) / std::max(1e-9, dot(a2, a2));
        Vec3 q = nrm({d0, d1, d2});
        Vec3 upRef = (std::fabs(q.y) < 0.9) ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        Vec3 e1 = nrm(cross(upRef, q));
        Vec3 e2 = cross(q, e1);
        Proj2 cp = project(center);
        return {q, e1, e2, cp, {project(a0), project(a1), project(a2)}, cp.depth};
    }

    static void fillEllipsoidOutline(Canvas2D& ctx, const EllipsoidFrame& ef, RGBA col, int segs = 32) {
        ctx.setFillStyle(col);
        ctx.beginPath();
        for (int i = 0; i < segs; ++i) {
            auto pt = ef.rim(static_cast<double>(i) / segs * TAU);
            if (i == 0) ctx.moveTo(pt.first, pt.second);
            else ctx.lineTo(pt.first, pt.second);
        }
        ctx.closePath();
        ctx.fill();
    }

    // Traces a 3D circular patch (spherical cap) path centered at local unit direction `dir` with cosine threshold `cosRad`.
    // Returns true if visible and path was traced (so callers can fill() and optionally clip() to the exact cap!).
    static bool traceEllipsoidCap(Canvas2D& ctx, const EllipsoidFrame& ef, Vec3 dir, double cosRad, int steps = 28) {
        dir = nrm(dir);
        const Vec3& s = ef.q;
        double t = dot(dir, s);
        double sinR = std::sqrt(std::max(0.0, 1.0 - cosRad * cosRad));
        Vec3 q = sub(s, {dir.x * t, dir.y * t, dir.z * t});
        double V = vlen(q);
        Vec3 r = nrm(q, (std::fabs(dir.y) < 0.9) ? nrm({dir.z, 0.0, -dir.x}) : Vec3{1, 0, 0});
        Vec3 g = cross(dir, r);
        double C = (V < 1e-5) ? (t > 0 ? -2.0 : 2.0) : (-cosRad * t / (sinR * V));
        if (C >= 1.0 && t < cosRad) return false;

        ctx.beginPath();
        if (C >= 1.0) {
            for (int i = 0; i < 36; ++i) {
                auto pt = ef.rim(static_cast<double>(i) / 36.0 * TAU);
                if (i == 0) ctx.moveTo(pt.first, pt.second);
                else ctx.lineTo(pt.first, pt.second);
            }
            ctx.closePath();
            return true;
        }
        double L = (C <= -1.0) ? PI : std::acos(C);
        auto capPt = [&](double ang) -> Vec3 {
            double cs = sinR * std::cos(ang), sn = sinR * std::sin(ang);
            return {dir.x * cosRad + r.x * cs + g.x * sn,
                    dir.y * cosRad + r.y * cs + g.y * sn,
                    dir.z * cosRad + r.z * cs + g.z * sn};
        };
        std::vector<std::pair<double, double>> poly;
        int nArc = std::max(8, static_cast<int>(std::ceil(steps * L / PI)));
        poly.reserve(static_cast<size_t>(nArc) + 24);
        for (int i = 0; i <= nArc; ++i) {
            Vec3 p = capPt(L * (2.0 * i / nArc - 1.0));
            poly.push_back(ef.at(p.x, p.y, p.z));
        }
        if (L < PI) {
            Vec3 endP = capPt(L);
            double aStart = std::atan2(dot(endP, ef.e2), dot(endP, ef.e1));
            double aDir = std::atan2(dot(dir, ef.e2), dot(dir, ef.e1)) - aStart;
            double da = std::atan2(std::sin(aDir), std::cos(aDir));
            int nRim = std::max(2, static_cast<int>(std::ceil(std::fabs(da) * 6.0)));
            for (int i = 1; i < 2 * nRim; ++i) {
                poly.push_back(ef.rim(aStart + da * static_cast<double>(i) / nRim));
            }
        }
        if (poly.size() < 3) return false;
        size_t n = poly.size();
        ctx.moveTo(0.5 * (poly[n - 1].first + poly[0].first), 0.5 * (poly[n - 1].second + poly[0].second));
        for (size_t i = 0; i < n; ++i) {
            const auto& cur = poly[i];
            const auto& nxt = poly[(i + 1) % n];
            ctx.quadraticCurveTo(cur.first, cur.second, 0.5 * (cur.first + nxt.first), 0.5 * (cur.second + nxt.second));
        }
        ctx.closePath();
        return true;
    }

    // Draws a 3D circular patch (spherical cap) centered at local unit direction `dir` with cosine threshold `cosRad`.
    static void fillEllipsoidCap(Canvas2D& ctx, const EllipsoidFrame& ef, Vec3 dir, double cosRad, RGBA col, int steps = 28) {
        if (!traceEllipsoidCap(ctx, ef, dir, cosRad, steps)) return;
        ctx.setFillStyle(col);
        ctx.fill();
    }

    void drawJianzhouBands(Canvas2D& ctx,
                           Vec3 bodyCenter, Vec3 right, Vec3 up, Vec3 fwd,
                           double rx, double ry, double rz,
                           Vec3 saddleDir, double saddleCos,
                           RGBA color, bool hi) const {
        ctx.setFillStyle(color);
        ctx.beginPath();
        // Sample 4 clean tabby bands strictly on the exact same 3D body ellipsoid & analytically clamped
        // inside the saddle spherical cap (dot(p_unit, saddleDir) >= saddleCos) — zero nested clip() needed,
        // zero belly spillover, and rock-solid during sleeping breathing!
        for (double z_u : {-0.54, -0.18, 0.16, 0.46}) {
            double rSec = std::sqrt(std::max(0.0, 1.0 - z_u * z_u));
            if (rSec < 0.25) continue;
            double cosMin = (saddleCos - z_u * saddleDir.z) / std::max(1e-4, rSec * saddleDir.y);
            if (cosMin >= 0.96) continue;
            double maxA = std::acos(clamp(cosMin, -0.98, 0.98)) * 0.95;
            if (maxA < 0.22) continue;

            // Keep tangent along spine direction
            drawStripeBand(ctx, [&](double k) -> BandPt {
                double a = k * maxA;
                double cs = std::cos(a), sn = std::sin(a);
                double ux = rSec * sn;
                double uy = rSec * cs;
                double uz = z_u;
                Vec3 pt = add(add(add(bodyCenter, right, ux * rx), up, uy * ry), fwd, uz * rz);
                // Outward ellipsoid surface normal
                Vec3 n = nrm(add(add({right.x * (ux / rx), right.y * (ux / rx), right.z * (ux / rx)},
                                     up, uy / ry),
                                 fwd, uz / rz), up);
                return {pt, n, fwd};
            }, 2.15, hi ? 24 : 16, 6.5);
        }
        ctx.fill();
    }

    static void drawJianzhouHead(Canvas2D& ctx, const EllipsoidFrame& head, const CoatPalette& pal) {
        fillEllipsoidOutline(ctx, head, pal.fur);
        // Classic white-blaze tabby cap on the unit sphere (matches the unified original head geometry)
        constexpr int slices = 48, rows = 7;
        auto sphere = [](double lon, double lat) -> Vec3 {
            return {std::sin(lon) * std::cos(lat), std::sin(lat), std::cos(lon) * std::cos(lat)};
        };
        static const auto cap = [sphere]() {
            std::array<std::array<Vec3, rows + 1>, slices + 1> mesh{};
            for (int i = 0; i <= slices; ++i) {
                double lon = TAU * i / slices - PI, a = std::abs(lon);
                double edge = -0.17 + 1.17 * std::exp(-a * a / (0.37 * 0.37)) + 0.15 * std::cos(a * 4.6)
                            - 0.28 * smooth(a, 1.5, 2.6) + 0.03 * std::sin(6.0 * lon);
                for (int j = 0; j <= rows; ++j)
                    mesh[i][j] = sphere(lon, mix(edge, PI / 2, static_cast<double>(j) / rows));
            }
            return mesh;
        }();
        ctx.setFillStyle(pal.tabby);
        ctx.beginPath();
        for (int i = 0; i < slices; ++i) {
            int first = rows, last = 0;
            for (int j = 0; j < rows; ++j) {
                Vec3 mid = add(add(cap[i][j], cap[i+1][j]), add(cap[i][j+1], cap[i+1][j+1]));
                if (dot(mid, head.q) <= 0.0) continue;
                first = std::min(first, j);
                last = j + 1;
            }
            if (first >= last) continue;
            for (int j = first; j <= last; ++j) {
                Vec3 v = cap[i][j];
                double sc = (j > 0) ? 1.045 : 1.0;
                auto [x, y] = head.at(v.x * sc, v.y * sc, v.z * sc);
                if (j == first) ctx.moveTo(x, y);
                else ctx.lineTo(x, y);
            }
            for (int j = last; j >= first; --j) {
                Vec3 v = cap[i+1][j];
                double sc = (j > 0) ? 1.045 : 1.0;
                auto [x, y] = head.at(v.x * sc, v.y * sc, v.z * sc);
                ctx.lineTo(x, y);
            }
            ctx.closePath();
        }
        ctx.fill();

        // Tapered tabby stripes on the forehead, cheeks, and back of the head (scaled cleanly for HEAD_SCALE = 0.8)
        static constexpr double marks[][5] = {
            {0.29,0.57,0.36,1.25,1.25}, {0.55,0.63,0.79,1.14,1.18},
            {0.88,0.18,1.55,-0.05,1.08}, {1.04,-0.06,1.53,-0.29,0.85},
            {2.45,0.14,2.68,1.26,1.55}, {2.96,0.06,3.03,1.37,1.65}
        };
        ctx.setFillStyle(pal.stripe);
        ctx.beginPath();
        for (double side : {-1.0, 1.0}) {
            for (const auto& [a,b,c,e,w] : marks) {
                Vec3 m = sphere(side * (a+c) * 0.5, (b+e) * 0.5);
                double vis = smooth(dot(m, head.q), 0.0, 0.42);
                if (vis <= 0.0) continue;
                Vec3 p = sphere(side*a, b), r = sphere(side*c, e);
                auto [x0,y0] = head.at(p.x,p.y,p.z);
                auto [x1,y1] = head.at(m.x,m.y,m.z);
                auto [x2,y2] = head.at(r.x,r.y,r.z);
                double width = w * vis / std::max(0.1, std::hypot(x2-x0, y2-y0));
                double dx = (y2-y0) * width, dy = (x0-x2) * width;
                ctx.moveTo(x0,y0);
                ctx.quadraticCurveTo(x1+2*dx,y1+2*dy,x2,y2);
                ctx.quadraticCurveTo(x1-2*dx,y1-2*dy,x0,y0);
                ctx.closePath();
            }
        }
        ctx.fill();
    }

    // Calico and Jianzhou share the same depth ordering and white socks.
    void drawPatchedCoat(Canvas2D& ctx, const SolvedRig& rig, const CoatPalette& pal, bool hi) {
        const RGBA colOrange = pal.patch1; // Exact ginger orange matching ORANGE_PAL
        const RGBA colBlack  = pal.patch2; // Rich warm ink-charcoal matching BLACK_PAL
        const int  pat      = custom_ ? g_look.pattern : (rig.jianzhou ? PAT_TABBY_WHITE : PAT_CALICO);
        const double bulk   = custom_ ? g_look.bulk() : 1.0;
        const RGBA colSock  = pat == PAT_POINT ? colBlack : (pat == PAT_TUXEDO ? colOrange : pal.fur);
        const RGBA colWhite  = pal.fur;                 // Warm milk-white (#EBE5D9)

        // Build 3D torso ellipsoid frame anchored to pelvis -> chest spine
        Vec3 spineVec = sub(rig.chest, rig.pelvis);
        double halfLen = vlen(spineVec) * 0.5;
        Vec3 fwd = nrm(spineVec, {0, 0, 1});
        Vec3 up = nrm(add(rig.back, fwd, -dot(rig.back, fwd)), {0, 1, 0});
        Vec3 right = cross(up, fwd); // +1 = cat's left side (matching rig convention)
        double gUp = rig.up;
        double slScale = clamp(std::pow(28.0 / std::max(rig.sl, 8.0), 0.25), 0.93, 1.13);
        double bodyR = mix(15.2, 19.2, gUp) * slScale * bulk;
        Vec3 bodyCenter = lerpV(rig.pelvis, rig.chest, 0.48);
        EllipsoidFrame bodyEF = makeEllipsoidFrame(
            bodyCenter,
            {right.x * (bodyR + 1.4), right.y * (bodyR + 1.4), right.z * (bodyR + 1.4)},
            {up.x * (bodyR + 1.2),    up.y * (bodyR + 1.2),    up.z * (bodyR + 1.2)},
            {fwd.x * (halfLen + bodyR + 1.5), fwd.y * (halfLen + bodyR + 1.5), fwd.z * (halfLen + bodyR + 1.5)}
        );

        // Build 3D skull ellipsoid frame (1.08x so it cleanly covers ear-melt skull base with zero chin fringe)
        EllipsoidFrame headEF = makeEllipsoidFrame(
            rig.head,
            {rig.hx.x * (SKULL[0] * 1.08), rig.hx.y * (SKULL[0] * 1.08), rig.hx.z * (SKULL[0] * 1.08)},
            {rig.hy.x * (SKULL[1] * 1.08), rig.hy.y * (SKULL[1] * 1.08), rig.hy.z * (SKULL[1] * 1.08)},
            {rig.hz.x * (SKULL[2] * 1.08), rig.hz.y * (SKULL[2] * 1.08), rig.hz.z * (SKULL[2] * 1.08)}
        );

        // Paint each ear cleanly using its smooth capsule-hull SDF contour
        auto paintEarPatch = [&](int earPart, RGBA col) {
            int box[4];
            partBox(earPart, box);
            marchingSquares(partSDF_[earPart].data(), 0.3, 2, box);
            ctx.setFillStyle(col);
            traceContours(ctx);
            ctx.fill();
        };

        // Per-sample C1-smooth surface-depth-tested tail bands, split cleanly against the skull's real
        // front surface so curled sleeping tails NEVER chop/pop with breathing, NEVER disconnect at
        // the rump junction, and tuck smoothly behind the chin/body from all 360 degrees (Issue #9, #18).
        auto paintTailPatches = [&](bool onlyFrontOfHead, bool checkHeadSplit) {
            constexpr int kAllMask     = (1 << 9) - 1;
            constexpr int kTailBit     = (1 << PART_TAIL);
            constexpr int kHeadMask    = (1 << PART_SKULL) | (1 << PART_EARL) | (1 << PART_EARR);
            constexpr int kBodyLegMask = kAllMask & ~(kTailBit | kHeadMask);
            constexpr int kNonTailMask = kAllMask & ~kTailBit;

            auto sampleTail = [&](double u) -> Vec3 {
                double cu = clamp(u, 0.0, static_cast<double>(TAIL_N));
                int idx = std::min(TAIL_N - 1, static_cast<int>(std::floor(cu)));
                return lerpV(rig.tail[idx], rig.tail[idx + 1], cu - idx);
            };
            // Returns C1-continuous visibility weight in [0, 1] with zero silhouette-rim cliff.
            auto tailVisAt = [&](double u, Proj2& outP, double& outR) -> double {
                outP = project(sampleTail(u));
                outR = SolvedRig::tailR(u);
                double tol = (u < 2.5) ? (outR + 3.2) : (outR + 2.2);
                if (!checkHeadSplit) {
                    return 1.0 - occlusionAt(outP.x, outP.y, outP.depth + tol, kNonTailMask, 2.6);
                }
                double bodyVis = 1.0 - occlusionAt(outP.x, outP.y, outP.depth + tol, kBodyLegMask, 2.6);
                if (bodyVis <= 0.02) return 0.0;

                if (!onlyFrontOfHead) {
                    // Behind-head pass: draw full tail over body/legs; paintHeadAndEars() then masks
                    // any portion tucked behind the chin/skull with sub-pixel smoothness.
                    return bodyVis;
                }
                // In-front-of-head pass: C1-smooth against real skull surface AND headEF depth.
                double headVis = 1.0 - occlusionAt(outP.x, outP.y, outP.depth + outR + 0.6, kHeadMask, 2.2);
                double rimVis  = smooth((outP.depth + outR * 0.5) - headEF.depth, -1.5, 2.5);
                return bodyVis * headVis * rimVis;
            };
            auto paintTailSpan = [&](double uStart, double uEnd, RGBA col, double padR = 1.55) {
                ctx.setFillStyle(col);
                ctx.beginPath();
                int steps = std::max(1, static_cast<int>(std::ceil((uEnd - uStart) * 8.0)));
                for (int s = 0; s <= steps; ++s) {
                    double u = mix(uStart, uEnd, static_cast<double>(s) / steps);
                    Proj2 p0; double rBase = 0.0;
                    double vis = tailVisAt(u, p0, rBase);
                    if (vis <= 0.02) continue;
                    double r0 = (rBase + padR + (custom_ ? 7.5 * g_look.messy() * smooth(u, 1.0, 6.0) : 0.0)) * vis; // couvre aussi les mèches
                    ctx.moveTo(p0.x + r0, p0.y);
                    ctx.arc(p0.x, p0.y, r0, 0.0, TAU);
                }
                ctx.fill();
            };

            if (pat == PAT_POINT || pat == PAT_VAN || pat == PAT_TUXEDO) {
                paintTailSpan(0.0, static_cast<double>(TAIL_N), pat == PAT_TUXEDO ? pal.fur : colOrange, 1.65);
                return;
            }
            if (rig.jianzhou || pat == PAT_SPOTTED) {
                // Continuous warm tabby base from root (0) to tip (TAIL_N) seamlessly joining the rump saddle
                paintTailSpan(0.0, static_cast<double>(TAIL_N), pal.tabby, 1.65);
                // Smooth 3D curved dark-brown tabby rings along the visible tail segments (zero sharp quad corners)
                ctx.setFillStyle(pal.stripe);
                ctx.beginPath();
                for (double m : {1.4, 3.2, 5.0, 6.8, 8.6, 10.2}) {
                    Proj2 pc; double rBase = 0.0;
                    double ringVis = tailVisAt(m, pc, rBase);
                    if (ringVis <= 0.05) continue;
                    Vec3 pt3 = sampleTail(m);
                    Vec3 tan3 = nrm(sub(sampleTail(m + 0.35), sampleTail(m - 0.35)), {0, 1, 0});
                    Vec3 refN = nrm(add(Vec3{0.0, SE, CE}, tan3, -dot({0.0, SE, CE}, tan3)), {0, 1, 0});
                    Vec3 sideN = cross(tan3, refN);
                    double rad = rBase + 1.25;
                    drawStripeBand(ctx, [&](double k) -> BandPt {
                        double a = k * 1.65;
                        Vec3 n = add(add({}, refN, std::cos(a)), sideN, std::sin(a));
                        return {add(pt3, n, rad), n, tan3};
                    }, 1.05 * ringVis, 10, rBase + 2.8, false);
                }
                ctx.fill();
                // Dark tail tip cap
                paintTailSpan(static_cast<double>(TAIL_N) - 1.15, static_cast<double>(TAIL_N), pal.stripe, 1.45);
                return;
            }
            paintTailSpan(0.0, 6.35, colOrange, 1.55);
            paintTailSpan(6.2, static_cast<double>(TAIL_N), colBlack, 1.55);
        };

        // Keep saddle markings on the back, leaving the chest and belly white.
        auto spot = [&](const EllipsoidFrame& ef, Vec3 d, double rad) { // rosette : tache foncée, cœur plus clair
            d = nrm(d);
            fillEllipsoidCap(ctx, ef, d, std::cos(rad), colOrange, 14);
            if (rad > 0.12) fillEllipsoidCap(ctx, ef, nrm(add(d, {0.02, 0.03, 0.0})), std::cos(rad * 0.45), colBlack, 10);
        };
        auto paintBodyPatches = [&]() {
            if (pat == PAT_POINT || pat == PAT_VAN) return;
            if (pat == PAT_TUXEDO) { // plastron
                fillEllipsoidCap(ctx, bodyEF, nrm({0.0, -0.35, 0.94}), 0.60, colOrange);
                fillEllipsoidCap(ctx, bodyEF, {0.0, -1.0, 0.0}, 0.80, colOrange);
                return;
            }
            if (pat == PAT_SPOTTED) {
                for (double sd : {1.0, -1.0}) {
                    static constexpr double sp[][4] = {
                        {0.22, 0.95, 0.55, .17}, {0.30, 0.95, 0.10, .19}, {0.24, 0.95, -0.36, .18}, {0.62, 0.72, 0.34, .18}, {0.70, 0.70, -0.10, .20},
                        {0.60, 0.70, -0.52, .18}, {0.92, 0.36, 0.18, .16}, {0.95, 0.30, -0.26, .18}, {0.78, 0.36, -0.66, .16}, {0.99, -0.06, -0.04, .13},
                        {0.80, 0.30, 0.62, .14}, {0.30, 0.55, -0.90, .15}, {0.92, -0.08, -0.45, .12}, {0.86, -0.02, 0.45, .11}};
                    for (const auto& q : sp) spot(bodyEF, {q[0] * sd, q[1], q[2] + 0.05 * sd}, q[3]);
                }
                return;
            }
            if (rig.jianzhou) {
                // Slightly fuller rear saddle wrap ({0, 0.96, -0.34}, cos 0.36) joins the tail root cleanly
                // while keeping chest, belly, and socks crisp white; bands stay strictly inside the saddle cap.
                Vec3 saddleDir = nrm({0.0, 0.96, -0.34});
                constexpr double saddleCos = 0.36;
                fillEllipsoidCap(ctx, bodyEF, saddleDir, saddleCos, pal.tabby, 32);
                drawJianzhouBands(ctx, bodyCenter, right, up, fwd,
                                  bodyR + 1.4, bodyR + 1.2, halfLen + bodyR + 1.5,
                                  saddleDir, saddleCos, pal.stripe, hi);
                return;
            }
            // Warm orange patch on upper-right back & shoulder (kept high enough so chest/neck stays white)
            fillEllipsoidCap(ctx, bodyEF, {-0.58, 0.72, 0.24}, 0.55, colOrange);
            // Charcoal-black saddle patch across upper-left back & rump
            fillEllipsoidCap(ctx, bodyEF, {0.58, 0.68, -0.34}, 0.52, colBlack);
            // Cute orange haunch/hip spot on left rear (balances left 3/4 view!)
            fillEllipsoidCap(ctx, bodyEF, {0.84, 0.26, -0.48}, 0.72, colOrange);
            // Cute charcoal-black flank spot on right rear (balances right 3/4 view!)
            fillEllipsoidCap(ctx, bodyEF, {-0.80, 0.38, -0.46}, 0.74, colBlack);
        };

        // Re-paint white lower socks & paws using C1-smooth occlusion testing against ONLY the
        // relevant occluder (PART_BODY before tail/head, or PART_SKULL/EARS for raised front paws
        // over the cheek). Eliminates whole-leg threshold pops, silhouette-rim jumps, sibling-leg
        // mutual clipping, and curled-tail vs leg conflicts across all 360 degrees (Issue #8, #9, #18).
        auto paintCloserWhiteLegs = [&](bool frontPawsOverHead) {
            ctx.setFillStyle(colSock);
            for (int idx = 0; idx < 4; ++idx) {
                const auto& lg = rig.legs[idx];
                if (frontPawsOverHead && !lg.front) continue;
                Vec3 aA = lerpV(lg.hip, lg.front ? rig.chest : rig.pelvis, 0.22);
                Vec3 midK{lg.knee.x * 1.7 - (lg.hip.x + lg.paw.x) * 0.35,
                          lg.knee.y * 1.7 - (lg.hip.y + lg.paw.y) * 0.35,
                          lg.knee.z * 1.7 - (lg.hip.z + lg.paw.z) * 0.35};
                // Front legs keep crisp lower-forearm socks; rear legs stay neatly on lower ankle & paw
                // so hip/rump orange & black saddle markings remain smooth and continuous from 360 deg.
                double tStart = lg.front ? 0.50 : (4.0 / 6.0);
                double r0 = (lg.front ? 6.2 : 6.0) * bulk;
                double r1 = (lg.front ? 5.6 : 5.4) * bulk;

                auto legVis = [&](const Proj2& pt) -> double {
                    constexpr int kBodyMask    = (1 << PART_BODY);
                    constexpr int kHeadMask    = (1 << PART_SKULL) | (1 << PART_EARL) | (1 << PART_EARR);
                    constexpr int kSkipNonHead = ~kHeadMask;
                    if (!frontPawsOverHead) {
                        if (!custom_) return 1.0 - occlusionAt(pt.x, pt.y, pt.depth + 2.0, kBodyMask, 2.5);
                        double v = 1.0 - occlusionAt(pt.x, pt.y, pt.depth + 2.0 + 7.5 * g_look.fluff(), kBodyMask, 2.5);
                        return v * smooth(v, 0.15, 0.6); // pas de petit point isolé quand le poil long couvre la patte
                    }
                    // Second pass over head: only activate where the raised front paw actually overlaps
                    // and sits closer than the skull/ears (e.g., GroomPaw / PawSwat), never touching cheeks in Sleep.
                    double headD = depthAt(pt.x, pt.y, kSkipNonHead);
                    if (headD <= -1e8) return 0.0;
                    return 1.0 - occlusionAt(pt.x, pt.y, pt.depth + 0.5, kHeadMask, 2.0);
                };

                ctx.beginPath();
                constexpr int kSteps = 10;
                for (int s = 0; s <= kSteps; ++s) {
                    double t = mix(tStart, 1.0, static_cast<double>(s) / kSteps);
                    Proj2 pt = project(bez(aA, midK, lg.paw, t));
                    double vis = legVis(pt);
                    if (vis <= 0.02) continue;
                    double rad = ((1 - t) * (1 - t) * r0 + 2 * t * (1 - t) * r1 + t * t * 5.0) * vis;
                    ctx.moveTo(pt.x + rad, pt.y);
                    ctx.arc(pt.x, pt.y, rad, 0.0, TAU);
                }
                Proj2 fp = project(lg.foot);
                double fVis = legVis(fp);
                if (fVis > 0.02) {
                    double fRad = 5.5 * fVis;
                    ctx.moveTo(fp.x + fRad, fp.y);
                    ctx.arc(fp.x, fp.y, fRad, 0.0, TAU);
                }
                ctx.fill();
            }
        };

        // Paint head + classic asymmetric "八字开脸" calico bangs + smooth solid colored ears.
        // Note: partSDF_[PART_EARL/R] includes the skull base for smooth ear-melt, so we paint
        // both ears FIRST and then paint the creamy-white skull + forehead patches on top —
        // leaving silky-smooth colored ear silhouettes seamlessly joined to the matching bangs!
        auto paintHeadAndEars = [&]() {
            if (pat == PAT_POINT || pat == PAT_TUXEDO || pat == PAT_SPOTTED || pat == PAT_VAN) {
                RGBA ear = (pat == PAT_POINT || pat == PAT_VAN) ? colOrange : pal.fur;
                paintEarPatch(PART_EARL, ear);
                paintEarPatch(PART_EARR, ear);
                fillEllipsoidOutline(ctx, headEF, pal.fur, 36);
                double k = 1.115;
                EllipsoidFrame cap = makeEllipsoidFrame(rig.head,
                    {rig.hx.x * (SKULL[0] * k), rig.hx.y * (SKULL[0] * k), rig.hx.z * (SKULL[0] * k)},
                    {rig.hy.x * (SKULL[1] * k), rig.hy.y * (SKULL[1] * k), rig.hy.z * (SKULL[1] * k)},
                    {rig.hz.x * (SKULL[2] * k), rig.hz.y * (SKULL[2] * k), rig.hz.z * (SKULL[2] * k)});
                if (pat == PAT_POINT) { // masque, bord fondu
                    RGBA soft{static_cast<uint8_t>((pal.fur.r + colOrange.r) / 2), static_cast<uint8_t>((pal.fur.g + colOrange.g) / 2), static_cast<uint8_t>((pal.fur.b + colOrange.b) / 2)};
                    fillEllipsoidCap(ctx, cap, nrm({0.0, -0.08, 1.0}), 0.70, soft, 36);
                    fillEllipsoidCap(ctx, cap, nrm({0.0, -0.10, 1.0}), 0.77, colOrange, 36);
                } else if (pat == PAT_TUXEDO) { // museau
                    fillEllipsoidCap(ctx, cap, nrm({0.0, -0.62, 0.78}), 0.83, colOrange);
                } else if (pat == PAT_VAN) {
                    fillEllipsoidCap(ctx, cap, nrm({0.74, 0.70, 0.14}), 0.60, colOrange);
                    fillEllipsoidCap(ctx, cap, nrm({-0.74, 0.70, 0.14}), 0.60, colOrange);
                } else {
                    for (double sd : {1.0, -1.0}) {
                        static constexpr double sp[][4] = {{0.16, 0.86, 0.48, .10}, {0.42, 0.80, 0.42, .09}, {0.12, 0.98, 0.05, .11}, {0.45, 0.80, -0.30, .13}, {0.14, 0.75, -0.66, .13},
                                                           {0.86, 0.22, 0.10, .11}, {0.95, -0.20, 0.10, .10}, {0.70, 0.34, -0.60, .13}, {0.30, 0.20, -0.93, .13}};
                        for (const auto& q : sp) spot(cap, {q[0] * sd, q[1], q[2]}, q[3]);
                    }
                }
                return;
            }
            if (rig.jianzhou) {
                paintEarPatch(PART_EARL, pal.tabby);
                paintEarPatch(PART_EARR, pal.tabby);
                drawJianzhouHead(ctx, headEF, pal);
                return;
            }
            double earLDepth = project(rig.earLTip).depth;
            double earRDepth = project(rig.earRTip).depth;
            bool leftCloser = (earLDepth >= earRDepth);
            // Far ear then closer ear (smooth SDF contours)
            paintEarPatch(leftCloser ? PART_EARR : PART_EARL, leftCloser ? colBlack : colOrange);
            paintEarPatch(leftCloser ? PART_EARL : PART_EARR, leftCloser ? colOrange : colBlack);
            // Clean creamy-white skull base ("开脸" white muzzle, cheeks, chin & center blaze)
            fillEllipsoidOutline(ctx, headEF, colWhite, 36);
            // Slightly expanded cap frame (1.035x) eliminates the 0.5px alpha seam at the ear-skull junction
            EllipsoidFrame headCapEF = makeEllipsoidFrame(
                rig.head,
                {rig.hx.x * (SKULL[0] * 1.115), rig.hx.y * (SKULL[0] * 1.115), rig.hx.z * (SKULL[0] * 1.115)},
                {rig.hy.x * (SKULL[1] * 1.115), rig.hy.y * (SKULL[1] * 1.115), rig.hy.z * (SKULL[1] * 1.115)},
                {rig.hz.x * (SKULL[2] * 1.115), rig.hz.y * (SKULL[2] * 1.115), rig.hz.z * (SKULL[2] * 1.115)}
            );
            // Left upper forehead / temple patch in warm orange (#EE8E35), joining orange left ear
            fillEllipsoidCap(ctx, headCapEF, {0.72, 0.72, 0.24}, 0.56, colOrange);
            // Right upper crown / temple patch in warm charcoal-black (#231F1E), joining black right ear
            fillEllipsoidCap(ctx, headCapEF, {-0.72, 0.70, 0.18}, 0.58, colBlack);
            // Warm orange accent on back-left of skull (keeps rear view cute & balanced!)
            fillEllipsoidCap(ctx, headCapEF, {0.38, 0.44, -0.82}, 0.70, colOrange);
        };

        // Strict depth-ordered painter's pass (eliminates curled sleeping-tail flicker & paw-cut holes!):
        // - Body & body-level white legs ALWAYS paint before surface-depth-tested tail segments,
        //   so curled tails stay rock-solid across breathing cycles and never get punched by white paws.
        // - Head splits behind-head vs in-front-of-head tail segments cleanly with zero edge bleed.
        bool headInFrontOfBody = (headEF.depth >= bodyEF.depth - 2.0);
        if (!headInFrontOfBody) {
            paintHeadAndEars();
            paintBodyPatches();
            paintCloserWhiteLegs(false);
            paintTailPatches(false, false); // all surface-visible tail segments over back-facing body/legs
        } else {
            paintBodyPatches();
            paintCloserWhiteLegs(false);
            paintTailPatches(false, true);  // tail segments visible over body/legs, smoothly masked by head
            paintHeadAndEars();
            paintTailPatches(true, true);   // tail segments genuinely closer than skull surface
            paintCloserWhiteLegs(true);     // raised front paws over cheek (e.g. GroomPaw/PawSwat)
        }
    }

    struct DecalPt { double u, v, f; bool ok; };

    struct DecalProjector {
        const CatRig* rig;
        const SolvedRig* solved;
        double h, p, T, F;
        Vec3 iA, W;

        DecalPt eval(double b, double qA) const {
            double i = h + iA.x * b + W.x * qA;
            double I = p + iA.y * b + W.y * qA;
            double E = T + iA.z * b + W.z * qA;
            double S = 1.0 / std::sqrt((i / SKULL[0]) * (i / SKULL[0]) +
                                       (I / SKULL[1]) * (I / SKULL[1]) +
                                       (E / SKULL[2]) * (E / SKULL[2]));
            i *= S; I *= S; E *= S;
            double U = i / (SKULL[0] * SKULL[0]);
            double m = I / (SKULL[1] * SKULL[1]);
            double D = E / (SKULL[2] * SKULL[2]);
            double u = std::sqrt(U * U + m * m + D * D);
            double k = solved->hx.y * U + solved->hy.y * m + solved->hz.y * D;
            double f = solved->hx.z * U + solved->hy.z * m + solved->hz.z * D;
            Vec3 v = solved->hp(i, I, E);
            double BA = (k * SE + f * CE) / u / HEAD_SCALE;
            double uA = v.x;
            double AA = v.z * SE - v.y * CE;
            double N = v.z * CE + v.y * SE;
            return {uA, AA, BA, BA > 0.06 && rig->depthAt(uA, AA, 1 << PART_SKULL) < N + F};
        }
    };

    DecalProjector makeDecal(const SolvedRig& solved, double az, double el, double bias = 0.3) const {
        double A = std::sin(az) * std::cos(el);
        double e = std::sin(el);
        double a = std::cos(az) * std::cos(el);
        double c = 1.0 / std::sqrt((A / SKULL[0]) * (A / SKULL[0]) +
                                   (e / SKULL[1]) * (e / SKULL[1]) +
                                   (a / SKULL[2]) * (a / SKULL[2]));
        double h = A * c, p = e * c, T = a * c;
        Vec3 R = nrm({h / (SKULL[0] * SKULL[0]), p / (SKULL[1] * SKULL[1]), T / (SKULL[2] * SKULL[2])});
        Vec3 iA = nrm({R.z, 0.0, -R.x}, {1, 0, 0});
        Vec3 W = cross(R, iA);
        return {this, &solved, h, p, T, bias, iA, W};
    }

    static void strokeDecal(Canvas2D& ctx, const std::vector<DecalPt>& Q, bool closed, double F, double minW) {
        size_t G = Q.size();
        double X = 0.0;
        size_t A = 0;
        for (const auto& e : Q) if (e.ok) { X += e.f; ++A; }
        if (A < 2) return;
        ctx.setLineWidth(std::max(minW, F * (0.45 + 0.55 * clamp(X / A * 1.15, 0.0, 1.0))));
        ctx.beginPath();
        if (closed && A == G) {
            for (size_t a = 0; a < G; ++a) {
                if (a == 0) ctx.moveTo(Q[a].u, Q[a].v);
                else ctx.lineTo(Q[a].u, Q[a].v);
            }
            ctx.closePath();
        } else {
            size_t e = 0;
            if (closed) while (e < G && Q[e].ok) ++e;
            bool pen = false;
            for (size_t c = 0; c < G; ++c) {
                const auto& h = Q[(e + c) % G];
                if (h.ok) {
                    if (pen) ctx.lineTo(h.u, h.v);
                    else ctx.moveTo(h.u, h.v);
                    pen = true;
                } else {
                    pen = false;
                }
            }
        }
        ctx.stroke();
    }

    void drawFace(Canvas2D& ctx, const SolvedRig& rig, const CatPose& y, const CoatPalette& pal, double scale, bool hi) const {
        const auto& G = y.eyes;
        double minW = 0.95 / scale;
        double baseAlpha = ctx.globalAlpha();
        double a = clamp(G.open, 0.0, 1.25);
        double c = clamp(G.happy, 0.0, 1.0);
        double h = clamp(G.dizzy, 0.0, 1.0);

        auto star = [&](const DecalProjector& W, double cx, double cy, double r, int tips, double inner, RGBA col) {
            Pts q;
            for (int k = 0; k < 2 * tips; ++k) { double t = PI * k / tips, d = k % 2 ? r * inner : r; auto e = W.eval(cx + std::sin(t) * d, cy + std::cos(t) * d); if (e.ok) q.push_back({e.u, e.v}); }
            if (q.size() < 5) return;
            ctx.setFillStyle(col); tracePts(ctx, q, true); ctx.fill();
        };
        if (custom_ && g_look.pattern == PAT_STAR) { // étoile au milieu du front
            auto W = makeDecal(rig, 0.0, 0.74);
            double v = smooth(W.eval(0, 0).f, 0.05, 0.3);
            if (v > 0.0) { ctx.setGlobalAlpha(baseAlpha * v); star(W, 0.0, 0.0, 6.0, 5, 0.48, pal.patch1); ctx.setGlobalAlpha(baseAlpha); }
        }

        for (double side : {1.0, -1.0}) {
            auto W = makeDecal(rig, side * EYE_AZ + clamp(G.lookX, -1.0, 1.0) * 0.09,
                               EYE_EL + clamp(G.lookY, -1.0, 1.0) * 0.09);
            double b = smooth(W.eval(0, 0).f, 0.08, 0.26);
            if (b <= 0.0) continue;
            ctx.setGlobalAlpha(baseAlpha * b);
            std::vector<DecalPt> qA;
            double i = std::max(c, 1.0 - smooth(a, 0.3, 0.55));
            ctx.setStrokeStyle((h > 0.5 || i > 0.5) ? pal.lid : (custom_ && side > 0 ? pal.eyeL : pal.eye));

            if (h > 0.5) {
                int k = hi ? 44 : 30;
                double f = G.phase * side;
                double v = EYE_R + 0.5;
                qA.reserve(k + 1);
                for (int BA = 0; BA <= k; ++BA) {
                    double uA = static_cast<double>(BA) / k;
                    double AA = uA * TAU * 2.15 + f;
                    double N = v * (0.06 + 0.94 * uA);
                    qA.push_back(W.eval(std::cos(AA) * N * side, std::sin(AA) * N));
                }
                strokeDecal(ctx, qA, false, EYE_W * 0.92, minW);
                continue;
            }

            if (custom_ && g_look.eyes == 1 && i <= 0.5) { // gros yeux noirs : reflet blanc et éclat en étoile
                const double op = std::min(a, 1.0), rx = 9.0, ry = 10.6 * mix(0.35, 1.0, op) * (a > 1.0 ? a : 1.0);
                std::vector<DecalPt> o;
                for (int k = 0; k < 40; ++k) { double t = TAU * k / 40; o.push_back(W.eval(rx * std::cos(t), ry * std::sin(t))); }
                Pts q; for (const auto& e : o) if (e.ok) q.push_back({e.u, e.v});
                if (q.size() < 6) continue;
                ctx.setFillStyle(RGBA::fromHex(0x15161C)); tracePts(ctx, q, true); ctx.fill();
                if (lum(pal.fur) < 70) { ctx.setStrokeStyle(side > 0 ? pal.eyeL : pal.eye); strokeDecal(ctx, o, true, 1.2, minW); } // visible aussi sur un chat noir
                Pts g; for (int k = 0; k < 20; ++k) { double t = TAU * k / 20; auto e = W.eval(-2.3 + 3.5 * std::cos(t), ry * 0.40 + 3.7 * op * std::sin(t)); if (e.ok) g.push_back({e.u, e.v}); }
                if (g.size() > 5) { ctx.setFillStyle(RGBA::fromHex(0xFFFFFF)); tracePts(ctx, g, true); ctx.fill(); }
                star(W, 1.8, -ry * 0.38, 5.0 * op, 4, 0.36, side > 0 ? pal.eyeL : pal.eye);
                continue;
            }

            double I = EYE_R * mix(1.0, 0.75, h * 2.0);
            int E = hi ? 40 : 26;
            double S = std::min(a, 1.0);
            double U = (S > 0.12) ? mix(0.3, 1.0, (S - 0.12) / 0.88) : mix(-0.5, 0.3, S / 0.12);
            double m = mix(-0.5, -1.0, std::min(1.0, S / 0.3));
            double D = 0.16 * smooth(S, 0.0, 0.3) * (1.0 - smooth(S, 0.45, 0.95)) * (1.0 - c) * side;
            if (a > 1.0) { U = a; m = -a; }
            U = mix(U, 0.62, c);
            m = mix(m, 0.62, c);
            double u = mix(mix(1.2, 0.0, S), -2.0, c);
            qA.reserve(E);
            double stretchX = mix(1.0, 1.04, std::max(c, 1.0 - S));
            for (int k = 0; k < E; ++k) {
                double f = static_cast<double>(k) / E * TAU;
                double v = std::sin(f);
                qA.push_back(W.eval(std::cos(f) * I * stretchX,
                                    u + I * ((v > 0 ? U * v : -m * v) - (v > 0 ? D * std::cos(f) * v : 0.0))));
            }
            if (pal.hasPupil && i <= 0.5) {
                int okCnt = 0;
                for (const auto& pt : qA) if (pt.ok) ++okCnt;
                if (okCnt > 5) {
                    ctx.setFillStyle(pal.pupil);
                    ctx.beginPath();
                    bool first = true;
                    for (const auto& pt : qA) {
                        if (!pt.ok) continue;
                        if (first) { ctx.moveTo(pt.u, pt.v); first = false; }
                        else ctx.lineTo(pt.u, pt.v);
                    }
                    ctx.closePath();
                    ctx.fill();
                }
            }
            strokeDecal(ctx, qA, true, EYE_W * mix(1.0, 1.12, c) * (i > 0.5 ? 1.0 : pal.eyeW), minW);
        }
        ctx.setGlobalAlpha(baseAlpha);

        // Mouth (open during meow)
        double p = clamp(y.mouth.open, 0.0, 1.15);
        if (p > 0.03) {
            auto iA = makeDecal(rig, 0.0, -0.3, 0.6);
            double W = smooth(iA.eval(0, 0).f, 0.06, 0.24);
            if (W > 0.0) {
                double b = mix(2.8, 8.0, std::sqrt(std::min(1.0, p)));
                double qA = 12.5 * p;
                double I = 3.2;
                int S = hi ? 36 : 22;
                auto fillPoly = [&](const std::vector<std::pair<double, double>>& pts, RGBA col) {
                    std::vector<DecalPt> okPts;
                    for (const auto& pt : pts) {
                        auto dp = iA.eval(pt.first, pt.second);
                        if (dp.ok) okPts.push_back(dp);
                    }
                    if (okPts.size() < 3) return;
                    ctx.setFillStyle(col);
                    ctx.beginPath();
                    for (size_t idx = 0; idx < okPts.size(); ++idx) {
                        if (idx == 0) ctx.moveTo(okPts[idx].u, okPts[idx].v);
                        else ctx.lineTo(okPts[idx].u, okPts[idx].v);
                    }
                    ctx.closePath();
                    ctx.fill();
                };
                ctx.setGlobalAlpha(baseAlpha * W);
                std::vector<std::pair<double, double>> outer, tongue;
                outer.reserve(S); tongue.reserve(S);
                for (int d = 0; d < S; ++d) {
                    double ang = static_cast<double>(d) / S * TAU;
                    double sn = std::sin(ang);
                    outer.push_back({std::cos(ang) * b * (sn < 0 ? 1.0 - 0.1 * sn * sn : 1.0),
                                     I - 1.6 * p + sn * (sn > 0 ? 2.2 * p : qA)});
                    tongue.push_back({std::cos(ang) * b * 0.62,
                                      I - 1.6 * p - qA * 0.72 + sn * qA * (sn > 0 ? 0.26 : 0.2)});
                }
                fillPoly(outer, pal.mouth);
                fillPoly(tongue, RGBA::fromHex(0xF2878C));
                if (p > 0.35) {
                    for (double m : {1.0, -1.0}) {
                        fillPoly({{m * b * 0.74, I - 0.5 * p}, {m * b * 0.34, I + 0.3 * p}, {m * b * 0.52, I - 4.2 * p}},
                                 RGBA::fromHex(0xFFFFFF));
                    }
                }
                ctx.setGlobalAlpha(baseAlpha);
            }
        }

        // Loading spinner on top of head
        double R = clamp(y.spinner.alpha, 0.0, 1.0) * smooth(rig.hz.y * SE + rig.hz.z * CE, -0.5, -0.15);
        if (R > 0.01) {
            auto iA = makeDecal(rig, 0.0, SPIN_EL, 5.0);
            double W = SPIN_R;
            double b = (SPOKE_L - SPOKE_W) * 0.5;
            double qA = SPOKE_W * 0.5;
            double ph = y.spinner.phase - std::floor(y.spinner.phase);
            for (int I = 0; I < 8; ++I) {
                double E = static_cast<double>(I) / 8.0 * TAU;
                double S = std::sin(E), U = std::cos(E);
                auto m = [&](double BA, double uA) { return iA.eval(-(S * BA) - U * uA, U * BA - S * uA); };
                DecalPt D = m(W, 0.0);
                double u = D.ok ? smooth(D.f, 0.16, 0.42) : 0.0;
                if (u < 0.02) continue;
                double k = ph - static_cast<double>(I) / 8.0;
                k -= std::floor(k);
                double f = smooth(k, 0.12, 0.98);
                uint8_t cr = static_cast<uint8_t>(std::lround(mix(pal.spin0[0], pal.spin1[0], f)));
                uint8_t cg = static_cast<uint8_t>(std::lround(mix(pal.spin0[1], pal.spin1[1], f)));
                uint8_t cb = static_cast<uint8_t>(std::lround(mix(pal.spin0[2], pal.spin1[2], f)));
                ctx.setFillStyle(RGBA::fromFloatAlpha(cr, cg, cb, R * u));
                ctx.beginPath();
                for (int BA = 0; BA < 14; ++BA) {
                    double uA = (BA < 7) ? 1.0 : -1.0;
                    double AA = static_cast<double>(BA % 7) / 6.0 * PI - PI * 0.5 + (uA < 0 ? PI : 0.0);
                    DecalPt N = m(W + uA * b + std::cos(AA) * qA, std::sin(AA) * qA);
                    if (BA == 0) ctx.moveTo(N.u, N.v);
                    else ctx.lineTo(N.u, N.v);
                }
                ctx.closePath();
                ctx.fill();
            }
        }
    }

    // 3D curved pink paw pads (1 main palm bean + 3 little toe beans) projected directly onto
    // each foot ellipsoid's underside; automatically appears with natural depth occlusion whenever
    // a paw lifts, swats, grooms, climbs the screen edge, kicks, or rolls belly-up!
    void drawPawPads(Canvas2D& ctx, const SolvedRig& rig, const CatPose& Q, const CoatPalette& pal) const {
        const Vec3 viewDir{0.0, SE, CE};
        const double baseAlpha = ctx.globalAlpha();
        const auto& J = rig.F;

        for (int idx = 0; idx < 4; ++idx) {
            // Suppress pads on paws tucked flat on the ground in upright loaf/sleep poses (curl>0 rotates
            // foot dir downward so soleLocal would otherwise face horizontally out of the sleeping chest)
            const auto& rawLeg = Q.leg(idx);
            if (rawLeg.y < 2.0 && rawLeg.curl > 0.35 && J.vec({0.0, 1.0, 0.0}).y > 0.55) continue;
            const auto& lg = rig.legs[idx];
            Vec3 dA = nrm(cross({0.0, 1.0, 0.0}, lg.dir), {1.0, 0.0, 0.0});
            Vec3 soleLocal = nrm(cross(dA, lg.dir), {0.0, -1.0, 0.0});

            Vec3 fwdW  = nrm(J.vec(lg.dir), {0.0, 0.0, 1.0});
            Vec3 sideW = nrm(J.vec(dA), {1.0, 0.0, 0.0});
            Vec3 soleW = nrm(J.vec(soleLocal), {0.0, -1.0, 0.0});

            // When a front paw lifts high to swat/wave, naturally open the palm slightly toward the paw tip
            // (0 effect while grounded on the floor so standing/walking paws never show pads on top!)
            double highLift = lg.front ? smooth(lg.foot.y - Q.root.y, 11.0, 26.0) : 0.0;
            if (highLift > 0.01 && dot(soleW, viewDir) < 0.45) {
                soleW = nrm(lerpV(soleW, fwdW, 0.56 * highLift), soleW);
                fwdW  = nrm(add(fwdW, soleW, -dot(fwdW, soleW)), fwdW);
                sideW = nrm(cross(fwdW, soleW), sideW);
            }

            double facing = dot(soleW, viewDir);
            double vis = smooth(facing, 0.04, 0.26);
            if (vis <= 0.01) continue;

            // Surface center of the sole on the exact (5.2, 7.0, 4.5) foot ellipsoid
            Vec3 soleCenter = add(lg.foot, soleW, 4.35);
            Proj2 pc = project(soleCenter);
            // Occlusion check against torso, head, tail, and other legs (skip self leg part)
            if (depthAt(pc.x, pc.y, 1 << (1 + idx)) > pc.depth + 1.2) continue;

            auto evalFootSurface = [&](double u, double v) -> Proj2 {
                double r2 = u * u + v * v;
                if (r2 > 0.88) {
                    double s = std::sqrt(0.88 / r2);
                    u *= s; v *= s;
                    r2 = 0.88;
                }
                double w = std::sqrt(std::max(0.05, 1.0 - r2));
                Vec3 p3 = add(add(add(lg.foot, sideW, u * 5.0), fwdW, v * 6.4), soleW, w * 4.45);
                return project(p3);
            };

            auto fillBean = [&](double cu, double cv, double ru, double rv, int segs, bool withSoftEdge) {
                ctx.beginPath();
                for (int s = 0; s < segs; ++s) {
                    double a = static_cast<double>(s) / segs * TAU;
                    Proj2 pt = evalFootSurface(cu + std::cos(a) * ru, cv + std::sin(a) * rv);
                    if (s == 0) ctx.moveTo(pt.x, pt.y);
                    else ctx.lineTo(pt.x, pt.y);
                }
                ctx.closePath();
                if (withSoftEdge) {
                    ctx.setStrokeStyle(RGBA::fromFloatAlpha(196, 86, 108, 0.52));
                    ctx.setLineWidth(0.75);
                    ctx.stroke();
                }
                ctx.setFillStyle(pal.pad);
                ctx.fill();
            };

            ctx.save();
            ctx.setGlobalAlpha(baseAlpha * vis * 0.96);
            // Subtle warm-rose contour on Orange coat so pastel pink beans pop crisply even at small/medium desktop size
            bool needEdge = pal.hasStripe;
            // Main palm cushion bean
            fillBean(0.0, -0.14, 0.43, 0.31, 14, needEdge);
            // 3 adorable little toe beans fanned toward the front of the paw
            fillBean(-0.40, 0.27, 0.19, 0.18, 10, needEdge);
            fillBean( 0.00, 0.43, 0.20, 0.19, 10, needEdge);
            fillBean( 0.40, 0.27, 0.19, 0.18, 10, needEdge);
            ctx.restore();
        }
        ctx.setGlobalAlpha(baseAlpha);
    }

    // ===== Ajout Lazuli : robe libre et accessoires =====
    static CoatPalette customPalette() {
        const CatLook& L = g_look;
        CoatPalette p = BLACK_PAL;
        p.fur = RGBA::fromHex(L.fur);
        p.patch1 = p.tabby = p.stripe = RGBA::fromHex(L.m1);
        p.patch2 = RGBA::fromHex(L.m2);
        if (L.pattern == PAT_TABBY_WHITE) p.stripe = p.patch2;
        if (L.pattern == PAT_SPOTTED) p.tabby = p.fur;
        p.hasStripe = (L.pattern == PAT_TABBY);
        double lf = lum(p.fur);
        p.rim = lf < 70 ? shade(p.fur, 0.24) : shade(p.fur, -0.30);
        p.eye = RGBA::fromHex(L.eyeR);
        p.eyeL = RGBA::fromHex(L.eyeL);
        double face = L.pattern == PAT_POINT || L.pattern == PAT_TABBY_WHITE ? lum(p.patch1) : lf;
        p.hasPupil = face > 40;
        p.pupil = RGBA::fromHex(0x1D0D04);
        p.eyeW = face > 40 ? 1.35 : 1.0;
        p.lid = face < 95 ? shade(p.eye, 0.25) : shade(p.fur, -0.78);
        p.mouth = RGBA::fromHex(face < 40 ? 0xA32A38 : 0x7A1E2A);
        p.pad = RGBA::fromHex(L.pad);
        RGBA sp = shade(p.fur, lf < 70 ? 0.24 : -0.45);
        p.spin1[0] = sp.r; p.spin1[1] = sp.g; p.spin1[2] = sp.b;
        return p;
    }

    using Pts = std::vector<std::pair<double, double>>;
    struct Shape { Pts p; RGBA c; double w = 0; }; // w > 0 : trait, sinon surface pleine
    std::vector<Shape> acc_;
    bool accBehind_ = false;
    double accAlpha_ = 1.0;

    static Pts hull(Pts p) {
        std::sort(p.begin(), p.end());
        Pts h(p.size() * 2);
        size_t k = 0;
        auto cr = [](auto& o, auto& a, auto& b) { return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first); };
        for (size_t i = 0; i < p.size(); ++i) { while (k >= 2 && cr(h[k - 2], h[k - 1], p[i]) <= 0) --k; h[k++] = p[i]; }
        for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) { while (k >= t && cr(h[k - 2], h[k - 1], p[i]) <= 0) --k; h[k++] = p[i]; }
        h.resize(k > 1 ? k - 1 : k);
        return h;
    }
    static void tracePts(Canvas2D& ctx, const Pts& p, bool close) {
        ctx.beginPath();
        for (size_t i = 0; i < p.size(); ++i) i ? ctx.lineTo(p[i].first, p[i].second) : ctx.moveTo(p[i].first, p[i].second);
        if (close) ctx.closePath();
    }

    // Le chapeau suit la tête en 3D : chaque pièce est l'enveloppe d'anneaux projetés.
    void buildAccessories(const SolvedRig& rig, const CatPose& Q) {
        acc_.clear();
        if (!custom_ || !g_look.hat) return;
        const Vec3 view{0.0, SE, CE};
        accBehind_ = dot(rig.hy, view) < -0.2; // tête à l'envers : le chapeau passe derrière
        accAlpha_ = 1.0 - clamp(Q.spinner.alpha, 0.0, 1.0); // laisse la place à la roue d'attente
        const RGBA col = RGBA::fromHex(g_look.accent), dark = shade(col, -0.28), light = shade(col, 0.35), white = RGBA::fromHex(0xF7F4EE), gold = RGBA::fromHex(0xF0BE3C);
        const double k = g_look.hat == 1 || g_look.hat == 6 ? 1.2 : 1.32; // agrandi à partir du crâne
        auto at = [&](double x, double y, double z) { Proj2 q = project(rig.hp(x * (g_look.hat == 1 || g_look.hat == 6 ? 1.0 : k), 17.0 + (y - 17.0) * k, z * k)); return std::pair<double, double>{q.x, q.y}; };
        auto ring = [&](double r, double y, double cx = 0, double cz = 0) { Pts o; for (int i = 0; i < 28; ++i) { double a = TAU * i / 28; o.push_back(at(cx + r * std::cos(a), y, cz + r * std::sin(a))); } return o; };
        auto join = [](Pts a, const Pts& b) { a.insert(a.end(), b.begin(), b.end()); return hull(a); };
        auto ball = [&](double x, double y, double z, double r, RGBA c) { auto o = at(x, y, z); r *= k; Pts p; for (int i = 0; i < 20; ++i) p.push_back({o.first + r * std::cos(TAU * i / 20), o.second + r * std::sin(TAU * i / 20)}); acc_.push_back({p, c}); };
        auto flat = [&](double cx, double cy, double cz, auto fn, int n) { Pts p; for (int i = 0; i < n; ++i) { auto [x, y] = fn(TAU * i / n); p.push_back(at(cx + x * k, cy + y, cz)); } return p; };
        switch (g_look.hat) {
            case 1: // nœud sur l'oreille
                for (double s : {1.0, -1.0}) acc_.push_back({flat(13, 22, 9, [&](double u) { return std::pair{s * 6.8 * (1 - std::cos(u)), 9.5 * std::sin(u) * std::sin(u / 2) + s * 2.0 * (1 - std::cos(u))}; }, 24), col});
                ball(13, 22, 9.5, 3.0, dark);
                break;
            case 2: { // couronne
                const int n = 40;
                auto wall = [&](bool front) { Pts p, top; for (int i = 0; i <= n; ++i) { double a = (front ? 0 : PI) + PI * i / n; double x = 12 * std::cos(a), z = 12 * std::sin(a);
                        double tooth = std::fabs(std::fmod(a / TAU * 7 + 0.25, 1.0) - 0.5) * 2; p.push_back(at(x, 16.5, z)); top.push_back(at(x * 1.12, 23 + 9 * tooth, z * 1.12)); }
                    p.insert(p.end(), top.rbegin(), top.rend()); return p; };
                acc_.push_back({wall(false), dark}); acc_.push_back({wall(true), col});
                for (double a : {0.9, PI / 2, PI - 0.9}) ball(12.4 * std::cos(a), 20.5, 12.4 * std::sin(a), 1.5, white);
                break; }
            case 3: { // chapeau de fête
                Pts tip{at(0, 46, 0)};
                for (int i = 0; i < 5; ++i) acc_.push_back({join(ring(11 * (1 - i / 5.0), 16 + 30 * i / 5.0), tip), i % 2 ? white : col});
                ball(0, 47, 0, 3.2, gold);
                break; }
            case 4: // sorcier
                acc_.push_back({hull(ring(20, 17.5)), dark});
                acc_.push_back({join(ring(11.6, 18), ring(10.4, 21.8)), gold});
                acc_.push_back({join(ring(10.4, 21.8), ring(5.5, 34, 1, -2)), col});
                acc_.push_back({join(ring(5.5, 34, 1, -2), Pts{at(10, 47, -5)}), col});
                break;
            case 5: // Noël
                acc_.push_back({join(ring(12, 18), ring(7, 32, 3, -1)), col});
                acc_.push_back({join(ring(7, 32, 3, -1), Pts{at(16, 35, 0), at(15, 31, 0)}), col});
                acc_.push_back({join(ring(13.5, 16), ring(13.5, 20)), white});
                ball(17, 32, 1, 3.6, white);
                break;
            case 6: // fleur
                for (int i = 0; i < 5; ++i) { double a = TAU * i / 5 + 0.3; acc_.push_back({flat(14 + 5 * std::cos(a), 21 + 5 * std::sin(a), 10, [&](double u) { return std::pair{4.1 * std::cos(u), 4.1 * std::sin(u)}; }, 18), i % 2 ? col : shade(col, 0.12)}); }
                ball(14, 21, 10.5, 2.5, gold);
                break;
            case 7: { // auréole
                Pts p = ring(13, 47); p.push_back(p[0]);
                acc_.push_back({p, col, 3.0}); acc_.push_back({p, light, 1.0});
                break; }
            case 8: // haut-de-forme
                acc_.push_back({hull(ring(18, 17.5)), dark});
                acc_.push_back({join(ring(11, 18), ring(11.3, 22.5)), white});
                acc_.push_back({join(ring(11.3, 22.5), ring(12.5, 36)), col});
                acc_.push_back({hull(ring(12.5, 36)), light});
                break;
            case 9: // béret
                acc_.push_back({join(ring(12, 17), ring(18, 22, 3, -1)), dark});
                acc_.push_back({join(ring(18.5, 22, 3, -1), ring(9, 28, 3, -1)), col});
                acc_.push_back({Pts{at(3, 28, -1), at(3.5, 32, -1)}, dark, 1.8});
                break;
            case 11: // antennes : de la couleur du pelage
                for (double s : {1.0, -1.0}) {
                    const RGBA fur = RGBA::fromHex(g_look.fur);
                    Pts o; for (int i = 0; i <= 14; ++i) { double t = i / 14.0; o.push_back(at(s * (4.5 + 7.5 * t * t), 15 + 21 * std::sin(t * 1.75), 8 + 3 * t)); }
                    acc_.push_back({o, shade(fur, lum(fur) < 70 ? 0.3 : -0.35), 2.4});
                    ball(s * 12, 35.5, 11, 3.0, shade(fur, 0.18));
                }
                break;
            default: // petites cornes
                for (double s : {1.0, -1.0}) { Pts o, in; for (int i = 0; i <= 12; ++i) { double t = i / 12.0, x = 9 + 7 * t - 5 * t * t, y = 16 + 20 * t, w = 3.6 * (1 - t); o.push_back(at(s * (x + w), y, 8 + 2 * t)); in.push_back(at(s * (x - w), y, 8 + 2 * t)); }
                    o.insert(o.end(), in.rbegin(), in.rend()); acc_.push_back({o, col}); }
        }
    }
    void outlineAccessories(Canvas2D& ctx) const { // même contour autocollant que le chat
        if (acc_.empty()) return;
        double a = ctx.globalAlpha();
        ctx.setGlobalAlpha(a * accAlpha_);
        ctx.setStrokeStyle(COL_STICKER);
        for (const auto& s : acc_) { ctx.setLineWidth(s.w + 2 * OUTLINE_ISO); tracePts(ctx, s.p, s.w <= 0); ctx.stroke(); }
        ctx.setGlobalAlpha(a);
    }
    void fillAccessories(Canvas2D& ctx, bool behind) const {
        if (acc_.empty() || behind != accBehind_) return;
        double a = ctx.globalAlpha();
        ctx.setGlobalAlpha(a * accAlpha_);
        for (const auto& s : acc_) {
            if (s.w > 0) { ctx.setStrokeStyle(s.c); ctx.setLineWidth(s.w); tracePts(ctx, s.p, false); ctx.stroke(); }
            else { // fin liseré : un bonnet blanc reste lisible sur un chat blanc
                ctx.setStrokeStyle(shade(s.c, -0.22)); ctx.setLineWidth(1.1); tracePts(ctx, s.p, true); ctx.stroke();
                ctx.setFillStyle(s.c); tracePts(ctx, s.p, true); ctx.fill();
            }
        }
        ctx.setGlobalAlpha(a);
    }

    void drawNeck(Canvas2D& ctx, const SolvedRig& rig) const {
        if (!g_look.neck) return;
        const Vec3 view{0.0, SE, CE};
        const RGBA col = RGBA::fromHex(g_look.accent), dark = shade(col, -0.28);
        Vec3 n = nrm(sub(rig.head, rig.chest), {0, 1, 0});
        Vec3 fwd = nrm(add(rig.hz, n, -dot(rig.hz, n)), {0, 0, 1});
        Vec3 side = cross(n, fwd);
        Vec3 c = lerpV(rig.chest, rig.head, 0.30);
        double R = 15.2 * mix(std::min(1.0, g_look.bulk()), g_look.bulk(), smooth(rig.chest.y - rig.root.y, 14.0, 21.0)), th = g_look.neck == 3 ? 3.6 : 1.9;
        constexpr int kHide = ((1 << 9) - 1) & ~(1 << PART_BODY);
        auto dab = [&](double a, double down, double grow, double rad, double facingMin) -> std::pair<Proj2, double> {
            Vec3 d = add(add({}, fwd, std::cos(a)), side, std::sin(a));
            Proj2 q = project(add(add(c, d, R + grow), n, -down));
            double vis = smooth(dot(d, view), facingMin, facingMin + 0.25) * (1.0 - occlusionAt(q.x, q.y, q.depth + 1.5, kHide, 2.2));
            return {q, rad * vis};
        };
        auto dot2 = [&](Proj2 q, double r, RGBA cc) { if (r < 0.2) return; ctx.setFillStyle(cc); ctx.beginPath(); ctx.arc(q.x, q.y, r, 0.0, TAU); ctx.fill(); };
        ctx.setFillStyle(col);
        ctx.beginPath();
        for (int i = 0; i < 72; ++i) {
            auto [q, r] = dab(TAU * i / 72, 0.0, 0.0, th, -0.25);
            if (r < 0.2) continue;
            ctx.moveTo(q.x + r, q.y); ctx.arc(q.x, q.y, r, 0.0, TAU);
        }
        ctx.fill();
        if (g_look.neck == 1) {
            auto [q, r] = dab(0.0, 4.2, 1.5, 3.3, -0.1);
            dot2(q, r, RGBA::fromHex(0xB98717)); dot2(q, r * 0.8, RGBA::fromHex(0xF4C94C));
            if (r > 2.0) { ctx.setStrokeStyle(RGBA::fromHex(0x7A5510)); ctx.setLineWidth(0.8); ctx.beginPath(); ctx.moveTo(q.x - r * 0.55, q.y + 0.4); ctx.lineTo(q.x + r * 0.55, q.y + 0.4); ctx.stroke(); }
        } else if (g_look.neck == 2) {
            auto [q, r] = dab(0.0, 2.0, 1.5, 1.0, -0.1);
            if (r > 0.1) {
                Vec3 up = n;
                Vec3 base = add(add(c, fwd, R + 1.5), n, -2.0);
                for (double s : {1.0, -1.0}) {
                    Pts p;
                    for (auto [x, y] : {std::pair{0.0, 1.2}, {8.5, 5.0}, {9.5, 0.0}, {8.5, -5.0}, {0.0, -1.2}}) { Proj2 t = project(add(add(base, side, s * x * r), up, y * r)); p.push_back({t.x, t.y}); }
                    ctx.setFillStyle(col); tracePts(ctx, p, true); ctx.fill();
                }
                dot2(q, 2.4 * r, dark);
            }
        } else if (g_look.neck == 4) { // gros nœud, étoile au centre
            auto [q, r] = dab(0.0, 1.0, 2.0, 1.0, -0.1);
            if (r > 0.1) {
                const Vec3 base = add(add(c, fwd, R + 2.0), n, -1.0);
                auto at = [&](double x, double y) { Proj2 t = project(add(add(base, side, x * r), n, y * r)); return std::pair<double, double>{t.x, t.y}; };
                for (double s : {1.0, -1.0}) {
                    Pts p, f;
                    for (int i = 0; i < 28; ++i) { double t = TAU * i / 28, x = 7.6 * (1 - std::cos(t)), y = 8.6 * std::sin(t) * std::pow(std::fabs(std::sin(t / 2)), 0.7); p.push_back(at(s * x, y)); f.push_back(at(s * x * 0.62, y * 0.45)); }
                    ctx.setStrokeStyle(shade(col, -0.45)); ctx.setLineWidth(1.6); tracePts(ctx, p, true); ctx.stroke();
                    ctx.setFillStyle(col); ctx.fill();
                    ctx.setFillStyle(dark); tracePts(ctx, f, true); ctx.fill();
                }
                Pts st; for (int k = 0; k < 10; ++k) { double t = PI * k / 5, d = k % 2 ? 2.7 : 5.4; st.push_back(at(std::sin(t) * d, std::cos(t) * d)); }
                ctx.setStrokeStyle(shade(col, -0.45)); ctx.setLineWidth(1.6); tracePts(ctx, st, true); ctx.stroke();
                ctx.setFillStyle(RGBA::fromHex(0xFFE27A)); ctx.fill();
            }
        } else { // pan d'écharpe
            Pts p; double vis = 0;
            for (auto [a, d, w] : {std::tuple{0.42, 0.0, 0.0}, {0.62, 13.0, 0.0}, {0.30, 14.0, 0.0}, {0.16, 1.0, 0.0}}) { (void)w; auto [q, r] = dab(a, d, 1.5, 1.0, -0.1); p.push_back({q.x, q.y}); vis += r / 4; }
            if (vis > 0.6) { ctx.setFillStyle(dark); tracePts(ctx, p, true); ctx.fill(); }
        }
    }

    void drawGlasses(Canvas2D& ctx, const SolvedRig& rig, bool hi) const {
        if (!g_look.glasses) return;
        const bool sun = g_look.glasses == 2;
        const RGBA col = RGBA::fromHex(g_look.accent);
        const double a = ctx.globalAlpha();
        const int n = hi ? 40 : 28;
        double front = smooth(makeDecal(rig, 0.0, EYE_EL).eval(0, 0).f, 0.02, 0.2);
        for (double s : {1.0, -1.0}) {
            auto W = makeDecal(rig, s * EYE_AZ, EYE_EL - 0.02, 1.2);
            double vis = smooth(W.eval(0, 0).f, 0.08, 0.26);
            if (vis <= 0.0) continue;
            ctx.setGlobalAlpha(a * vis);
            std::vector<DecalPt> q;
            for (int i = 0; i < n; ++i) {
                double t = TAU * i / n, cs = std::cos(t), sn = std::sin(t);
                double k = sun ? 1.0 / std::pow(std::pow(std::fabs(cs), 3.4) + std::pow(std::fabs(sn), 3.4), 1 / 3.4) : 1.0;
                q.push_back(W.eval(cs * 8.9 * k, sn * (sun ? 7.0 : 8.9) * k));
            }
            Pts p; for (const auto& d : q) if (d.ok) p.push_back({d.u, d.v});
            if (p.size() > 5) {
                ctx.setFillStyle(sun ? RGBA::fromFloatAlpha(20, 20, 26, 0.93) : RGBA::fromFloatAlpha(200, 225, 255, 0.16));
                tracePts(ctx, p, true); ctx.fill();
            }
            ctx.setStrokeStyle(col);
            strokeDecal(ctx, q, true, 1.7, 0.9);
            std::vector<DecalPt> arm; // branche vers l'oreille
            for (int i = 0; i <= 6; ++i) arm.push_back(makeDecal(rig, s * mix(EYE_AZ + 0.42, 1.45, i / 6.0), EYE_EL + 0.06, 1.2).eval(0, 0));
            strokeDecal(ctx, arm, false, 1.5, 0.8);
            if (sun) { // reflet
                ctx.setStrokeStyle(RGBA::fromFloatAlpha(255, 255, 255, 0.55));
                strokeDecal(ctx, {W.eval(-4.5, 1.0), W.eval(-1.5, 4.0)}, false, 1.3, 0.8);
            }
        }
        if (front > 0.0) {
            ctx.setGlobalAlpha(a * front);
            ctx.setStrokeStyle(col);
            std::vector<DecalPt> br;
            for (int i = 0; i <= 4; ++i) br.push_back(makeDecal(rig, mix(-0.11, 0.11, i / 4.0), EYE_EL + 0.05, 1.2).eval(0, 0));
            strokeDecal(ctx, br, false, 1.7, 0.9);
        }
        ctx.setGlobalAlpha(a);
    }

    template <typename PathFn>
    static void drawSticker(Canvas2D& ctx, PathFn&& pathFn, bool hasFill, RGBA fillCol, bool hasStroke, RGBA strokeCol, double strokeW) {
        ctx.setStrokeStyle(COL_STICKER);
        ctx.setLineWidth((hasStroke ? strokeW : 0.0) + 2.6);
        pathFn();
        ctx.stroke();
        if (hasFill) {
            ctx.setFillStyle(fillCol);
            pathFn();
            ctx.fill();
        }
        if (hasStroke) {
            ctx.setStrokeStyle(strokeCol);
            ctx.setLineWidth(strokeW);
            pathFn();
            ctx.stroke();
        }
    }

    static double hashNoise(double o) {
        double Q = std::sin(o * 127.1 + 3.7) * 43758.5453;
        return (Q - std::floor(Q)) * 2.0 - 1.0;
    }

    template <typename WidthFn>
    static void drawInkLine(Canvas2D& ctx, const std::vector<std::pair<double, double>>& Q, WidthFn&& widthFn) {
        size_t F = Q.size();
        if (F < 2) return;
        std::vector<std::pair<double, double>> J, G;
        J.reserve(F); G.reserve(F);
        for (size_t A = 0; A < F; ++A) {
            const auto& e = Q[A > 0 ? A - 1 : 0];
            const auto& a = Q[A + 1 < F ? A + 1 : F - 1];
            double c = std::hypot(a.first - e.first, a.second - e.second);
            if (c < 1e-9) c = 1.0;
            double h = widthFn(static_cast<double>(A) / (F - 1)) * 0.5;
            double p = -(a.second - e.second) / c * h;
            double T = (a.first - e.first) / c * h;
            J.push_back({Q[A].first + p, Q[A].second + T});
            G.push_back({Q[A].first - p, Q[A].second - T});
        }
        ctx.beginPath();
        for (size_t A = 0; A < F; ++A) {
            if (A == 0) ctx.moveTo(J[A].first, J[A].second);
            else ctx.lineTo(J[A].first, J[A].second);
        }
        for (size_t A = F; A > 0; --A) {
            ctx.lineTo(G[A - 1].first, G[A - 1].second);
        }
        ctx.closePath();
        ctx.fill();
        ctx.beginPath(); ctx.arc(Q.front().first, Q.front().second, widthFn(0.0) * 0.5, 0.0, TAU); ctx.fill();
        ctx.beginPath(); ctx.arc(Q.back().first, Q.back().second, widthFn(1.0) * 0.5, 0.0, TAU); ctx.fill();
    }

    static void drawMeowBubble(Canvas2D& ctx, const SolvedRig& rig, const CatPose::Fx& fx, bool hasView, const double* view, double baseAlpha) {
        double G = clamp(fx.loud, 0.0, 1.0);
        double X = clamp(fx.meow, 0.0, 1.0);
        const char* word = (G > 0.5) ? "MEOW!" : "MEOW";
        int wordLen = (G > 0.5) ? 5 : 4;
        double e = 3.1;
        double a = fx.boil * 31.0;
        double c = mix(0.72, 1.0, G) * mix(0.35, 1.0, X);

        struct Letter {
            char ch;
            double w;
            std::vector<std::vector<std::pair<double, double>>> strokes;
        };
        static const Letter letters[5] = {
            {'M', 10.6, {{{0.2, 10.3}, {0.9, 0.1}, {4.7, 6.6}, {8.5, -0.3}, {9.5, 10.0}}}},
            {'E', 6.6,  {{{6.3, 0.2}, {0.5, 0.0}, {0.0, 9.8}, {6.6, 10.1}}, {{-0.3, 5.1}, {5.3, 4.6}}}},
            {'O', 9.4,  {{{5.4, -0.2}, {1.5, 0.9}, {-0.1, 5.2}, {1.8, 9.4}, {5.2, 10.1}, {8.8, 8.0}, {9.3, 4.0}, {7.3, 0.6}, {4.0, 0.1}}}},
            {'W', 12.0, {{{0.0, -0.2}, {2.8, 10.1}, {6.0, 2.6}, {8.9, 9.8}, {12.1, -0.6}}}},
            {'!', 1.2,  {{{0.9, -0.9}, {0.4, 6.3}}, {{0.1, 9.7}, {0.4, 10.0}}}}
        };
        static constexpr double tilts[5][2] = {{-7.0, 0.7}, {4.0, -0.8}, {-3.0, 0.5}, {6.0, -0.3}, {9.0, -0.9}};

        double h = -e;
        for (int i = 0; i < wordLen; ++i) h += letters[i].w + e;
        double p = (h * 0.5 + 10.5) * c;
        double T = 13.6 * c;
        Proj2 R = project(rig.head);
        double iA = clamp(rig.hz.x / HEAD_SCALE * 1.5, -1.0, 1.0);
        double W = R.x + iA * 24.0;
        double b = R.y - 53.5 - 4.0 * G;
        if (hasView && view) {
            W = clamp(W, view[0] + p + 5.0, view[2] - p - 5.0);
            b = clamp(b, view[1] + T + 4.5, view[3]);
        }

        auto blobPt = [&](double D, double u, double k, double f, double v, double BA, double uA) -> std::pair<double, double> {
            double AA = std::cos(v), N = std::sin(v);
            double O = 1.0 + uA * (std::sin(2 * v + BA) * 0.5 + std::sin(3 * v + BA * 1.7) * 0.35 + std::sin(5 * v + BA * 2.3) * 0.18);
            double H = (k > 9.0 * c) ? 0.86 : 1.0;
            double sx = (AA >= 0 ? 1.0 : -1.0) * std::pow(std::fabs(AA), H);
            double sy = (N >= 0 ? 1.0 : -1.0) * std::pow(std::fabs(N), H);
            return {D + sx * k * O, u + sy * f * O};
        };
        auto drawBubbleShape = [&](double D, double u, double k, double f, double v, double BA, double uA, double AA) {
            int O = (k > 9.0 * c) ? 64 : 24;
            double H = -2.2;
            ctx.setFillStyle(RGBA::fromHex(0xFFFFFF));
            ctx.beginPath();
            for (int MA = 0; MA < O; ++MA) {
                auto pt = blobPt(D, u, k, f, H + static_cast<double>(MA) / O * TAU, v, BA);
                if (MA == 0) ctx.moveTo(pt.first, pt.second);
                else ctx.lineTo(pt.first, pt.second);
            }
            ctx.closePath();
            ctx.fill();
            std::vector<std::pair<double, double>> ring;
            ring.reserve(O + 1);
            for (int MA = 0; MA <= O; ++MA) {
                double x = static_cast<double>(MA) / O;
                double gA = H + x * (TAU + uA);
                auto TA = blobPt(D, u, k, f, gA, v, BA);
                double NA = 1.0 + BA * 1.5 * (smooth(x, 0.8, 1.0) - smooth(1.0 - x, 0.86, 1.0) * 0.5);
                ring.push_back({D + (TA.first - D) * NA, u + (TA.second - u) * NA});
            }
            if (k < 9.0 * c) {
                ctx.setStrokeStyle(RGBA::fromHex(0xFFFFFF));
                ctx.setLineWidth(AA + 3.0 * c);
                ctx.stroke();
            }
            ctx.setFillStyle(COL_INK);
            drawInkLine(ctx, ring, [&](double MA) {
                return AA * (0.8 + 0.3 * std::sin(MA * 9.0 + v) * std::sin(MA * 4.0 + 1.0)) *
                       (0.45 + 0.55 * smooth(std::min(MA, 1.0 - MA), 0.0, 0.09));
            });
        };

        ctx.setGlobalAlpha(baseAlpha * smooth(X, 0.05, 0.4));
        double I = R.x + iA * 5.0;
        double E = W + clamp((I - W) * 0.55, -p * 0.62, p * 0.62);
        double S = T * std::sqrt(std::max(0.0, 1.0 - std::pow((E - W) / p, 2.0))) + 1.2 * c;
        double U = clamp(I - E, -8.0, 8.0) * c;
        drawBubbleShape(E + U * 0.35, b + S + 4.6 * c, 3.9 * c, 3.0 * c, 1.3 + a, 0.1, 0.4, 1.7 * c);
        drawBubbleShape(E + U, b + S + 11.2 * c, 2.2 * c, 1.8 * c, 4.1 + a, 0.1, 0.4, 1.4 * c);
        drawBubbleShape(W, b, p, T, 0.6 + a * 0.4, 0.045, 0.3, 3.0 * c);

        ctx.setStrokeStyle(COL_INK);
        double m = W - h * 0.5 * c;
        for (int u = 0; u < wordLen; ++u) {
            const auto& L = letters[u];
            double BA = (tilts[u][0] + 1.6 * hashNoise(u + a)) * DEG;
            double uA = std::cos(BA), AA = std::sin(BA);
            for (size_t O = 0; O < L.strokes.size(); ++O) {
                const auto& N = L.strokes[O];
                std::vector<std::pair<double, double>> H;
                H.reserve(N.size());
                for (size_t x = 0; x < N.size(); ++x) {
                    double gA = u * 40.0 + static_cast<double>(O) * 9.0 + static_cast<double>(x) + a;
                    double TA = (N[x].first - L.w * 0.5 + hashNoise(gA) * 0.32) * c;
                    double NA = (N[x].second - 5.0 + hashNoise(gA + 0.5) * 0.32) * c;
                    H.push_back({m + L.w * 0.5 * c + TA * uA - NA * AA, b + tilts[u][1] * c + TA * AA + NA * uA});
                }
                ctx.setLineWidth((2.45 + 0.35 * hashNoise(u * 3.0 + static_cast<double>(O))) * c);
                ctx.beginPath();
                ctx.moveTo(H[0].first, H[0].second);
                for (size_t aA = 1; aA < H.size(); ++aA) {
                    const auto& MA = H[aA - 1];
                    const auto& x = H[aA];
                    if (L.ch == 'O') {
                        if (aA + 1 < H.size()) {
                            ctx.quadraticCurveTo(x.first, x.second, 0.5 * (x.first + H[aA + 1].first), 0.5 * (x.second + H[aA + 1].second));
                        } else {
                            ctx.lineTo(x.first, x.second);
                        }
                    } else {
                        double gA = 0.045 * hashNoise(u * 7.0 + static_cast<double>(O) * 3.0 + static_cast<double>(aA));
                        ctx.quadraticCurveTo(0.5 * (MA.first + x.first) - (x.second - MA.second) * gA,
                                             0.5 * (MA.second + x.second) + (x.first - MA.first) * gA,
                                             x.first, x.second);
                    }
                }
                ctx.stroke();
            }
            m += (L.w + e) * c;
        }
        (void)word;
    }

    // layer: -1 = back, +1 = front
    void drawFx(Canvas2D& ctx, const CatPose& Q, const SolvedRig& A, int layer, bool hasView, const double* view) const {
        const auto& G = Q.fx;
        if (!(G.zzz > 0.01 || G.hearts > 0.01 || G.stars > 0.01 || G.impactL > 0.01 ||
              G.impactR > 0.01 || G.purr > 0.01 || G.meow > 0.01)) return;
        double e = G.phase - std::floor(G.phase);
        bool drawFront = (layer != -1);
        bool drawBack = (layer != 1);

        ctx.save();
        Proj2 h = project(A.head);
        double p = ctx.globalAlpha();

        // Orbiting dizzy stars
        if (G.stars > 0.01) {
            double qA = 24.0 * (0.7 + 0.3 * G.stars);
            double i = A.head.y + 40.0;
            std::array<Vec3, 5> stars;
            for (int E = 0; E < 5; ++E) {
                double S = (static_cast<double>(E) / 5.0 + e) * TAU;
                stars[E] = {A.head.x + std::cos(S) * qA, i + 1.5 * std::sin(S * 2.0), A.head.z + std::sin(S) * qA};
            }
            std::sort(stars.begin(), stars.end(), [](const Vec3& a, const Vec3& b) { return a.z < b.z; });
            for (const auto& E : stars) {
                if (E.z < A.head.z ? !drawBack : !drawFront) continue;
                Proj2 U = project(E);
                double m = 4.1 * (0.85 + 0.15 * (E.z - A.head.z) / qA) * mix(0.4, 1.0, G.stars);
                ctx.setGlobalAlpha(p * clamp(G.stars * 1.5, 0.0, 1.0));
                drawSticker(ctx, [&]() {
                    ctx.beginPath();
                    for (int D = 0; D < 10; ++D) {
                        double u = -PI * 0.5 + D * PI / 5.0;
                        double k = (D & 1) ? m * 0.52 : m;
                        if (D == 0) ctx.moveTo(U.x + std::cos(u) * k, U.y + std::sin(u) * k);
                        else ctx.lineTo(U.x + std::cos(u) * k, U.y + std::sin(u) * k);
                    }
                    ctx.closePath();
                }, true, COL_AMBER, false, {}, 0.0);
            }
        }

        // Sleep Zzz
        if (drawFront && G.zzz > 0.01) {
            for (int b = 0; b < 3; ++b) {
                double qA = std::fmod(e + static_cast<double>(b) / 3.0, 1.0);
                double i = smooth(qA, 0.0, 0.18) * (1.0 - smooth(qA, 0.72, 1.0)) * G.zzz;
                if (i < 0.02) continue;
                double I = mix(2.4, 5.4, qA);
                double E = h.x + 17.0 + qA * 17.0 + std::sin(qA * 7.0) * 2.2;
                double S = h.y - 20.0 - qA * 30.0;
                double U = -0.14 + 0.1 * std::sin(qA * 6.0);
                ctx.setGlobalAlpha(p * i);
                ctx.save();
                ctx.translate(E, S);
                ctx.rotate(U);
                drawSticker(ctx, [&]() {
                    ctx.beginPath();
                    ctx.moveTo(-I * 0.8, -I);
                    ctx.lineTo(I * 0.8, -I);
                    ctx.lineTo(-I * 0.8, I);
                    ctx.lineTo(I * 0.8, I);
                }, false, {}, true, RGBA::fromHex(0x3A3A3A), mix(1.5, 2.2, qA));
                ctx.restore();
            }
        }

        // Petting hearts
        if (drawFront && G.hearts > 0.01) {
            for (int b = 0; b < 3; ++b) {
                double qA = std::fmod(e + static_cast<double>(b) / 3.0, 1.0);
                double i = smooth(qA, 0.0, 0.15) * (1.0 - smooth(qA, 0.7, 1.0)) * G.hearts;
                if (i < 0.02) continue;
                double I = (b == 1) ? -1.0 : 1.0;
                double E = mix(2.6, 4.8, smooth(qA, 0.0, 0.5));
                double S = h.x + I * (22.0 + 9.0 * qA + 2.5 * std::sin(qA * 9.0 + b));
                double U = h.y - 14.0 - qA * 32.0;
                ctx.setGlobalAlpha(p * i);
                ctx.save();
                ctx.translate(S, U);
                ctx.rotate(0.16 * std::sin(qA * 8.0 + b));
                ctx.scale(E, E);
                auto heartPath = [&]() {
                    ctx.beginPath();
                    ctx.moveTo(0, 1);
                    ctx.bezierCurveTo(-1.5, -0.05, -1.15, -1.15, -0.5, -1.05);
                    ctx.bezierCurveTo(-0.2, -1.0, 0.0, -0.75, 0.0, -0.5);
                    ctx.bezierCurveTo(0.0, -0.75, 0.2, -1.0, 0.5, -1.05);
                    ctx.bezierCurveTo(1.15, -1.15, 1.5, -0.05, 0.0, 1.0);
                    ctx.closePath();
                };
                ctx.setStrokeStyle(COL_STICKER);
                ctx.setLineWidth(2.6 / E);
                heartPath(); ctx.stroke();
                ctx.setFillStyle(COL_AMBER);
                heartPath(); ctx.fill();
                ctx.restore();
            }
        }

        // MEOW! bubble
        if (drawFront && G.meow > 0.01) {
            drawMeowBubble(ctx, A, G, hasView, view, p);
        }

        // Purr ripples
        if (drawBack && G.purr > 0.01) {
            Proj2 b = project(lerpV(A.chest, A.head, 0.15));
            double qA = A.pelvis.x, i = A.chest.x;
            double I = std::min({qA - 17.0, i - 18.0, h.x - 24.0});
            double E = std::max({qA + 17.0, i + 18.0, h.x + 24.0});
            for (double S : {-1.0, 1.0}) {
                for (int U = 0; U < 3; ++U) {
                    double m = std::fmod(e * 2.0 + static_cast<double>(U) / 3.0, 1.0);
                    double D = 29.0 + m * 11.0;
                    double u = smooth(m, 0.0, 0.25) * (1.0 - smooth(m, 0.55, 1.0)) * G.purr;
                    if (u < 0.02) continue;
                    ctx.setGlobalAlpha(p * u);
                    ctx.setStrokeStyle(COL_GREY);
                    ctx.setLineWidth(1.5);
                    double k = 0.3;
                    ctx.beginPath();
                    ctx.arc(S > 0 ? E - 24.0 : I + 24.0, b.y, D, S > 0 ? -k : PI - k, S > 0 ? k : PI + k);
                    ctx.stroke();
                }
            }
        }

        // Paw impact lines
        Vec3 T = A.F.dir({0, 0, 1});
        double R = G.impactL, iA = G.impactR;
        bool W = (R > 0.01 && iA > 0.01);
        if ((T.z > 0.1) ? drawFront : drawBack) {
            std::pair<double, Vec3> impacts[2];
            int impCount = 0;
            if (W) {
                impacts[0] = {std::max(R, iA), lerpV(A.legs[0].foot, A.legs[1].foot, 0.5)};
                impCount = 1;
            } else {
                impacts[0] = {R, A.legs[0].foot};
                impacts[1] = {iA, A.legs[1].foot};
                impCount = 2;
            }
            for (int ii = 0; ii < impCount; ++ii) {
                double b = impacts[ii].first;
                if (b < 0.01) continue;
                Vec3 i = impacts[ii].second;
                double I = Q.root.y;
                double E = (W ? 17.0 : 11.0) + (1.0 - b) * 7.0;
                double S = (3.0 + 5.0 * b) * (W ? 1.15 : 1.0);
                double U = std::atan2(T.x, T.z);
                ctx.setGlobalAlpha(p * clamp(b * 1.8, 0.0, 1.0));
                for (int m = 0; m < 2; ++m) {
                    ctx.beginPath();
                    for (int D = -2; D <= 2; ++D) {
                        double u = U + D * 0.62;
                        double k = (D & 1) ? 0.6 : 1.0;
                        double f = std::sin(u), v = std::cos(u);
                        ctx.moveTo(i.x + f * E, (i.z + v * E) * SE - I * CE);
                        ctx.lineTo(i.x + f * (E + S * k), (i.z + v * (E + S * k)) * SE - I * CE);
                    }
                    ctx.setStrokeStyle(m ? RGBA::fromHex(0x2B2B2B) : COL_STICKER);
                    ctx.setLineWidth(m ? 2.0 : 4.4);
                    ctx.stroke();
                }
            }
        }
        ctx.restore();
    }

    // Tiny flat-sticker paper note held in mouth on Ctrl+C and tossed forward on Ctrl+V (zero allocations!)
    void drawClipNote(Canvas2D& ctx, const SolvedRig& rig, const CatPose& Q, double alpha, double toss) const {
        double a = clamp(alpha, 0.0, 1.0);
        double t = clamp(toss, 0.0, 1.0);
        // Anchor just below the cat's muzzle/chin in 3D skull space so the big eyes stay 100% unobstructed
        Vec3 mouthLocal{0.0, -12.5, SKULL[2] * 1.15};
        Vec3 mouthW = rig.hp(mouthLocal.x, mouthLocal.y, mouthLocal.z);
        Vec3 fwd = nrm({rig.hz.x, 0.0, rig.hz.z}, {0.0, 0.0, 1.0});
        double flyDist = 30.0 * (1.0 - (1.0 - t) * (1.0 - t));
        double arcY = 12.0 * std::sin(PI * t);
        Vec3 noteW{mouthW.x + fwd.x * flyDist, mouthW.y + arcY, mouthW.z + fwd.z * flyDist};
        Proj2 p = project(noteW);

        // Hide cleanly if cat faces away from camera while still holding note in mouth
        double facing = project(rig.hz).depth / HEAD_SCALE;
        double vis = (t > 0.02) ? 1.0 : smooth(facing, -0.12, 0.25);
        double totalAlpha = a * vis;
        if (totalAlpha <= 0.02) return;

        double sway = std::sin(Q.tail.phase * 0.6 + t * 5.0) * 6.0 * DEG;
        double tilt = (0.16 * (fwd.x >= 0.0 ? 1.0 : -1.0)) + sway + t * 0.45 * (fwd.x >= 0.0 ? 1.0 : -1.0);
        double sc = mix(1.0, 0.72, t);
        constexpr double hw = 5.6, hh = 6.8, fold = 3.0;

        ctx.save();
        ctx.setGlobalAlpha(ctx.globalAlpha() * totalAlpha);
        ctx.translate(p.x, p.y);
        ctx.rotate(tilt);
        ctx.scale(sc, sc);

        auto tracePage = [&](double pad) {
            double w = hw + pad, h = hh + pad, f = fold;
            ctx.beginPath();
            ctx.moveTo(-w, -h);
            ctx.lineTo(w - f, -h);
            ctx.lineTo(w, -h + f);
            ctx.lineTo(w, h);
            ctx.lineTo(-w, h);
            ctx.closePath();
        };

        // Soft drop shadow
        ctx.save();
        ctx.translate(0.9, 1.3);
        ctx.setFillStyle(RGBA{0, 0, 0, 42});
        tracePage(1.8);
        ctx.fill();
        ctx.restore();

        // Warm off-white sticker outline (#F6F6F3 — matches cat & wand!)
        ctx.setFillStyle(COL_STICKER);
        tracePage(1.7);
        ctx.fill();

        // Crisp paper sheet body + subtle dark-warm edge so it pops against white fur
        ctx.setFillStyle(RGBA::fromHex(0xFFFDF7));
        ctx.setStrokeStyle(RGBA::fromHex(0xB8ADA0));
        ctx.setLineWidth(0.9);
        tracePage(0.0);
        ctx.fill();
        ctx.stroke();

        // Folded top-right corner triangle
        ctx.setFillStyle(RGBA::fromHex(0xE2D9CC));
        ctx.beginPath();
        ctx.moveTo(hw - fold, -hh);
        ctx.lineTo(hw - fold, -hh + fold);
        ctx.lineTo(hw, -hh + fold);
        ctx.closePath();
        ctx.fill();

        // Tiny stylized text lines on the mini paper note
        ctx.setStrokeStyle(RGBA::fromHex(0x8D8275));
        ctx.setLineWidth(1.0);
        ctx.beginPath();
        ctx.moveTo(-3.4, -1.6); ctx.lineTo(1.8, -1.6);
        ctx.moveTo(-3.4,  1.1); ctx.lineTo(3.2,  1.1);
        ctx.moveTo(-3.4,  3.7); ctx.lineTo(2.2,  3.7);
        ctx.stroke();

        ctx.restore();
    }

    // Ellipsoid AoS/SoA scratch buffers (fixed size, zero heap allocations per frame)
    int ellCount_ = 0;
    std::vector<PartRange> parts_;
    double ex_[MAX_ELL]{}, ey_[MAX_ELL]{}, ez_[MAX_ELL]{}, py3_[MAX_ELL]{};
    double cXX_[MAX_ELL]{}, cXY_[MAX_ELL]{}, cYY_[MAX_ELL]{};
    double invXX_[MAX_ELL]{}, invXY_[MAX_ELL]{}, invYY_[MAX_ELL]{};
    double dzX_[MAX_ELL]{}, dzY_[MAX_ELL]{}, dzVar_[MAX_ELL]{};
    double rSqSum_[MAX_ELL]{}, rAvg_[MAX_ELL]{};
    double shX_[MAX_ELL]{}, shZ_[MAX_ELL]{}, shXX_[MAX_ELL]{}, shXZ_[MAX_ELL]{}, shZZ_[MAX_ELL]{}, shMinR_[MAX_ELL]{};
    uint8_t part_[MAX_ELL]{};

    double cosTbl_[L_ANG]{}, sinTbl_[L_ANG]{};
    float cosTblF_[L_ANG]{}, sinTblF_[L_ANG]{};
    double supX_[MAX_ELL * L_ANG]{}, supY_[MAX_ELL * L_ANG]{}, supD_[MAX_ELL * L_ANG]{}, shCap_[MAX_ELL * L_ANG]{};

    // SDF grid & reusable contour/rim buffers (reused across frames, zero per-frame allocs)
    int FA_ = 0, pA_ = 0, sdfCap_ = 0;
    double mq_ = 0, qV_ = 0, uq_ = 1.0;
    std::vector<float> partSDF_[9], xA_, eA_, yA_;
    std::vector<int32_t> msNext_;
    std::vector<std::vector<double>> msContours_;
    size_t msContourCount_ = 0;
    std::vector<double> msSmoothTmp_;
    std::vector<float> rimT_, rimR_, rimI_, rimTmp_;
};

} // namespace cat
