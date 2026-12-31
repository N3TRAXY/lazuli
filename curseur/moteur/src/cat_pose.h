#pragma once

#include "canvas2d.h"
#include <array>
#include <cmath>

namespace cat {

// Flat, zero-allocation port of CatPose from SpaceX-Vision/CatCursor.
struct CatPose {
    struct Root {
        double x = 0, y = 0, z = 0, yaw = 0, pitch = 0, roll = 0, pivotY = 0, squash = 1;
    } root;
    struct Pelvis {
        double x = 0, y = 25, z = -15, roll = 0;
    } pelvis;
    struct Chest {
        double x = 0, y = 27, z = 13, roll = 0;
    } chest;
    struct Head {
        double x = 0, y = 50, z = 22, yaw = 0, pitch = 0, roll = 0;
    } head;
    struct Ear {
        double pitch = 0, splay = 0;
    } earL, earR;
    struct Leg {
        double x = 10, y = 0, z = 17, curl = 0;
    } legFL{10, 0, 17, 0}, legFR{-10, 0, 17, 0}, legBL{10, 0, -17, 0}, legBR{-10, 0, -17, 0};
    struct Tail {
        double lift = 35.0 * DEG, side = 0, curlUp = 40.0 * DEG, curlSide = 0, wave = 0, phase = 0, ground = 1;
    } tail;
    struct Eyes {
        double open = 1, lookX = 0, lookY = 0, happy = 0, dizzy = 0, phase = 0;
    } eyes;
    struct Mouth {
        double open = 0;
    } mouth;
    struct Spinner {
        double alpha = 0, phase = 0;
    } spinner;
    struct Shadow {
        double alpha = 1, scale = 1;
    } shadow;
    struct Fx {
        double zzz = 0, hearts = 0, stars = 0, impactL = 0, impactR = 0, purr = 0, meow = 0, loud = 1, boil = 0, phase = 0;
    } fx;
    double spineBend = 0.0; // extra mid-spine curve along dorsal normal (<0 = concave sway-back stretch, >0 = hunched arch)

    static CatPose rest() { return CatPose{}; }

    static inline double wrap(double a) {
        return std::atan2(std::sin(a), std::cos(a));
    }

    // Total number of scalar channels in CatPose (71 doubles)
    static constexpr int TOTAL_FIELDS = 71;
    // Channels included in CatController's quintic pose blender (all except eyes.phase, fx.phase, spinner.phase, spinner.alpha)
    static constexpr int BLEND_FIELDS = 67;

    // Access leg by index: 0=FL, 1=FR, 2=BL, 3=BR
    Leg& leg(int idx) {
        switch (idx) {
            case 0: return legFL;
            case 1: return legFR;
            case 2: return legBL;
            default: return legBR;
        }
    }
    const Leg& leg(int idx) const {
        switch (idx) {
            case 0: return legFL;
            case 1: return legFR;
            case 2: return legBL;
            default: return legBR;
        }
    }

    // Pack/unpack all 68 fields for spline interpolation (CatClips::seq)
    void packAll(double out[TOTAL_FIELDS]) const {
        int i = 0;
        out[i++] = root.x; out[i++] = root.y; out[i++] = root.z; out[i++] = root.yaw;
        out[i++] = root.pitch; out[i++] = root.roll; out[i++] = root.pivotY; out[i++] = root.squash;
        out[i++] = pelvis.x; out[i++] = pelvis.y; out[i++] = pelvis.z; out[i++] = pelvis.roll;
        out[i++] = chest.x; out[i++] = chest.y; out[i++] = chest.z; out[i++] = chest.roll;
        out[i++] = head.x; out[i++] = head.y; out[i++] = head.z; out[i++] = head.yaw; out[i++] = head.pitch; out[i++] = head.roll;
        out[i++] = earL.pitch; out[i++] = earL.splay;
        out[i++] = earR.pitch; out[i++] = earR.splay;
        out[i++] = legFL.x; out[i++] = legFL.y; out[i++] = legFL.z; out[i++] = legFL.curl;
        out[i++] = legFR.x; out[i++] = legFR.y; out[i++] = legFR.z; out[i++] = legFR.curl;
        out[i++] = legBL.x; out[i++] = legBL.y; out[i++] = legBL.z; out[i++] = legBL.curl;
        out[i++] = legBR.x; out[i++] = legBR.y; out[i++] = legBR.z; out[i++] = legBR.curl;
        out[i++] = tail.lift; out[i++] = tail.side; out[i++] = tail.curlUp; out[i++] = tail.curlSide;
        out[i++] = tail.wave; out[i++] = tail.phase; out[i++] = tail.ground;
        out[i++] = eyes.open; out[i++] = eyes.lookX; out[i++] = eyes.lookY; out[i++] = eyes.happy; out[i++] = eyes.dizzy; out[i++] = eyes.phase;
        out[i++] = mouth.open;
        out[i++] = spinner.alpha; out[i++] = spinner.phase;
        out[i++] = shadow.alpha; out[i++] = shadow.scale;
        out[i++] = fx.zzz; out[i++] = fx.hearts; out[i++] = fx.stars; out[i++] = fx.impactL; out[i++] = fx.impactR;
        out[i++] = fx.purr; out[i++] = fx.meow; out[i++] = fx.loud; out[i++] = fx.boil; out[i++] = fx.phase;
        out[i++] = spineBend;
    }

    void unpackAll(const double in[TOTAL_FIELDS]) {
        int i = 0;
        root.x = in[i++]; root.y = in[i++]; root.z = in[i++]; root.yaw = in[i++];
        root.pitch = in[i++]; root.roll = in[i++]; root.pivotY = in[i++]; root.squash = in[i++];
        pelvis.x = in[i++]; pelvis.y = in[i++]; pelvis.z = in[i++]; pelvis.roll = in[i++];
        chest.x = in[i++]; chest.y = in[i++]; chest.z = in[i++]; chest.roll = in[i++];
        head.x = in[i++]; head.y = in[i++]; head.z = in[i++]; head.yaw = in[i++]; head.pitch = in[i++]; head.roll = in[i++];
        earL.pitch = in[i++]; earL.splay = in[i++];
        earR.pitch = in[i++]; earR.splay = in[i++];
        legFL.x = in[i++]; legFL.y = in[i++]; legFL.z = in[i++]; legFL.curl = in[i++];
        legFR.x = in[i++]; legFR.y = in[i++]; legFR.z = in[i++]; legFR.curl = in[i++];
        legBL.x = in[i++]; legBL.y = in[i++]; legBL.z = in[i++]; legBL.curl = in[i++];
        legBR.x = in[i++]; legBR.y = in[i++]; legBR.z = in[i++]; legBR.curl = in[i++];
        tail.lift = in[i++]; tail.side = in[i++]; tail.curlUp = in[i++]; tail.curlSide = in[i++];
        tail.wave = in[i++]; tail.phase = in[i++]; tail.ground = in[i++];
        eyes.open = in[i++]; eyes.lookX = in[i++]; eyes.lookY = in[i++]; eyes.happy = in[i++]; eyes.dizzy = in[i++]; eyes.phase = in[i++];
        mouth.open = in[i++];
        spinner.alpha = in[i++]; spinner.phase = in[i++];
        shadow.alpha = in[i++]; shadow.scale = in[i++];
        fx.zzz = in[i++]; fx.hearts = in[i++]; fx.stars = in[i++]; fx.impactL = in[i++]; fx.impactR = in[i++];
        fx.purr = in[i++]; fx.meow = in[i++]; fx.loud = in[i++]; fx.boil = in[i++]; fx.phase = in[i++];
        spineBend = in[i++];
    }

    static bool isAngleField(int allIdx) {
        // root.yaw(3), root.pitch(4), root.roll(5), head.yaw(19), tail.phase(47)
        return allIdx == 3 || allIdx == 4 || allIdx == 5 || allIdx == 19 || allIdx == 47;
    }

    static bool isExcludedFromBlend(int allIdx) {
        // eyes.phase(54), spinner.alpha(56), spinner.phase(57), fx.phase(69)
        return allIdx == 54 || allIdx == 56 || allIdx == 57 || allIdx == 69;
    }

    // Group ID for CatClips::seq lag lookup: 0=other, 1=head, 2=earL, 3=earR, 4=tail
    static int partGroup(int allIdx) {
        if (allIdx >= 16 && allIdx <= 21) return 1; // head
        if (allIdx >= 22 && allIdx <= 23) return 2; // earL
        if (allIdx >= 24 && allIdx <= 25) return 3; // earR
        if (allIdx >= 42 && allIdx <= 48) return 4; // tail
        return 0;
    }

    static CatPose lerp(const CatPose& a, const CatPose& b, double t) {
        double pa[TOTAL_FIELDS], pb[TOTAL_FIELDS], pr[TOTAL_FIELDS];
        a.packAll(pa);
        b.packAll(pb);
        for (int i = 0; i < TOTAL_FIELDS; ++i) {
            pr[i] = isAngleField(i) ? (pa[i] + wrap(pb[i] - pa[i]) * t) : (pa[i] + (pb[i] - pa[i]) * t);
        }
        CatPose out;
        out.unpackAll(pr);
        return out;
    }
};

} // namespace cat
