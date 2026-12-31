#pragma once

#include "cat_clips.h"
#include "cat_rig.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <optional>
#include <vector>

namespace cat {

enum class PawSide {
    Left = 0,
    Right = 1,
    Both = 2
};

// Follow speed encoding (100% backward-compatible with legacy 0/1/2 settings):
// - 50..300: continuous speed multiplier percentage (50 = 0.5x, 100 = 1.0x default, 200 = 2.0x, 300 = 3.0x)
// - kFollowSpeedClassic (2): classic v1.0.0 instant-leash follow mode
inline constexpr int kFollowSpeedMinPct  = 50;
inline constexpr int kFollowSpeedDefault = 100;
inline constexpr int kFollowSpeedMaxPct  = 300;
inline constexpr int kFollowSpeedClassic = 2;

inline int normalizeFollowSpeed(int raw) {
    if (raw == 0) return kFollowSpeedDefault; // legacy Standard
    if (raw == 1) return 200;                 // legacy Fast (2x)
    if (raw == kFollowSpeedClassic) return kFollowSpeedClassic;
    if (raw >= kFollowSpeedMinPct && raw <= kFollowSpeedMaxPct) {
        return std::clamp(raw, kFollowSpeedMinPct, kFollowSpeedMaxPct);
    }
    return kFollowSpeedDefault;
}

// Exact port of CatController + Shake detector from Resources/cat.js.
class CatController {
public:
    static constexpr double DV = CatRig::SE;
    static constexpr double FQ = 0.5441628894385094; // pow(sin(22 deg), 0.62)
    static constexpr double HA = -PI * 0.25;

    struct GripOut {
        bool valid = false;
        double x = 0, y = 0, g = 0;
        bool on = false;
    };

    struct FootprintOut {
        double x = 0.0;     // screen DIP X
        double y = 0.0;     // screen DIP Y
        double angle = 0.0; // 2D screen rotation radians (0 = toes pointing up -Y)
        double scale = 1.0; // cat scale
        bool front = true;
    };

    struct FrameOut {
        CatPose pose;
        double x = 0, y = 0, scale = 1.0;
        double hotX = 0, hotY = 0;
        GripOut grip;
        double away = 0;
        double clipNoteAlpha = 0.0;
        double clipNoteToss = 0.0;
        std::array<FootprintOut, 4> footprints{};
        int footprintCount = 0;
        const char* state = "idle";
    };

    CatController(double initX = 0, double initY = 0, double initScale = 1.0, bool reducedMotion = false)
        : GA_(initScale), kA_(reducedMotion) {
        initFacts();
        RA_.x = initX;
        RA_.y = initY;
        Sq_ = {initX, initY};
        q_ = HA;
        g_ = HA;
        t_.x = wq(RA_.x) - oA_ * std::sin(q_);
        t_.z = Bq(RA_.y) - oA_ * std::cos(q_);
        C_ = {wq(RA_.x), Bq(RA_.y)};
        packBlend(CatClips::instance().eval(ClipId::Idle, 0.0), Xq_.data());
        zq_ = Xq_;
    }

    void setBounds(double w, double h) {
        PA_ = w > 0 ? w : 1e30;
        Uq_ = h > 0 ? h : 1e30;
        double nx = clamp(RA_.x, 0.0, PA_);
        double ny = clamp(RA_.y, 0.0, Uq_);
        if (nx != RA_.x || ny != RA_.y) {
            RA_.x = nx; RA_.y = ny;
            RA_.hist.clear();
            shake_.reset();
            startDash();
        }
    }

    // Smoothly remap all internal coordinates when crossing between monitors (zero cross-screen teleport).
    void remapMonitor(double oldLeft, double oldTop, double oldDpi,
                      double newLeft, double newTop, double newDpi,
                      double newW, double newH) {
        if (!(oldDpi > 0.0) || !(newDpi > 0.0)) {
            setBounds(newW, newH);
            return;
        }
        auto mapDipX = [&](double ox) { return (ox * oldDpi + (oldLeft - newLeft)) / newDpi; };
        auto mapDipY = [&](double oy) { return (oy * oldDpi + (oldTop - newTop)) / newDpi; };
        auto mapWorldX = [&](double wx) { return wq(mapDipX(toScrX(wx))); };
        auto mapWorldZ = [&](double wz) { return Bq(mapDipY(toScrY(wz))); };

        PA_ = newW > 0 ? newW : 1e30;
        Uq_ = newH > 0 ? newH : 1e30;

        t_.x = mapWorldX(t_.x); t_.z = mapWorldZ(t_.z);
        C_.x = mapWorldX(C_.x); C_.z = mapWorldZ(C_.z);
        MV_  = mapWorldX(MV_);  M_   = mapWorldZ(M_);
        if (pA_.hasH) { pA_.hx = mapWorldX(pA_.hx); pA_.hz = mapWorldZ(pA_.hz); }
        if (mA_.active) { mA_.x = mapWorldX(mA_.x); mA_.z = mapWorldZ(mA_.z); }
        if (IA_.active) {
            IA_.px = mapDipX(IA_.px); IA_.py = mapDipY(IA_.py);
            IA_.x  = mapWorldX(IA_.x); IA_.z = mapWorldZ(IA_.z);
        }
        if (j_.active && j_.hasH) { j_.hx = mapWorldX(j_.hx); j_.hz = mapWorldZ(j_.hz); }
        for (int i = 0; i < 4; ++i) {
            if (!feet_[i].inited) continue;
            feet_[i].x = mapWorldX(feet_[i].x);
            feet_[i].z = mapWorldZ(feet_[i].z);
            if (feet_[i].stepping) {
                feet_[i].step.x = mapWorldX(feet_[i].step.x);
                feet_[i].step.z = mapWorldZ(feet_[i].step.z);
                if (feet_[i].step.hasTarget) {
                    feet_[i].step.tx = mapWorldX(feet_[i].step.tx);
                    feet_[i].step.tz = mapWorldZ(feet_[i].step.tz);
                }
            }
        }
        RA_.x = clamp(mapDipX(RA_.x), 0.0, PA_);
        RA_.y = clamp(mapDipY(RA_.y), 0.0, Uq_);
        Sq_.x = mapDipX(Sq_.x);
        Sq_.y = mapDipY(Sq_.y);
        for (auto& pt : RA_.hist) {
            pt.x = mapDipX(pt.x);
            pt.y = mapDipY(pt.y);
        }
        shake_.reset();
        hasLastOut_ = false;
        hasPrevPtr_ = false;
        headAimHold_ = 0.0;
        wallEdge_ = 0;
        wallHoldDur_ = 0.0;
        wallStretchedThisVisit_ = false;
    }

    void setScale(double s) {
        if (!(s > 0.0) || s == GA_) return;
        double ox = wq(RA_.x), oz = Bq(RA_.y);
        GA_ = s;
        double dx = wq(RA_.x) - ox, dz = Bq(RA_.y) - oz;
        t_.x += dx; t_.z += dz;
        C_.x += dx; C_.z += dz;
        MV_ += dx; M_ += dz;
        if (pA_.hasH) { pA_.hx += dx; pA_.hz += dz; }
        if (mA_.active) { mA_.x += dx; mA_.z += dz; }
        if (IA_.active) { IA_.x += dx; IA_.z += dz; }
        if (j_.active && j_.hasH) { j_.hx += dx; j_.hz += dz; }
        for (int i = 0; i < 4; ++i) {
            if (!feet_[i].inited) continue;
            feet_[i].x += dx; feet_[i].z += dz;
            if (feet_[i].stepping) {
                feet_[i].step.x += dx; feet_[i].step.z += dz;
                if (feet_[i].step.hasTarget) { feet_[i].step.tx += dx; feet_[i].step.tz += dz; }
            }
        }
    }

    void pointerMove(double x, double y, double nowMs) {
        if (!std::isfinite(x) || !std::isfinite(y)) return;
        x = clamp(x, 0.0, PA_);
        y = clamp(y, 0.0, Uq_);
        double dist = std::hypot(x - RA_.x, y - RA_.y);
        double dtMs = RA_.hasT ? (nowMs - RA_.t) : 1e9;
        if (dtMs < 0.0) nowMs = RA_.t;
        bool jumped = (dist > TUNE_JUMP_PX && (dtMs > 70.0 || !RA_.seen));
        RA_.x = x; RA_.y = y; RA_.t = nowMs; RA_.hasT = true; RA_.seen = true;
        if (jumped) {
            startDash();
            shake_.reset();
            RA_.hist.clear();
        }
        RA_.hist.push_back({x, y, nowMs});
        if (RA_.hist.size() > 400) RA_.hist.erase(RA_.hist.begin(), RA_.hist.begin() + 200);
        if (IA_.active && std::hypot(x - IA_.px, y - IA_.py) > 18.0) IA_.active = false;
        if (!jumped && !IA_.active && shake_.add(x, y, nowMs)) {
            checkShake(nowMs);
        }
    }

    void scroll(double dx, double dy, double nowMs) {
        double S = (std::fabs(dy) >= std::fabs(dx)) ? dy : dx;
        if (S == 0.0 || !std::isfinite(S)) return;
        bA_.d += clamp(S, -600.0, 600.0);
        bA_.dir = (S >= 0.0) ? 1.0 : -1.0;
        bA_.until = std::max(bA_.until, std::min(nowMs, lV_ + 100.0) + TUNE_ROLL_QUIET * 1000.0);
    }

    void setFollowSpeed(int speedVal) {
        int norm = normalizeFollowSpeed(speedVal);
        if (norm == followSpeed_) return;
        followSpeed_ = norm;
        chaseV_ = 720.0 * followMultiplier();
        if (w_.active) startDash();
    }

    void setFunAnimations(bool enabled) {
        funAnims_ = enabled;
        if (!enabled) {
            mq_ = false;
            edgePerch_ = false;
            perchW_ = 0.0;
            wallEdge_ = 0;
            wallHoldDur_ = 0.0;
            wallStretchedThisVisit_ = false;
            startleT_ = 0.0;
            headAimHold_ = 0.0;
            clipPopT_ = 0.0;
            clipDeliverT_ = 0.0;
            clipCarryUntil_ = -1e9;
            clipNoteAlpha_ = 0.0;
            clipTossT_ = 0.0;
            if (isFunClip(pA_.name)) {
                switchState(ClipId::Idle, 0.14);
                nA_ = ClipId::Idle; WA_ = 0.0;
            }
        }
    }

    // 1) System busy cursor -> seated Loading spinner animation
    void setSystemLoading(bool busy) {
        mq_ = funAnims_ ? busy : false;
    }

    // 7) Resting near the taskbar edge -> relaxed dangling-tail perch sway
    void setEdgePerch(bool onEdge) {
        edgePerch_ = funAnims_ ? onEdge : false;
    }

    // 9) Resting near an outer left (-1) or right (+1) physical screen edge -> upright wall stretch!
    void setWallEdge(int side) {
        int next = funAnims_ ? ((side < 0) ? -1 : (side > 0 ? 1 : 0)) : 0;
        if (next != wallEdge_) {
            wallEdge_ = next;
            wallHoldDur_ = 0.0;
            if (next == 0 || next != lastWallSide_) {
                wallStretchedThisVisit_ = false;
            }
        }
    }

    // 6a) Clipboard copy (WM_CLIPBOARDUPDATE or Ctrl+C/X): joyful hop & hold a tiny paper note in mouth!
    void onClipboardCopy(double nowMs) {
        if (!funAnims_ || kA_ || pA_.name == ClipId::SpinFall) return;
        if (nowMs < nextClipPopMs_) return;
        nextClipPopMs_ = nowMs + 600.0;
        clipPopT_ = 1.0;
        clipTossT_ = 0.0;
        clipNoteAlpha_ = 1.0;
        clipCarryUntil_ = nowMs + 8000.0;
        if (isRestClip(pA_.name) || isFunClip(pA_.name)) wakeUp(true);
    }

    // 6b) Clipboard paste (Ctrl+V): double-paw forward shove & toss the paper note out!
    void onClipboardPaste(double nowMs) {
        if (!funAnims_ || kA_ || pA_.name == ClipId::SpinFall || (mA_.active && mA_.on)) return;
        if (nowMs < nextClipPasteMs_) return;
        nextClipPasteMs_ = nowMs + 600.0;
        clipCarryUntil_ = -1e9;
        clipDeliverT_ = 1.0;
        clipTossT_ = 0.001; // starts 0 -> 1 forward toss animation
        clipNoteAlpha_ = 1.0;
        if (isRestClip(pA_.name) || isFunClip(pA_.name)) wakeUp(true);
        queuePaw(PawSide::Both);
    }

    void press(PawSide side, double x, double y, double nowMs) {
        pointerMove(x, y, nowMs);
        IA_.active = false;
        zA_.reset();
        XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
        if (pA_.name == ClipId::SpinFall || (mA_.active && mA_.on)) return;
        if (isFunClip(pA_.name)) {
            switchState(ClipId::Idle, 0.12);
            WA_ = 0.0; nA_ = ClipId::Idle;
        }
        // 2a) Rapid triple-click playfully makes the cat shout "MEOW!"
        if (funAnims_) {
            clickTimes_[clickIdx_] = nowMs;
            clickIdx_ = (clickIdx_ + 1) % 3;
            double oldest = clickTimes_[clickIdx_];
            if (oldest > 0.0 && (nowMs - oldest) < 650.0 && nowMs >= nextTripleMeowMs_) {
                nextTripleMeowMs_ = nowMs + 4000.0;
                clickTimes_[0] = clickTimes_[1] = clickTimes_[2] = 0.0;
                meow(0.95);
            }
        }
        if (hasQueuedDashPress_) {
            eA_.push_back(side);
            if (eA_.size() > 3) eA_.erase(eA_.begin());
            return;
        }
        if (w_.active) {
            wakeUp(true);
            hasQueuedDashPress_ = true;
            eA_.clear();
            eA_.push_back(side);
            return;
        }
        queuePaw(side);
    }

    void meow(double loud = 1.0) {
        if (pA_.name == ClipId::SpinFall) return;
        loud = clamp(loud, 0.0, 1.0);
        XA_ = 0.0; FA_ = 0.0; Sq_ = {RA_.x, RA_.y};
        if (pA_.name == ClipId::LieDown || pA_.name == ClipId::Sleep || pA_.name == ClipId::Wake) {
            switchState(ClipId::Idle, 0.16);
            WA_ = 0.0; nA_ = ClipId::Idle;
        }
        if (!tq_.active) {
            tq_ = {true, 0.0, 0.0, loud, loud};
            return;
        }
        tq_.to = loud;
        if (tq_.t > CatClips::MEOW_DOWN) {
            double S = CatClips::meowAt(tq_.t);
            double U = 0.05, m = CatClips::MEOW_UP;
            for (int d = 0; d < 12; ++d) {
                double u = 0.5 * (U + m);
                if (CatClips::meowAt(u) < S) U = u; else m = u;
            }
            tq_.t = U;
        } else if (tq_.t > CatClips::MEOW_UP) {
            tq_.t = CatClips::MEOW_UP;
        }
    }

    bool grab(double height, double dy, double untilMs = 1e30) {
        if (pA_.name == ClipId::SpinFall) return false;
        IA_.active = false; Z_.active = false; zA_.reset();
        hasQueuedDashPress_ = false; eA_.clear();
        j_.active = false; xA_.clear(); FA_ = 0.0;
        if (pA_.name != ClipId::Idle) {
            switchState(ClipId::Idle, 0.16);
            WA_ = 0.0; nA_ = ClipId::Idle;
        }
        bool had = mA_.active;
        mA_.active = true;
        mA_.on = true;
        if (!had) { mA_.g = 0.0; mA_.off = 0.0; mA_.t = 0.0; }
        mA_.h = height;
        mA_.dy = dy;
        mA_.until = untilMs;
        mA_.x = mA_.z = 0.0;
        return true;
    }

    // Playful window-resize helper animation: cat braces both paws onto the window border,
    // leans back/forward with effort, flattens ears slightly, and wags tail energetically!
    bool setResizeTug(bool active) {
        if (active) {
            bool ok = grab(4.0, 0.0);
            mA_.tug = ok;
            return ok;
        }
        mA_.tug = false;
        drop();
        return true;
    }

    void drop() {
        if (mA_.active) {
            mA_.on = false;
            mA_.tug = false;
        }
    }

    // Trigger clip for self-test / demo
    void trigger(ClipId id) {
        if (mA_.active && mA_.until < 1e29) drop();
        IA_.active = false; w_.active = false; Z_.active = false; zA_.reset();
        auto resetIdle = [&]() { XA_ = 0; Sq_ = {RA_.x, RA_.y}; FA_ = 24.0; };
        if (id == ClipId::PawLeft || id == ClipId::PawRight || id == ClipId::PawBoth) {
            if (pA_.name != ClipId::SpinFall) {
                queuePaw(id == ClipId::PawLeft ? PawSide::Left : (id == ClipId::PawRight ? PawSide::Right : PawSide::Both));
                XA_ = 0;
            }
            return;
        }
        j_.active = false; xA_.clear(); hasQueuedDashPress_ = false; eA_.clear();
        if (id == ClipId::SpinFall || id == ClipId::Purr360) {
            pendingTrick_ = id; hA_ = false; resetIdle(); return;
        }
        if (id == ClipId::Meow) { meow(1.0); return; }
        if (id == ClipId::Stretch) { resetIdle(); grab(0.0, 0.0, lV_ + 2400.0); return; }
        if (id == ClipId::Roll) {
            bA_.dir = 1.0; bA_.rate = 1800.0;
            bA_.demo = lV_ + 1600.0; bA_.until = bA_.demo;
            resetIdle(); return;
        }
        if (id == ClipId::Loading) { qV_ = lV_ + 4000.0; resetIdle(); return; }
        resetIdle();
        if (isRestClip(id)) {
            enterRest(id);
        } else if (id == ClipId::Idle) {
            switchState(ClipId::Idle, 0.16); WA_ = 0.0; nA_ = ClipId::Idle;
        } else {
            switchState(id, 0.32); pA_.full = true;
        }
    }

    // Adaptive target frame rate hint: 0=active full refresh, 1=gentle transition (60Hz), 2=calm sit/sleep/idle (30Hz)
    int motionTier() const {
        if (isFunClip(pA_.name) || startleT_ > 0.0 || clipPopT_ > 0.0 || clipDeliverT_ > 0.0 || clipTossT_ > 0.0) {
            return 0;
        }
        if (perchW_ > 0.05 && (pA_.name == ClipId::Sit || (pA_.name == ClipId::Idle && nA_ == ClipId::Idle))) {
            return 1;
        }
        if ((pA_.name == ClipId::Sleep || pA_.name == ClipId::Sit || (pA_.name == ClipId::Idle && nA_ == ClipId::Idle)) &&
            !j_.active && !mA_.active && !tq_.active && !w_.active && !Z_.active && !dq_.active &&
            std::fabs(V_) < 0.1 && rq_ < 2.0 && lV_ >= bA_.until) {
            return 2;
        }
        if ((pA_.name == ClipId::LieDown || pA_.name == ClipId::Sit || pA_.name == ClipId::Sleep) &&
            !j_.active && !mA_.active && !w_.active && std::fabs(V_) < 0.5 && rq_ < 5.0) {
            return 1;
        }
        return 0;
    }

    const FrameOut& update(double dt, double nowMs) {
        const auto& clips = CatClips::instance();
        dt = clamp(dt, 0.0, 0.05);
        lV_ = nowMs;
        if (dt < 1e-4) {
            if (hasLastOut_) return lastOut_;
            dt = 1e-4;
        }

        auto E = pointerVel();
        double S = std::hypot(E.first, E.second);
        double U = std::hypot(RA_.x - Sq_.x, RA_.y - Sq_.y);
        XA_ += dt;
        double m = std::max(FA_, (pA_.name == ClipId::Sleep || pA_.name == ClipId::LieDown) ? 5.0 : (isRestClip(pA_.name) ? 3.5 : 2.5));
        bool D = (U > m);

        if (shakeRes_.n > 0 && lV_ - d_ > 350.0) shakeRes_ = {};
        if (lV_ - d_ > 350.0 && lV_ > DA_ && !isTrick(pA_.name)) { hA_ = true; s_ = false; }
        if (mA_.active) { XA_ = 0.0; if (lV_ > mA_.until) drop(); }

        if (pendingTrick_.has_value()) {
            ClipId CA = *pendingTrick_;
            pendingTrick_.reset();
            if (!(CA == ClipId::Purr360 && pA_.name == ClipId::SpinFall)) {
                j_.active = false; xA_.clear(); hasQueuedDashPress_ = false; eA_.clear();
                Z_.active = false; IA_.active = false; w_.active = false;
                startleT_ = 0.0; headAimHold_ = 0.0;
                switchState(CA, 0.1);
                pA_.spinDir = pendingSpinDir_;
                pA_.hasH = true;
                pA_.hx = (eV_ > 0.0) ? MV_ : C_.x;
                pA_.hz = (eV_ > 0.0) ? M_ : C_.z;
                pA_.len = wq(shakeRes_.len > 0.0 ? shakeRes_.len : 40.0);
                if (CA == ClipId::Purr360) { hA_ = true; pA_.farTime = 0.0; }
                s_ = true;
            }
        }

        if (dt > 0.0) {
            double targetRate = (lV_ < bA_.demo) ? 1800.0 : (std::fabs(bA_.d) / dt);
            bA_.rate += (targetRate - bA_.rate) * (1.0 - std::exp(-dt / 0.14));
        }
        bA_.d = 0.0;
        bool u = (lV_ < bA_.until);
        if (u && pA_.name != ClipId::Roll && pA_.name != ClipId::SpinFall && !j_.active && !hasQueuedDashPress_ && !mA_.active) {
            IA_.active = false; Z_.active = false; zA_.reset();
            startleT_ = 0.0; headAimHold_ = 0.0;
            switchState(ClipId::Roll, 0.15);
            pA_.v = 0.0; pA_.sum = 0.0;
            double CA = 65.0 * DEG * (std::sin(q_) > 0.0 ? 1.0 : -1.0);
            if (!w_.active && rq_ < TUNE_WALK_ON) Z_ = {true, CA, 260.0 / oA_};
        }

        const auto& meta = clips.meta(pA_.name);
        double dur = (kA_ && isTrick(pA_.name)) ? 1.5 : meta.duration;
        if (pA_.name == ClipId::SpinFall) {
            pA_.t += dt / dur;
            XA_ = 0.0; Sq_ = {RA_.x, RA_.y};
            if (pA_.t >= 1.0) {
                switchState(ClipId::Idle, 0.12);
                nA_ = ClipId::Idle; WA_ = 0.0;
                DA_ = lV_ + 1200.0; hA_ = false;
                if (std::hypot(wq(RA_.x) - t_.x, Bq(RA_.y) - t_.z) > oA_ + 30.0) startDash();
            }
        } else if (pA_.name == ClipId::Purr360) {
            pA_.t += dt / dur;
            XA_ = 0.0; Sq_ = {RA_.x, RA_.y};
            pA_.farTime = (std::hypot(wq(RA_.x) - pA_.hx, Bq(RA_.y) - pA_.hz) > std::max(80.0, pA_.len * 1.2)) ? (pA_.farTime + dt) : 0.0;
            bool CA = pA_.farTime > 0.14;
            if (pA_.t >= 1.0 || CA) {
                switchState(ClipId::Idle, CA ? 0.14 : 0.1);
                nA_ = ClipId::Idle; WA_ = 0.0;
                n_ = lV_ + 1200.0;
            }
        } else if (pA_.name == ClipId::PounceWiggle) {
            pA_.t += dt / meta.duration;
            XA_ = 0.0;
            double distNow = std::hypot(wq(RA_.x) - t_.x, Bq(RA_.y) - t_.z) - oA_;
            // Aim eagerly at the distant target while wiggling
            double aimYaw = std::atan2(wq(RA_.x) - t_.x, Bq(RA_.y) - t_.z);
            q_ = CatPose::wrap(q_ + CatPose::wrap(aimYaw - q_) * (1.0 - std::exp(-dt / 0.045)));
            g_ = q_;
            if (distNow < 85.0) {
                switchState(ClipId::Idle, 0.10);
                nA_ = ClipId::Idle; WA_ = 0.0;
            } else if (pA_.t >= 1.0) {
                switchState(ClipId::Idle, 0.09);
                nA_ = ClipId::Idle; WA_ = 0.0;
                startDash();
            }
        } else if (pA_.name == ClipId::BigStretch) {
            pA_.t += dt / meta.duration;
            if (D || mq_) {
                switchState(ClipId::Idle, 0.14);
                nA_ = ClipId::Idle; WA_ = 0.0; XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
            } else if (pA_.t >= 1.0) {
                switchState(ClipId::Idle, 0.18);
                nA_ = ClipId::Idle; WA_ = 0.0; XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
                if (funAnims_ && lV_ >= nextWakeMeowMs_) {
                    nextWakeMeowMs_ = lV_ + 20000.0;
                    meow(0.55);
                }
            }
        } else if (pA_.name == ClipId::HeadShake) {
            pA_.t += dt / meta.duration;
            if (D || mq_) {
                switchState(ClipId::Idle, 0.12);
                nA_ = ClipId::Idle; WA_ = 0.0;
            } else if (pA_.t >= 1.0) {
                switchState(ClipId::Idle, 0.14);
                nA_ = ClipId::Idle; WA_ = 0.0;
            }
        } else if (pA_.name == ClipId::GroomPaw || pA_.name == ClipId::TailChase) {
            pA_.t += dt / meta.duration;
            if (D || mq_) {
                switchState(ClipId::Idle, 0.14);
                nA_ = ClipId::Idle; WA_ = 0.0; XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
            } else if (pA_.t >= 1.0) {
                switchState(ClipId::Sit, 0.22);
                XA_ = 1.95; // sit briefly then drift naturally into LieDown -> Sleep (30Hz)
            }
        } else if (pA_.name == ClipId::WallStretch) {
            pA_.t += dt / meta.duration;
            // Crisp 78-deg lateral profile hugging the vertical screen bezel (head subtly angles +15 deg toward viewer at peak!)
            double wallYaw = (wallStretchSide_ < 0 ? -78.0 : 78.0) * DEG;
            q_ = CatPose::wrap(q_ + CatPose::wrap(wallYaw - q_) * (1.0 - std::exp(-dt / 0.10)));
            g_ = q_;
            // Gently align ground anchor during stand-up so raised front paws press flush against the monitor bezel
            if (PA_ < 1e20 && pA_.t < 0.30) {
                double edgeTargetX = (wallStretchSide_ < 0) ? 42.0 : std::max(42.0, wq(PA_) - 42.0);
                double clampedTarget = clamp(edgeTargetX, wallStartX_ - 54.0, wallStartX_ + 54.0);
                t_.x += (clampedTarget - t_.x) * (1.0 - std::exp(-dt / 0.11));
            }
            if (D || mq_) {
                switchState(ClipId::Idle, 0.14);
                nA_ = ClipId::Idle; WA_ = 0.0; XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
            } else if (pA_.t >= 1.0) {
                switchState(ClipId::Sit, 0.24);
                XA_ = 1.65; // relax briefly in Sit then curl up into LieDown -> Sleep if user stays idle
            }
        } else if (pA_.name == ClipId::Wake) {
            bool fast = !pA_.full;
            pA_.t += dt / (fast ? (0.16 / riseAt_) : meta.duration);
            if (fast) {
                // Smoothly turn gaze/body toward the cursor while standing up in place (zero belly-slide!)
                double aimYaw = std::atan2(wq(RA_.x) - t_.x, Bq(RA_.y) - t_.z);
                q_ = CatPose::wrap(q_ + CatPose::wrap(aimYaw - q_) * (1.0 - std::exp(-dt / 0.08)));
                g_ = q_;
            }
            if (pA_.full && (U > std::max(26.0, FA_) || (S > 260.0 && U > FA_ + 8.0))) wakeUp(true);
            if (fast ? (pA_.t >= riseAt_) : (pA_.t >= 1.0)) {
                if (!fast && funAnims_ && !D && lV_ >= nextBigStretchMs_) {
                    nextBigStretchMs_ = lV_ + 16000.0;
                    switchState(ClipId::BigStretch, 0.18);
                    XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
                } else {
                    switchState(ClipId::Idle, fast ? 0.14 : 0.05);
                    nA_ = ClipId::Idle; WA_ = 0.0; XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
                }
            }
        } else if (isRestClip(pA_.name)) {
            pA_.t += dt / meta.duration;
            if (D || (mq_ && !j_.active)) {
                wakeUp(U > 26.0 || S > 260.0 || mq_);
            } else if (pA_.name == ClipId::LieDown && pA_.t >= 1.0) {
                switchState(ClipId::Sleep, 0.05);
            } else if (pA_.name == ClipId::Sit && funAnims_ && !edgePerch_ && XA_ > 1.45 && lV_ >= nextIdlePlayMs_) {
                nextIdlePlayMs_ = lV_ + 20000.0;
                idlePlayToggle_ = !idlePlayToggle_;
                switchState(idlePlayToggle_ ? ClipId::GroomPaw : ClipId::TailChase, 0.22);
            } else if (pA_.name == ClipId::Sit && XA_ > 2.2) {
                switchState(ClipId::LieDown, 0.12, sitAt_);
            }
        } else if (pA_.name == ClipId::Loading) {
            pA_.t += dt / meta.duration;
        } else if (pA_.name == ClipId::Roll) {
            XA_ = 0.0;
            double sq = u ? (bA_.dir * mix(1.15, 3.0, ss(250.0, 4500.0, bA_.rate)))
                          : ((pA_.v < 0.0 ? -1.0 : 1.0) * std::max(std::fabs(pA_.v), 3.3));
            pA_.v += (sq - pA_.v) * (1.0 - std::exp(-dt / 0.07));
            double Vq = pA_.t - 0.9;
            pA_.t += pA_.v * dt;
            pA_.sum += std::fabs(pA_.v) * dt;
            double Mq = pA_.t - 0.9;
            bool Jq = (std::floor(Vq) != std::floor(Mq)) || kA_;
            if (!u && Jq && (pA_.sum > 0.6 || kA_)) {
                if (!kA_) pA_.t = 0.9;
                switchState(ClipId::Idle, 0.26);
                nA_ = ClipId::Idle; WA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
            }
        }

        if (D && pA_.name != ClipId::Wake) {
            XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
            if (Z_.active && U > 0.0) Z_.active = false;
        }
        if (j_.active || w_.active || IA_.active) XA_ = std::min(XA_, 0.05);

        bool uA = mq_ || (lV_ < qV_);
        bool AA = !mA_.active && shakeRes_.n >= 2 && !isTrick(pA_.name) && !IA_.active;
        if (mA_.active) mA_.off += ((mA_.on ? mA_.dy : 0.0) - mA_.off) * (1.0 - std::exp(-dt / 0.06));
        double N = wq(RA_.x);
        double O = Bq(RA_.y + (mA_.active ? mA_.off : 0.0));
        Vec2 H{E.first / GA_, E.second / (GA_ * DV)};
        Vec2 aA{N, O};

        if (AA) {
            double CA = wq(shakeRes_.x), sq = Bq(shakeRes_.y);
            if (eV_ < 0.02) { MV_ = CA; M_ = sq; }
            MV_ += (CA - MV_) * (1.0 - std::exp(-dt / 0.1));
            M_ += (sq - M_) * (1.0 - std::exp(-dt / 0.1));
            if (std::hypot(N - MV_, O - M_) > wq(shakeRes_.len) * 1.25 + 40.0) shakeRes_ = {};
        }
        eV_ += ((AA ? 1.0 : 0.0) - eV_) * (1.0 - std::exp(-dt / 0.05));
        if (eV_ < 0.003) eV_ = 0.0;
        if (eV_ > 0.0) {
            aA.x = mix(aA.x, MV_, eV_);
            aA.z = mix(aA.z, M_, eV_);
            H.x *= 1.0 - eV_; H.z *= 1.0 - eV_;
        }
        if (pA_.name == ClipId::Purr360) {
            aA.x = pA_.hx; aA.z = pA_.hz; H.x = H.z = 0.0;
        }

        if (zA_.has_value() && (D || pA_.name != ClipId::Idle)) zA_.reset();
        if (zA_.has_value() && !Z_.active && std::hypot(N - t_.x - oA_ * std::sin(q_), O - t_.z - oA_ * std::cos(q_)) < 6.0) {
            double CA = pickRestYaw();
            if (std::fabs(CatPose::wrap(CA - q_)) > 0.05) Z_ = {true, CA, 150.0 / oA_};
            else enterRest(*zA_);
        }

        bool wallPending = (funAnims_ && !kA_ && wallEdge_ != 0 && !wallStretchedThisVisit_ && lV_ >= nextWallStretchMs_);
        bool MA = (pA_.name == ClipId::Idle && !mA_.active && !j_.active && !w_.active && eV_ == 0.0 && nA_ == ClipId::Idle && !zA_.has_value());
        if (MA && !Z_.active && !isTrick(pA_.name) && !wallPending && XA_ > (uA ? 0.2 : 0.5)) {
            double CA = pickRestYaw();
            if (std::fabs(CatPose::wrap(CA - q_)) > 0.25) Z_ = {true, CA, 95.0 / oA_};
        }
        if (MA && !Z_.active && tq_.active && tq_.t < 0.5 && std::cos(q_) < 0.45) {
            Z_ = {true, pickRestYaw(), 330.0 / oA_};
        }
        if (Z_.active && (std::fabs(CatPose::wrap(Z_.to - q_)) < 0.03 || j_.active)) Z_.active = false;

        if (pA_.name == ClipId::SpinFall && pA_.t > 0.05 && pA_.t < 0.4) {
            double restTarget = (pA_.spinDir < 0.0) ? -HA : HA;
            q_ = CatPose::wrap(q_ + CatPose::wrap(restTarget - q_) * std::min(1.0, dt / (0.4 - pA_.t) / clips.meta(ClipId::SpinFall).duration));
            g_ = q_;
        }

        // 8) Head-boop startle: use the EXACT CatRig-projected 2D screen head center (with HEAD_PULL=0.85),
        // segment-to-head hit test (never misses fast flicks), instant+smoothed approach velocity (works even
        // on short 30-DIP pokes & sleeping cats), and a brief 180ms freeze-grace so 2.67x Z foreshortening
        // doesn't make the cat flee northward before your cursor can touch its head!
        bool headAiming = false;
        bool pettingOrShaking = (shakeRes_.n >= 2 || eV_ > 0.05 || (lV_ - d_) < 450.0 || lV_ < n_ || pendingTrick_.has_value());
        {
            double hx = hasLastOut_ ? mix(lastOut_.pose.chest.x, lastOut_.pose.head.x, 0.85) : 0.0;
            double hy = hasLastOut_ ? (mix(lastOut_.pose.chest.y, lastOut_.pose.head.y, 0.85) + lastOut_.pose.root.y) : 44.0;
            double hz = hasLastOut_ ? mix(lastOut_.pose.chest.z, lastOut_.pose.head.z, 0.85) : 18.0;
            double yawH = hasLastOut_ ? lastOut_.pose.root.yaw : q_;
            double csH = std::cos(yawH), snH = std::sin(yawH);
            double wxH = hx * csH + hz * snH;
            double wzH = -hx * snH + hz * csH;
            double headScrX = toScrX(t_.x) + wxH * GA_;
            double headScrY = toScrY(t_.z) + (wzH * CatRig::SE - hy * CatRig::CE) * GA_;

            if (!hasPrevPtr_) {
                prevPtrX_ = RA_.x; prevPtrY_ = RA_.y; hasPrevPtr_ = true;
                prevHeadDist_ = std::hypot(RA_.x - headScrX, RA_.y - headScrY);
            }
            double stepX = RA_.x - prevPtrX_;
            double stepY = RA_.y - prevPtrY_;
            double stepLen = std::hypot(stepX, stepY);
            double instSpd = stepLen / std::max(dt, 0.004);
            double pokeSpd = std::max(S, instSpd);

            // Closest distance from cursor movement segment [prevPtr -> RA_] to headScr
            double segT = 0.0;
            if (stepLen > 1e-4) {
                segT = clamp(((headScrX - prevPtrX_) * stepX + (headScrY - prevPtrY_) * stepY) / (stepLen * stepLen), 0.0, 1.0);
            }
            double nearX = prevPtrX_ + stepX * segT;
            double nearY = prevPtrY_ + stepY * segT;
            double segHeadDist = std::hypot(nearX - headScrX, nearY - headScrY);
            double headDist = std::hypot(RA_.x - headScrX, RA_.y - headScrY);

            double rxH = headScrX - prevPtrX_;
            double ryH = headScrY - prevPtrY_;
            double rLenH = std::hypot(rxH, ryH);
            double velApproach = (rLenH > 1.0) ? ((E.first * rxH + E.second * ryH) / rLenH) : 0.0;
            double instApproach = (rLenH > 1.0) ? ((stepX * rxH + stepY * ryH) / (rLenH * std::max(dt, 0.004))) : 0.0;
            double pokeApproach = std::max(velApproach, instApproach);
            // Direction alignment toward the cat's head (uses 50ms velocity too so 120Hz zero-delta frames don't drop aim!)
            double cosToHead = -1.0;
            if (rLenH > 1.0) {
                if (stepLen > 0.3) cosToHead = std::max(cosToHead, (stepX * rxH + stepY * ryH) / (stepLen * rLenH));
                if (S > 12.0)      cosToHead = std::max(cosToHead, (E.first * rxH + E.second * ryH) / (S * rLenH));
            }

            // Issue #11 + Purr360 conflict-free priority:
            // - Strictly blocked during Sleep / LieDown / Wake (never hovers while curled asleep!)
            // - Strictly blocked during Purr360 / SpinFall / Roll / PounceWiggle / BigStretch / gentle petting (eV_ > 0.05 or lV_ < n_)
            // - Strictly blocked during Run / Dash / fast sprint (rq_ >= 150) (never interrupts vigorous chasing!)
            // - Separated from gentle petting by velocity: gentle strokes (<420 DIP/s) pet & purr; brisk direct pokes (>420 DIP/s) startle!
            bool awakeNotRunning = (pA_.name != ClipId::Sleep && pA_.name != ClipId::LieDown && pA_.name != ClipId::Wake &&
                                    pA_.name != ClipId::SpinFall && pA_.name != ClipId::Purr360 && pA_.name != ClipId::Roll &&
                                    pA_.name != ClipId::PounceWiggle && pA_.name != ClipId::BigStretch && pA_.name != ClipId::WallStretch &&
                                    nA_ != ClipId::Run && !w_.active && rq_ < 150.0);
            bool canStartle = funAnims_ && !kA_ && awakeNotRunning && !pettingOrShaking && !mA_.active && !j_.active &&
                              lV_ >= nextStartleMs_;

            if (canStartle && segHeadDist < 38.0 * GA_ &&
                ((pokeApproach > 420.0 && cosToHead > 0.40) || (pokeSpd > 480.0 && cosToHead > 0.55 && prevHeadDist_ > 26.0 * GA_))) {
                startleT_ = 1.0;
                nextStartleMs_ = lV_ + 2800.0;
                headAimHold_ = 0.0;
                w_.active = false;
                if (pA_.name == ClipId::Sit || pA_.name == ClipId::GroomPaw || pA_.name == ClipId::Loading) wakeUp(true);
            } else if (canStartle && headDist < 95.0 * GA_ && cosToHead > 0.58 && pokeApproach > 260.0) {
                // Only hold position briefly (up to 0.20s) on a brisk direct poke toward the head,
                // so gentle petting strokes (<400 DIP/s) around the head stay 100% fluid and unblocked!
                if (headAimHold_ < 0.20) {
                    headAimHold_ += dt;
                    headAiming = true;
                }
            } else {
                headAimHold_ = std::max(0.0, headAimHold_ - dt * 4.0);
            }

            prevPtrX_ = RA_.x;
            prevPtrY_ = RA_.y;
            prevHeadDist_ = headDist;
        }

        // 3) Pounce butt-wiggle trigger: armed whenever the cat was calm (Idle/Sit/LieDown/Sleep/Groom/TailChase)
        // for >= 0.30s; require BOTH world distance > 135 AND genuine 2D screen distance > 155*GA_ (so small vertical
        // upward nudges don't false-trigger via 2.67x Z foreshortening), and yield to petting/shaking gestures!
        if (funAnims_ && !kA_ && !headAiming && !pettingOrShaking && startleT_ <= 0.0 &&
            pA_.name == ClipId::Idle &&
            !j_.active && !mA_.active && !Z_.active && runDur_ < 0.30 &&
            lV_ <= pounceArmedUntil_ && lV_ >= nextPounceMs_) {
            double farDist = std::hypot(N - t_.x, O - t_.z) - oA_;
            double scrFar  = std::hypot(RA_.x - toScrX(t_.x), RA_.y - toScrY(t_.z));
            if (farDist > 135.0 && scrFar > 155.0 * GA_) {
                pounceArmedUntil_ = -1e9;
                nextPounceMs_ = lV_ + 4500.0;
                hq_ = 0.0;
                w_.active = false;
                nA_ = ClipId::Idle; WA_ = 0.0; runDur_ = 0.0;
                switchState(ClipId::PounceWiggle, 0.08);
            }
        }

        // Hold grounded position during Wake (stand up cleanly before walking/running, zero belly-slide!)
        // and during startle arched-back hiss pose (never hangs in mid-air!)
        bool startleFreeze = (startleT_ > 0.42) || headAiming;
        if (pA_.name != ClipId::SpinFall && !isRestClip(pA_.name) && !isFunClip(pA_.name) &&
            pA_.name != ClipId::Wake && !startleFreeze) {
            int sub = std::max(1, static_cast<int>(std::ceil(dt / 0.006)));
            double sdt = dt / sub;
            double vqSum = 0.0, mqSum = 0.0;
            for (int k = 1; k <= sub; ++k) {
                double f = static_cast<double>(k) / sub;
                stepMove(sdt, {mix(C_.x, aA.x, f), mix(C_.z, aA.z, f)}, H);
                vqSum += l_.x / sub;
                mqSum += l_.z / sub;
            }
            l_.x = vqSum; l_.z = mqSum;
        } else {
            l_.x = l_.z = 0.0;
            V_ *= std::exp(-dt / 0.05);
        }
        C_ = aA;

        double cx = std::cos(q_), sx = std::sin(q_);
        double TA = std::hypot(sx, cx * 0.72);
        double NA = l_.x * sx + l_.z * cx;
        double Cq = std::hypot(l_.x, l_.z);
        rq_ += (std::hypot(NA, 0.45 * (l_.x * cx - l_.z * sx)) - rq_) * (1.0 - std::exp(-dt / 0.045));

        if (hasQueuedDashPress_) {
            double CA = std::hypot(N - t_.x, O - t_.z) - oA_;
            double sq = w_.active ? (CA / std::max(w_.v, 1.0)) : 0.0;
            if (!w_.active || sq < 0.07) {
                auto queued = std::move(eA_);
                eA_.clear();
                hasQueuedDashPress_ = false;
                for (auto ps : queued) queuePaw(ps);
            }
        }

        double K = rq_ * TA;
        if (pA_.name == ClipId::Idle) {
            ClipId prevGait = nA_;
            if (mA_.active && nA_ == ClipId::Run) nA_ = ClipId::Walk;
            jq_ = (K < TUNE_WALK_OFF) ? (jq_ + dt) : 0.0;
            if (kA_) {
                nA_ = (K > TUNE_WALK_ON) ? ClipId::Walk : (jq_ > 0.05 ? ClipId::Idle : nA_);
            } else if (nA_ == ClipId::Run) {
                if (K < TUNE_RUN_OFF) nA_ = (K < TUNE_WALK_ON) ? ClipId::Idle : ClipId::Walk;
            } else if (K > TUNE_RUN_ON && !mA_.active && (YA_ += dt) > 0.07 * (1.0 - ss(190.0, 290.0, K))) {
                nA_ = ClipId::Run;
            } else if (nA_ == ClipId::Walk) {
                if (jq_ > 0.05) nA_ = ClipId::Idle;
            } else if (K > TUNE_WALK_ON && !Z_.active) {
                nA_ = ClipId::Walk;
            }
            if (K <= TUNE_RUN_ON) YA_ = 0.0;
            if (nA_ == ClipId::Run) {
                runDur_ += dt;
                calmStillDur_ = 0.0;
                if (runDur_ >= 0.30) pounceArmedUntil_ = -1e9;
            } else if (nA_ == ClipId::Idle) {
                calmStillDur_ += dt;
                if (calmStillDur_ >= 0.30) pounceArmedUntil_ = lV_ + 850.0;
            } else {
                calmStillDur_ = 0.0;
            }
            if (nA_ != prevGait) {
                if (nA_ == ClipId::Idle) {
                    WA_ = 0.0;
                    // 4b) Crisp fluff head-shake after a sustained sprint (yields to startle/petting/shaking)
                    if (funAnims_ && !kA_ && runDur_ >= 0.75 && lV_ >= nextHeadShakeMs_ &&
                        !j_.active && !mA_.active && startleT_ <= 0.0 && !pettingOrShaking) {
                        nextHeadShakeMs_ = lV_ + 14000.0;
                        runDur_ = 0.0;
                        switchState(ClipId::HeadShake, 0.10);
                    } else {
                        runDur_ = 0.0;
                        startBlend(0.17);
                    }
                } else {
                    calmStillDur_ = 0.0;
                    vA_ = matchGaitPhase(nA_);
                    startBlend(prevGait == ClipId::Idle ? 0.13 : 0.11);
                }
            }
            if (nA_ == ClipId::Idle) WA_ += dt / clips.meta(ClipId::Idle).duration;
        } else {
            if (isRestClip(pA_.name) || pA_.name == ClipId::GroomPaw || pA_.name == ClipId::TailChase || pA_.name == ClipId::Loading) {
                calmStillDur_ += dt;
                if (calmStillDur_ >= 0.30) pounceArmedUntil_ = lV_ + 850.0;
            } else if (pA_.name == ClipId::Wake) {
                pounceArmedUntil_ = std::max(pounceArmedUntil_, lV_ + 650.0);
            } else {
                calmStillDur_ = 0.0;
            }
            if (pA_.name != ClipId::Idle) runDur_ = 0.0;
        }

        double sA = 1.0;
        vq_ = 0.0;
        double dA = 0.0;
        if (pA_.name == ClipId::Idle && nA_ != ClipId::Idle) {
            const auto& gFact = (nA_ == ClipId::Walk) ? gaitWalk_ : gaitRun_;
            double rate = (nA_ == ClipId::Walk) ? 3.5 : 4.6;
            double ease = (nA_ == ClipId::Walk) ? 2.4 : 2.9;
            double Vq = mix(1.32, 1.8, cx * cx * cx * cx);
            sA = clamp(rq_ / (gFact.stride * ease), 1.0, Vq);
            double Mq = (std::fabs(NA) > 0.4 * Cq ? NA : 0.0) / (gFact.stride * sA);
            double Jq = rate * 1.02;
            vq_ = (nA_ == ClipId::Run || kA_) ? ss(1.0, 1.25, std::fabs(Mq) / Jq) : 0.0;
            if (nA_ == ClipId::Run && vq_ > 0.0) {
                double sV = clamp(std::fabs(Mq) / Jq, 1.0, 4.0);
                double CV = gFact.airAt(vA_);
                double sgn = (Mq >= 0.0) ? 1.0 : -1.0;
                Mq = sgn * (CV >= 0.0 ? mix(Jq, 2.7, ss(1.0, 2.0, sV)) : Jq * mix(1.0, 1.45, ss(1.0, 2.0, sV)));
                dA = (CV >= 0.0) ? std::sin(PI * CV) * 9.0 * ss(1.0, 2.4, sV) : 0.0;
            } else {
                Mq = clamp(Mq, -Jq, Jq);
            }
            if (nA_ == ClipId::Run && std::fabs(Mq) < 1.6) Mq = (Mq < -0.3) ? Mq : 1.6;
            vA_ = frac(vA_ + Mq * dt);
        }
        oq_ += (dA - oq_) * (1.0 - std::exp(-dt / 0.03));

        // 9) Outer screen-edge upright WallStretch trigger (~1.25s dwell at left or right edge)
        bool wallReady = funAnims_ && !kA_ && wallEdge_ != 0 && !wallStretchedThisVisit_ && !D && !uA &&
                         !j_.active && !hasQueuedDashPress_ && !w_.active && !IA_.active && !mA_.active &&
                         !pettingOrShaking && startleT_ <= 0.0 && lV_ >= nextWallStretchMs_ &&
                         ((pA_.name == ClipId::Idle && nA_ == ClipId::Idle) || pA_.name == ClipId::Sit);
        if (wallReady) {
            wallHoldDur_ += dt;
            if (wallHoldDur_ >= 1.25) {
                wallHoldDur_ = 0.0;
                wallStretchedThisVisit_ = true;
                wallStretchSide_ = wallEdge_;
                lastWallSide_ = wallEdge_;
                wallStartX_ = t_.x;
                nextWallStretchMs_ = lV_ + 3500.0;
                Z_.active = false;
                switchState(ClipId::WallStretch, 0.16);
                XA_ = 0.0; Sq_ = {RA_.x, RA_.y}; FA_ = 0.0;
            }
        } else {
            wallHoldDur_ = 0.0;
        }

        if (pA_.name == ClipId::Idle && !j_.active && !hasQueuedDashPress_ && !w_.active && !IA_.active && !Z_.active &&
            eV_ == 0.0 && nA_ == ClipId::Idle && !zA_.has_value() && (MA || kA_)) {
            if (uA) { if (XA_ > 0.22) switchState(ClipId::Loading, 0.3); }
            else if (XA_ > (wallReady ? 1.50 : 1.0)) switchState(ClipId::Sit, 0.34);
        }
        if (pA_.name == ClipId::Loading) {
            if (D) { switchState(ClipId::Idle, 0.16); nA_ = ClipId::Idle; WA_ = 0.0; }
            else if (!uA) { double tcur = pA_.t; switchState(ClipId::Sit, 0.2, std::fmod(tcur, 1.0)); XA_ = std::max(XA_, 1.0); }
        }

        // Evaluate base pose
        CatPose pose;
        ClipId KA = pA_.name;
        if (KA == ClipId::Idle) {
            if (nA_ == ClipId::Idle) pose = clips.eval(ClipId::Idle, kA_ ? 0.0 : frac(WA_));
            else if (kA_ && vq_ > 0.0) pose = clips.eval(ClipId::Idle, 0.0);
            else {
                pose = clips.eval(nA_, vA_);
                if (sA > 1.0) {
                    const auto& gFact = (nA_ == ClipId::Walk) ? gaitWalk_ : gaitRun_;
                    for (int i = 0; i < 4; ++i) {
                        pose.leg(i).z = gFact.mid[i] + (pose.leg(i).z - gFact.mid[i]) * sA;
                    }
                }
            }
        } else if (kA_ && KA == ClipId::Roll) {
            pose = clips.eval(ClipId::Roll, 0.86);
        } else if (kA_ && isTrick(KA)) {
            pose = clips.eval(KA, KA == ClipId::SpinFall ? 0.74 : 0.5, q_, pA_.spinDir);
            if (KA == ClipId::Purr360) pose.root.yaw = 0.0;
        } else {
            double pt = clips.meta(KA).loop ? frac(pA_.t) : std::min(1.0, pA_.t);
            pose = clips.eval(KA, pt, q_, pA_.spinDir);
        }

        // Overlay paw swat
        if (j_.active) applyPawOverlay(pose, dt);

        // Overlay yarn grab / stretch / window-resize tug
        if (mA_.active) {
            bool close = !w_.active && std::hypot(N - t_.x, O - t_.z) < oA_ + 34.0;
            mA_.t += dt;
            mA_.g += (((mA_.on && close && KA == ClipId::Idle) ? 1.0 : 0.0) - mA_.g) * (1.0 - std::exp(-dt / 0.075));
            mA_.tugW += (((mA_.tug && mA_.on && KA == ClipId::Idle) ? 1.0 : 0.0) - mA_.tugW) * (1.0 - std::exp(-dt / 0.08));
            if (KA == ClipId::SpinFall || (!mA_.on && mA_.g < 0.01)) {
                mA_.active = false;
                mA_.tug = false;
                mA_.tugW = 0.0;
            } else {
                CatPose sq = clips.evalStretchAt(kA_ ? 0.0 : frac(mA_.t / clips.meta(ClipId::Stretch).duration), mA_.h);
                double Vq = mA_.g;
                auto blendPart = [&](auto& dst, const auto& src, double w) { dst = mix(dst, src, w); };
                double wP = Vq * 0.85, wC = Vq * 0.9, wH = Vq * 0.9, wE = Vq, wT = Vq * 0.9;
                blendPart(pose.pelvis.x, sq.pelvis.x, wP); blendPart(pose.pelvis.y, sq.pelvis.y, wP);
                blendPart(pose.pelvis.z, sq.pelvis.z, wP); blendPart(pose.pelvis.roll, sq.pelvis.roll, wP);
                blendPart(pose.chest.x, sq.chest.x, wC); blendPart(pose.chest.y, sq.chest.y, wC);
                blendPart(pose.chest.z, sq.chest.z, wC); blendPart(pose.chest.roll, sq.chest.roll, wC);
                blendPart(pose.head.x, sq.head.x, wH); blendPart(pose.head.y, sq.head.y, wH);
                blendPart(pose.head.z, sq.head.z, wH); blendPart(pose.head.yaw, sq.head.yaw, wH);
                blendPart(pose.head.pitch, sq.head.pitch, wH); blendPart(pose.head.roll, sq.head.roll, wH);
                blendPart(pose.earL.pitch, sq.earL.pitch, wE); blendPart(pose.earL.splay, sq.earL.splay, wE);
                blendPart(pose.earR.pitch, sq.earR.pitch, wE); blendPart(pose.earR.splay, sq.earR.splay, wE);
                blendPart(pose.tail.lift, sq.tail.lift, wT); blendPart(pose.tail.side, sq.tail.side, wT);
                blendPart(pose.tail.curlUp, sq.tail.curlUp, wT); blendPart(pose.tail.curlSide, sq.tail.curlSide, wT);
                blendPart(pose.tail.wave, sq.tail.wave, wT); blendPart(pose.tail.phase, sq.tail.phase, wT);
                blendPart(pose.tail.ground, sq.tail.ground, wT);
                pose.legBL.z += -5.0 * Vq; pose.legBR.z += -5.0 * Vq;
                for (int i : {0, 1}) {
                    blendPart(pose.leg(i).x, sq.leg(i).x, Vq);
                    blendPart(pose.leg(i).y, sq.leg(i).y, Vq);
                    blendPart(pose.leg(i).z, sq.leg(i).z, Vq);
                    blendPart(pose.leg(i).curl, sq.leg(i).curl, Vq);
                }

                // Window-resize effort overlay: focused airplane ears, energetic tail wag, rhythmic brace-and-tug!
                double tw = mA_.tugW * Vq;
                if (tw > 0.01 && !kA_) {
                    double effort = clamp(std::hypot(E.first, E.second) / 360.0, 0.0, 1.0);
                    double fwdPull = (E.first * std::sin(q_) + E.second * std::cos(q_)) / 380.0;
                    double lean = clamp(fwdPull, -1.0, 1.0); // >0 pushing forward, <0 pulling backward
                    double wobble = std::sin(mA_.t * 22.0) * (0.45 + 0.55 * effort);
                    pose.pelvis.z += (-3.5 + lean * 2.5 - wobble * 1.2) * tw;
                    pose.pelvis.y += (-2.5 + std::fabs(wobble) * 1.2) * tw;
                    pose.chest.z  += (lean * 2.0 + wobble * 1.0) * tw;
                    pose.chest.y  += (-1.8) * tw;
                    pose.head.pitch += (10.0 * DEG + wobble * 3.0 * DEG) * tw;
                    pose.head.roll  += (std::sin(mA_.t * 14.0) * 6.0 * DEG) * tw;
                    pose.earL.pitch += (16.0 * DEG) * tw;
                    pose.earR.pitch += (16.0 * DEG) * tw;
                    pose.earL.splay += (18.0 * DEG) * tw;
                    pose.earR.splay += (18.0 * DEG) * tw;
                    pose.tail.wave  += (0.35 + 0.35 * effort) * tw;
                    pose.tail.phase  = -mA_.t * (10.0 + 8.0 * effort);
                    pose.tail.side  += std::sin(mA_.t * 12.0) * 18.0 * DEG * tw;
                    pose.legBL.z    += -3.0 * tw;
                    pose.legBR.z    += -3.0 * tw;
                }
            }
        }

        // Overlay meow scream
        if (tq_.active) {
            tq_.t += dt / clips.meta(ClipId::Meow).duration;
            tq_.clock += dt;
            tq_.loud += (tq_.to - tq_.loud) * (1.0 - std::exp(-dt / 0.05));
            XA_ = std::min(XA_, 0.1);
            if (tq_.t >= 1.0 || KA == ClipId::SpinFall) tq_.active = false;
            else CatClips::scream(pose, CatClips::meowAt(tq_.t), tq_.loud, kA_ ? 0.0 : tq_.clock);
        }

        // Active hand-control leg mask (bit 0 = FL, bit 1 = FR)
        int pawMask = 0;
        if (j_.active) pawMask = (j_.side == PawSide::Left) ? 1 : (j_.side == PawSide::Right ? 2 : 3);
        else if (mA_.active && mA_.g > 0.02) pawMask = 3;

        // Quintic Hermite pose transition blend
        packBlend(pose, Nq_.data());
        if (dq_.active) {
            if (dq_.fresh) {
                dq_.fresh = false;
                for (int i = 0; i < CatPose::BLEND_FIELDS; ++i) {
                    double Mq = Xq_[i] - Nq_[i];
                    double Jq = Xq_[i] - zq_[i];
                    if (blendIsAngle_[i]) { Mq = CatPose::wrap(Mq); Jq = CatPose::wrap(Jq); }
                    Jq /= Lq_;
                    double sV = 3.0 * std::fabs(Mq) / dq_.dur;
                    Zq_[i] = Mq;
                    double sgnJ = (Jq >= 0.0) ? 1.0 : -1.0;
                    Aq_[i] = (Jq * Mq > 0.0) ? sgnJ * std::min(std::fabs(Jq), sV * 0.5) : sgnJ * std::min(std::fabs(Jq), sV);
                }
            }
            dq_.t += dt;
            auto hMain = quinticHermite(dq_.dur, dq_.t);
            auto hTail = quinticHermite(dq_.dur * 1.6, dq_.t);
            for (int i = 0; i < CatPose::BLEND_FIELDS; ++i) {
                const auto& hh = blendIsTail_[i] ? hTail : hMain;
                Nq_[i] += Zq_[i] * hh.first + Aq_[i] * hh.second;
            }
            unpackBlend(Nq_.data(), pose);
            pose.fx.zzz = clamp(pose.fx.zzz, 0, 1); pose.fx.hearts = clamp(pose.fx.hearts, 0, 1);
            pose.fx.stars = clamp(pose.fx.stars, 0, 1); pose.fx.impactL = clamp(pose.fx.impactL, 0, 1);
            pose.fx.impactR = clamp(pose.fx.impactR, 0, 1); pose.fx.purr = clamp(pose.fx.purr, 0, 1);
            pose.fx.meow = clamp(pose.fx.meow, 0, 1); pose.fx.loud = clamp(pose.fx.loud, 0, 1);
            pose.eyes.open = clamp(pose.eyes.open, 0, 1); pose.eyes.happy = clamp(pose.eyes.happy, 0, 1);
            pose.eyes.dizzy = clamp(pose.eyes.dizzy, 0, 1);
            for (int i = 0; i < 4; ++i) {
                pose.leg(i).curl = clamp(pose.leg(i).curl, 0.0, 1.0);
                if (pose.root.roll == 0.0) pose.leg(i).y = std::max(pose.leg(i).y, 0.0);
            }
            if (dq_.t >= dq_.dur * 1.6) dq_.active = false;
        }
        zq_ = Xq_;
        Xq_ = Nq_;
        Lq_ = dt;

        nV_ = (KA == ClipId::Sleep || KA == ClipId::SpinFall || KA == ClipId::Purr360) ? pose.fx.phase : frac(nV_ + dt * 0.35);
        pose.fx.phase = nV_;
        if (KA == ClipId::SpinFall) SV_ = pose.eyes.phase;
        else pose.eyes.phase = SV_;

        yV_ += ((uA ? 1.0 : 0.0) - yV_) * (1.0 - std::exp(-dt / 0.06));
        if (yV_ < 0.004) { yV_ = 0.0; uq_ = 0.0; }
        else uq_ += dt * spinRate_;
        pose.spinner.alpha = std::min(1.0, yV_ * 1.02);
        pose.spinner.phase = frac(spin0_ + uq_);

        applySecondarySprings(pose, dt, H, N, O);

        // 7) Taskbar edge perch overlay: relaxed dangling tail swaying gently over the taskbar ledge
        bool wantPerch = funAnims_ && edgePerch_ && !mA_.active && !j_.active && !w_.active &&
                         (KA == ClipId::Sit || (KA == ClipId::Idle && nA_ == ClipId::Idle && XA_ > 0.4));
        perchW_ += ((wantPerch ? 1.0 : 0.0) - perchW_) * (1.0 - std::exp(-dt / 0.18));
        if (perchW_ < 0.005) perchW_ = 0.0;
        if (perchW_ > 0.0 && !kA_) {
            perchClock_ += dt;
            double sw = std::sin(perchClock_ * 2.1);
            double swLag = std::sin(perchClock_ * 2.1 - 0.55);
            pose.tail.lift     = mix(pose.tail.lift, -22.0 * DEG, perchW_);
            pose.tail.ground   = mix(pose.tail.ground, 0.0, perchW_);
            pose.tail.side     = mix(pose.tail.side, sw * 34.0 * DEG, perchW_);
            pose.tail.curlSide = mix(pose.tail.curlSide, swLag * 30.0 * DEG, perchW_);
            pose.tail.curlUp   = mix(pose.tail.curlUp, -14.0 * DEG, perchW_);
            // Occasional curious ear flick while watching over the taskbar
            double flick = std::pow(std::max(0.0, std::sin(perchClock_ * 1.15)), 16.0);
            pose.earR.splay += 14.0 * DEG * flick * perchW_;
        }

        // 6) Clipboard copy (joyful hop + hold mini paper note) & Ctrl+V paste (double-paw forward toss)
        double bonusHop = 0.0;
        if (clipPopT_ > 0.0) {
            clipPopT_ = std::max(0.0, clipPopT_ - dt / 0.50);
            double uPop = 1.0 - clipPopT_;
            double arc = std::sin(PI * uPop);
            if (!kA_) {
                bonusHop += 18.0 * arc;
                pose.root.squash *= 1.0 + 0.14 * std::sin(TAU * uPop);
                pose.earL.pitch += -18.0 * DEG * arc;
                pose.earR.pitch += -18.0 * DEG * arc;
                pose.earL.splay += -10.0 * DEG * arc;
                pose.earR.splay += -10.0 * DEG * arc;
                pose.head.pitch += -14.0 * DEG * arc;
                pose.tail.lift  += 28.0 * DEG * arc;
                pose.tail.wave  += 0.35 * arc;
                pose.eyes.happy  = std::max(pose.eyes.happy, 0.75 * arc);
            }
        }
        if (clipDeliverT_ > 0.0) {
            clipDeliverT_ = std::max(0.0, clipDeliverT_ - dt / 0.38);
            double arc = std::sin(PI * (1.0 - clipDeliverT_));
            if (!kA_) {
                pose.chest.z += 5.5 * arc;
                pose.head.z  += 6.0 * arc;
                pose.head.pitch += 10.0 * DEG * arc;
                pose.tail.lift  += 18.0 * DEG * arc;
                pose.eyes.happy  = std::max(pose.eyes.happy, 0.85 * arc);
            }
        }
        if (clipTossT_ > 0.0) {
            clipTossT_ += dt / 0.40;
            if (clipTossT_ >= 1.0) {
                clipTossT_ = 0.0;
                clipNoteAlpha_ = 0.0;
            } else {
                clipNoteAlpha_ = 1.0 - ss(0.45, 1.0, clipTossT_);
            }
        } else if (lV_ < clipCarryUntil_) {
            double rem = (clipCarryUntil_ - lV_) / 1000.0;
            clipNoteAlpha_ = (rem < 0.7) ? clamp(rem / 0.7, 0.0, 1.0) : 1.0;
        } else {
            clipNoteAlpha_ = std::max(0.0, clipNoteAlpha_ - dt / 0.25);
        }

        // 8) Head-boop startle overlay (Issue #11): crisp 0.16s ballistic micro-hop (gravity parabola, lands fast!)
        // followed by an unmistakable grounded Halloween-cat arched back + flattened airplane ears + puffed vertical tail + hiss!
        if (startleT_ > 0.0) {
            startleT_ = std::max(0.0, startleT_ - dt / 0.58);
            double uSt = 1.0 - startleT_;
            double hopU = clamp(uSt / 0.28, 0.0, 1.0);
            double hopArc = (uSt < 0.28) ? (4.0 * hopU * (1.0 - hopU)) : 0.0;
            double archEnv = ss(0.05, 0.20, uSt) * (1.0 - ss(0.72, 1.0, uSt));
            double earEnv  = ss(0.0, 0.08, uSt)  * (1.0 - ss(0.75, 1.0, uSt));
            double hissEnv = ss(0.04, 0.15, uSt) * (1.0 - ss(0.62, 0.90, uSt));
            if (!kA_) {
                bonusHop += 15.0 * hopArc;
                pose.root.squash *= 1.0 + 0.10 * hopArc - 0.08 * ss(0.25, 0.34, uSt) * (1.0 - ss(0.34, 0.48, uSt));
                pose.root.z   += -5.5 * archEnv;
                pose.chest.y  += 7.5 * archEnv;
                pose.pelvis.y += 9.0 * archEnv;
                pose.chest.z  += -4.5 * archEnv;
                pose.pelvis.z +=  5.5 * archEnv;
                pose.head.y   += -6.5 * archEnv;
                pose.head.z   += -7.0 * earEnv;
                pose.head.pitch += -14.0 * DEG * earEnv;
                pose.earL.pitch += 44.0 * DEG * earEnv;
                pose.earR.pitch += 44.0 * DEG * earEnv;
                pose.earL.splay += 48.0 * DEG * earEnv;
                pose.earR.splay += 48.0 * DEG * earEnv;
                pose.tail.lift   = mix(pose.tail.lift, 92.0 * DEG, earEnv);
                pose.tail.curlUp = mix(pose.tail.curlUp, 4.0 * DEG, earEnv);
                pose.tail.wave  += 0.32 * archEnv;
                pose.tail.phase += uSt * 5.5 * TAU;
                pose.eyes.open   = clamp(pose.eyes.open + 0.25 * earEnv, 0.0, 1.25);
                pose.eyes.happy  = 0.0;
                pose.mouth.open  = std::max(pose.mouth.open, 0.55 * hissEnv);
            }
        }

        hq_ = std::max(0.0, hq_ - dt / 0.3);
        double QV = kA_ ? 0.0 : (4.5 * ss(9.0, 15.0, std::fabs(V_)) * (KA == ClipId::Idle ? 1.0 : 0.0));
        double hV = kA_ ? 0.0 : (oq_ + 11.0 * std::sin(PI * hq_) + QV + bonusHop);
        if (hV > 0.0) {
            pose.root.y += hV;
            pose.shadow.scale *= 1.0 - 0.012 * hV;
            pose.shadow.alpha *= 1.0 - 0.015 * hV;
        }
        applyFootPinning(pose, dt, KA, pawMask, hV);
        pose.root.yaw += q_;

        const char* stName = "idle";
        if (KA == ClipId::SpinFall) stName = "spinFall";
        else if (j_.active) stName = (j_.side == PawSide::Left ? "pawLeft" : (j_.side == PawSide::Right ? "pawRight" : "pawBoth"));
        else if (mA_.active && mA_.on) stName = "stretch";
        else if (tq_.active) stName = "meow";
        else if (KA == ClipId::Purr360 || KA == ClipId::Roll) stName = clips.meta(KA).name;
        else if (uA) stName = "loading";
        else if (KA == ClipId::Idle) stName = Z_.active ? "walk" : clips.meta(nA_).name;
        else stName = clips.meta(KA).name;

        lastOut_.pose = pose;
        lastOut_.x = toScrX(t_.x);
        lastOut_.y = toScrY(t_.z);
        lastOut_.scale = GA_;
        lastOut_.hotX = RA_.x;
        lastOut_.hotY = RA_.y;
        lastOut_.state = stName;
        if (mA_.active && mA_.g > 0.02) {
            lastOut_.grip = {true, toScrX(mA_.x), toScrY(mA_.z), mA_.g, mA_.on};
        } else {
            lastOut_.grip = {};
        }
        lastOut_.footprints = pendingFootprints_;
        lastOut_.footprintCount = pendingFootprintCount_;
        pendingFootprintCount_ = 0;
        lastOut_.away = std::hypot(toScrX(t_.x + oA_ * std::sin(q_)) - RA_.x, toScrY(t_.z + oA_ * std::cos(q_)) - RA_.y);
        lastOut_.clipNoteAlpha = clipNoteAlpha_;
        lastOut_.clipNoteToss = clipTossT_;
        hasLastOut_ = true;
        return lastOut_;
    }

private:
    static constexpr double TUNE_JUMP_PX = 150.0;
    static constexpr double TUNE_WALK_ON = 20.0;
    static constexpr double TUNE_WALK_OFF = 9.0;
    static constexpr double TUNE_RUN_ON = 185.0;
    static constexpr double TUNE_RUN_OFF = 130.0;
    static constexpr double TUNE_ROLL_QUIET = 0.16;

    struct Vec2 { double x = 0, z = 0; };
    struct HistPt { double x, y, t; };

    static inline double clamp(double x, double lo, double hi) { return x < lo ? lo : (x > hi ? hi : x); }
    static inline double ss(double a, double b, double x) {
        double t = clamp((x - a) / (b - a), 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }
    static inline double mix(double a, double b, double t) { return a + (b - a) * t; }
    static inline double frac(double x) { return x - std::floor(x); }
    static inline double softSat(double x, double lim) { return lim * std::tanh(x / lim); }
    static inline bool isTrick(ClipId c) { return c == ClipId::SpinFall || c == ClipId::Purr360; }
    static inline bool isRestClip(ClipId c) { return c == ClipId::Sit || c == ClipId::LieDown || c == ClipId::Sleep; }
    static inline bool isFunClip(ClipId c) {
        return c == ClipId::PounceWiggle || c == ClipId::BigStretch || c == ClipId::HeadShake ||
               c == ClipId::GroomPaw || c == ClipId::TailChase || c == ClipId::WallStretch;
    }

    inline double wq(double x) const { return x / GA_; }
    inline double Bq(double y) const { return y / (GA_ * DV); }
    inline double toScrX(double x) const { return x * GA_; }
    inline double toScrY(double z) const { return z * GA_ * DV; }

    // Exact port of Shake detector (Wq in cat.js)
    struct ShakeResult {
        int kind = 0; // 0=none, 1=hard, 2=soft
        int n = 0;
        double x = 0, y = 0, len = 0;
        double spinDir = 1.0; // +1 = screen CCW (yaw increases), -1 = screen CW (yaw decreases)
    };

    class ShakeDetector {
    public:
        void reset() { S_.clear(); ring_.clear(); hasL_ = false; }
        bool add(double x, double y, double t) {
            if (!hasL_) {
                hasL_ = true; L_ = {x, y, t};
                k_ = {x, y, t, x, y, t, 0, 0};
                ring_.push_back({x, y, t});
                return false;
            }
            double GA = std::hypot(x - L_.x, y - L_.y);
            if (GA < 2.5) {
                if (std::hypot(k_.ex - k_.px, k_.ey - k_.py) < 4.0) k_.pt = t;
                return false;
            }
            L_ = {x, y, t};

            // Maintain a lightweight rolling window for fast circle-spin dizziness detection (Issue #8)
            ring_.push_back({x, y, t});
            while (ring_.size() > 64 || (ring_.size() > 2 && t - ring_.front().t > 1050.0)) {
                ring_.pop_front();
            }
            bool circleHit = checkCircleFast(t);

            k_.path += GA;
            double PA = k_.ex - k_.px, Uq = k_.ey - k_.py;
            double pq = std::hypot(PA, Uq);
            if (pq < 4.0) { k_.ex = x; k_.ey = y; k_.et = t; k_.pathE = k_.path; return circleHit; }
            double Pq = ((x - k_.ex) * PA + (y - k_.ey) * Uq) / pq;
            if (Pq >= 0.0) { k_.ex = x; k_.ey = y; k_.et = t; k_.pathE = k_.path; return circleHit; }
            if (-Pq < std::max(5.0, 0.1 * pq)) return circleHit;
            S_.push_back({pq, std::max(0.004, (k_.et - k_.pt) / 1000.0), k_.pathE,
                          PA / pq, Uq / pq, k_.pt, k_.et, 0.5 * (k_.ex + k_.px), 0.5 * (k_.ey + k_.py)});
            if (S_.size() > 24) S_.erase(S_.begin());
            double d = std::hypot(x - k_.ex, y - k_.ey);
            k_ = {k_.ex, k_.ey, k_.et, x, y, t, d, d};
            return true;
        }

        ShakeResult read(double nowMs) const {
            ShakeResult res;
            double bestRingAng = 0.0;
            // 1) Fast circular swirl detector (spinning mouse in ~1.55+ tight fast circles triggers SpinFall!)
            if (ring_.size() >= 10 && nowMs - ring_.back().t < 150.0) {
                double sumAng = 0.0, pathLen = 0.0;
                double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
                double prevDir = 0.0;
                bool hasPrevDir = false;
                double tFirst = ring_.back().t;
                for (int i = static_cast<int>(ring_.size()) - 1; i > 0; --i) {
                    const auto& b = ring_[i];
                    const auto& a = ring_[i - 1];
                    if (nowMs - a.t > 950.0) break;
                    double dx = b.x - a.x, dy = b.y - a.y;
                    double seg = std::hypot(dx, dy);
                    if (seg < 2.0) continue;
                    pathLen += seg;
                    tFirst = a.t;
                    minX = std::min({minX, a.x, b.x}); maxX = std::max({maxX, a.x, b.x});
                    minY = std::min({minY, a.y, b.y}); maxY = std::max({maxY, a.y, b.y});
                    double dir = std::atan2(dy, dx);
                    if (hasPrevDir) {
                        double da = CatPose::wrap(prevDir - dir);
                        if (std::fabs(da) < 2.2) sumAng += da;
                    }
                    prevDir = dir;
                    hasPrevDir = true;
                    if (std::fabs(sumAng) > std::fabs(bestRingAng)) bestRingAng = sumAng;
                    double dur = std::max(0.08, (ring_.back().t - tFirst) / 1000.0);
                    double span = std::hypot(maxX - minX, maxY - minY);
                    if (std::fabs(sumAng) >= 1.55 * TAU && pathLen / dur >= 520.0 && span >= 32.0 && span <= 480.0) {
                        res.kind = 1;
                        res.n = 4;
                        res.x = 0.5 * (minX + maxX);
                        res.y = 0.5 * (minY + maxY);
                        res.len = 0.5 * span;
                        // Screen CW circles have sumAng > 0 -> match CW cat spin (yaw decreases => spinDir = -1.0);
                        // Screen CCW circles have sumAng < 0 -> match CCW cat spin (yaw increases => spinDir = +1.0).
                        res.spinDir = (sumAng > 0.0) ? -1.0 : 1.0;
                        return res;
                    }
                }
            }

            // 2) Responsive back-and-forth fast shake detector (relaxed angle/straightness/speed for 60Hz & curved flicks)
            std::vector<Stroke> chain;
            for (int i = static_cast<int>(S_.size()) - 1; i >= 0; --i) {
                const auto& GA = S_[i];
                if (GA.len < 7.0 || GA.dur > 0.65 ||
                    GA.path / GA.len > 1.48 + (GA.len < 32.0 ? 5.0 : 1.8) / GA.len) break;
                if (!chain.empty()) {
                    const auto& prev = chain.back();
                    if (GA.ux * prev.ux + GA.uy * prev.uy > -0.52 || prev.t0 - GA.t > 110.0) break;
                }
                chain.push_back(GA);
            }
            if (chain.empty() || nowMs - chain[0].t >= 450.0) return res;
            res.n = static_cast<int>(chain.size());
            size_t uq = std::min<size_t>(2, chain.size());
            for (size_t i = 0; i < uq; ++i) {
                res.x += chain[i].mx / uq;
                res.y += chain[i].my / uq;
                res.len = std::max(res.len, chain[i].len);
            }
            auto evenness = [](const Stroke* a, size_t n) {
                double mn = 1e9, mx = 0.0;
                for (size_t i = 0; i < n; ++i) { mn = std::min(mn, a[i].len); mx = std::max(mx, a[i].len); }
                return mx > 0.0 ? mn / mx : 0.0;
            };
            if (chain.size() >= 3) {
                size_t cnt = std::min<size_t>(4, chain.size());
                double sumL = 0, sumD = 0;
                bool allFast = true;
                for (size_t i = 0; i < cnt; ++i) {
                    sumL += chain[i].len; sumD += chain[i].dur;
                    if (chain[i].len / chain[i].dur < 320.0) allFast = false;
                }
                if (sumD <= 1.05 && sumL / cnt >= 40.0 && sumL / sumD >= 780.0 && allFast && evenness(chain.data(), cnt) >= 0.22) {
                    res.kind = 1;
                    // If the motion has a clear circular/oval swirl trend, honor its true CW/CCW direction!
                    if (std::fabs(bestRingAng) >= 0.65 * TAU) {
                        res.spinDir = (bestRingAng > 0.0) ? -1.0 : 1.0;
                    } else {
                        res.spinDir = (chain[0].ux >= 0.0) ? -1.0 : 1.0;
                    }
                    return res;
                }
            }
            std::vector<Stroke> soft;
            for (const auto& s : chain) {
                if (nowMs - s.t0 < 2600.0 && s.len <= 200.0 && s.dur >= 0.06) soft.push_back(s);
            }
            if (soft.size() >= 3 && soft.size() == chain.size() && hasL_) {
                double sumL = 0, sumD = 0;
                for (const auto& s : soft) { sumL += s.len; sumD += s.dur; }
                auto avgSpd = [](const Stroke* a, size_t n) {
                    double l = 0, d = 0;
                    for (size_t i = 0; i < n; ++i) { l += a[i].len; d += a[i].dur; }
                    return d > 0 ? l / d : 0.0;
                };
                double lV = std::hypot(soft[0].mx - soft[2].mx, soft[0].my - soft[2].my);
                double RV = std::max(0.03, (k_.et - k_.pt) / 1000.0);
                double eV = std::hypot(k_.ex - k_.px, k_.ey - k_.py);
                double spd02 = avgSpd(soft.data(), 2);
                double spdRest = (soft.size() > 2) ? avgSpd(soft.data() + 2, soft.size() - 2) : 0.0;
                bool growing = (spdRest > 0 && spd02 > 1.5 * spdRest) || (eV > 0.6 * soft[0].len && eV / RV > 1.5 * 1.25 * sumL / sumD);
                if ((nowMs - soft.back().t0) / 1000.0 >= 0.45 &&
                    sumD / soft.size() <= 0.36 &&
                    sumL / sumD >= 40.0 && sumL / sumD < 780.0 &&
                    spd02 < 780.0 && evenness(soft.data(), 3) >= 0.3 &&
                    lV < 1.1 * sumL / soft.size() && !growing) {
                    res.kind = 2;
                }
            }
            return res;
        }

    private:
        bool checkCircleFast(double nowMs) const {
            return ring_.size() >= 10 && (nowMs - ring_.front().t >= 180.0);
        }
        struct Stroke { double len, dur, path, ux, uy, t0, t, mx, my; };
        struct Cur { double px, py, pt, ex, ey, et, path, pathE; };
        std::vector<Stroke> S_;
        std::deque<HistPt> ring_;
        bool hasL_ = false;
        HistPt L_{};
        Cur k_{};
    };

    struct GaitFact {
        double stride = 60.0;
        double mid[4] = {};
        double air[72] = {};
        double airAt(double p) const {
            int idx = static_cast<int>(std::floor((p - std::floor(p)) * 72.0)) % 72;
            if (idx < 0) idx += 72;
            return air[idx];
        }
    };

    void initFacts() {
        const auto& clips = CatClips::instance();
        // Build blend field index map
        int bi = 0;
        for (int i = 0; i < CatPose::TOTAL_FIELDS; ++i) {
            if (CatPose::isExcludedFromBlend(i)) continue;
            blendMap_[bi] = i;
            blendIsAngle_[bi] = CatPose::isAngleField(i);
            blendIsTail_[bi] = (CatPose::partGroup(i) == 4);
            if (i == 3) rootYawBlendIdx_ = bi;
            ++bi;
        }

        // sitAt
        CatPose sit0 = clips.eval(ClipId::Sit, 0.0);
        double bestErr = 1e9;
        sitAt_ = 0.0;
        for (int w = 0; w <= 80; ++w) {
            double t = 0.6 * w / 80.0;
            CatPose p = clips.eval(ClipId::LieDown, t);
            double e = (p.pelvis.x - sit0.pelvis.x) * (p.pelvis.x - sit0.pelvis.x) +
                       (p.pelvis.y - sit0.pelvis.y) * (p.pelvis.y - sit0.pelvis.y) +
                       (p.pelvis.z - sit0.pelvis.z) * (p.pelvis.z - sit0.pelvis.z) +
                       (p.chest.x - sit0.chest.x) * (p.chest.x - sit0.chest.x) +
                       (p.chest.y - sit0.chest.y) * (p.chest.y - sit0.chest.y) +
                       (p.chest.z - sit0.chest.z) * (p.chest.z - sit0.chest.z) +
                       (p.head.x - sit0.head.x) * (p.head.x - sit0.head.x) +
                       (p.head.y - sit0.head.y) * (p.head.y - sit0.head.y) +
                       (p.head.z - sit0.head.z) * (p.head.z - sit0.head.z);
            if (e < bestErr) { bestErr = e; sitAt_ = t; }
        }
        // riseAt
        CatPose idle0 = clips.eval(ClipId::Idle, 0.0);
        riseAt_ = 0.35;
        for (int g = 0; g <= 100; ++g) {
            if (clips.eval(ClipId::Wake, g / 100.0).pelvis.y > 0.8 * idle0.pelvis.y) {
                riseAt_ = g / 100.0;
                break;
            }
        }
        // walk / run gait facts
        auto buildGait = [&](ClipId id, GaitFact& out) {
            out.stride = clips.meta(id).strideLength;
            double mn[4] = {1e9, 1e9, 1e9, 1e9}, mx[4] = {-1e9, -1e9, -1e9, -1e9};
            bool uq[72] = {};
            for (int k = 0; k < 72; ++k) {
                CatPose p = clips.eval(id, k / 72.0);
                double minY = 1e9;
                for (int i = 0; i < 4; ++i) {
                    minY = std::min(minY, p.leg(i).y);
                    mn[i] = std::min(mn[i], p.leg(i).z);
                    mx[i] = std::max(mx[i], p.leg(i).z);
                }
                uq[k] = (minY > 0.4);
            }
            for (int i = 0; i < 4; ++i) out.mid[i] = 0.5 * (mn[i] + mx[i]);
            for (int k = 0; k < 72; ++k) {
                if (!uq[k]) { out.air[k] = -1.0; continue; }
                int Pq = 0, wq = 0;
                while (Pq < 72 && uq[(k - Pq - 1 + 72) % 72]) ++Pq;
                while (wq < 72 && uq[(k + wq + 1) % 72]) ++wq;
                out.air[k] = (Pq + 0.5) / (Pq + wq + 1);
            }
        };
        buildGait(ClipId::Walk, gaitWalk_);
        buildGait(ClipId::Run, gaitRun_);

        oA_ = CatClips::REACH_Z + 1.8;
        hitAt_ = CatClips::PAW_HIT;
        double sp0 = clips.eval(ClipId::Loading, 0.0).spinner.phase;
        double sp1 = clips.eval(ClipId::Loading, 0.02).spinner.phase;
        spin0_ = sp0;
        spinRate_ = std::fmod(sp1 - sp0 + 1.0, 1.0) / 0.02 / clips.meta(ClipId::Loading).duration;
    }

    void packBlend(const CatPose& pose, double out[CatPose::BLEND_FIELDS]) const {
        double all[CatPose::TOTAL_FIELDS];
        pose.packAll(all);
        for (int i = 0; i < CatPose::BLEND_FIELDS; ++i) out[i] = all[blendMap_[i]];
    }

    void unpackBlend(const double in[CatPose::BLEND_FIELDS], CatPose& pose) const {
        double all[CatPose::TOTAL_FIELDS];
        pose.packAll(all);
        for (int i = 0; i < CatPose::BLEND_FIELDS; ++i) all[blendMap_[i]] = in[i];
        pose.unpackAll(all);
    }

    static std::pair<double, double> quinticHermite(double dur, double t) {
        double s = std::min(1.0, t / dur);
        double s3 = s * s * s, s4 = s3 * s, s5 = s4 * s;
        return {1.0 - 10.0 * s3 + 15.0 * s4 - 6.0 * s5, (s - 6.0 * s3 + 8.0 * s4 - 3.0 * s5) * dur};
    }

    void startBlend(double dur) { dq_ = {true, dur, 0.0, true}; }

    void switchState(ClipId next, double blendDur, double startT = 0.0) {
        if (isTrick(pA_.name) || pA_.name == ClipId::LieDown || pA_.name == ClipId::TailChase) {
            double S = Xq_[rootYawBlendIdx_];
            q_ = CatPose::wrap(q_ + S);
            g_ = CatPose::wrap(g_ + S);
            zq_[rootYawBlendIdx_] -= S;
            Xq_[rootYawBlendIdx_] = 0.0;
            V_ = 0.0;
        }
        pA_ = {};
        pA_.name = next;
        pA_.t = startT;
        startBlend(blendDur);
    }

    void startDash() {
        double dist = std::max(0.0, std::hypot(wq(RA_.x) - t_.x, Bq(RA_.y) - t_.z) - oA_);
        if (isClassicFollow()) {
            w_ = {true, 0.0, clamp(dist / 0.3, 500.0, 9000.0)};
            return;
        }
        double factor = followMultiplier();
        double curSpd = std::min(std::hypot(l_.x, l_.z), 900.0 * factor);
        w_ = {true, std::max(curSpd, 220.0 * factor), clamp(dist / 0.32, 650.0, 2600.0) * factor};
    }

    bool isClassicFollow() const { return followSpeed_ == kFollowSpeedClassic; }
    double followMultiplier() const {
        if (isClassicFollow()) return 1.0;
        return std::clamp(followSpeed_, kFollowSpeedMinPct, kFollowSpeedMaxPct) / 100.0;
    }

    void checkShake(double nowMs) {
        shakeRes_ = shake_.read(nowMs);
        if (shakeRes_.n >= 2) d_ = nowMs;
        if (shakeRes_.kind != 0) {
            if (pA_.name == ClipId::SpinFall || mA_.active || !hA_ || nowMs < DA_) return;
            if (shakeRes_.kind == 2 && (s_ || nowMs < n_ || pA_.name == ClipId::Purr360)) return;
            pendingTrick_ = (shakeRes_.kind == 1) ? ClipId::SpinFall : ClipId::Purr360;
            pendingSpinDir_ = (shakeRes_.kind == 1) ? shakeRes_.spinDir : 1.0;
            hA_ = false;
        }
    }

    void wakeUp(bool fast) {
        ClipId I = pA_.name;
        auto toIdle = [&](double dur) { switchState(ClipId::Idle, dur); nA_ = ClipId::Idle; WA_ = 0.0; };
        if (I == ClipId::Sit || I == ClipId::Loading || I == ClipId::Roll || (I == ClipId::LieDown && pA_.t < sitAt_ + 0.12)) {
            toIdle(0.17);
        } else if (I == ClipId::Purr360 || isFunClip(I)) {
            toIdle(0.14);
        } else if (I == ClipId::LieDown || I == ClipId::Sleep) {
            switchState(ClipId::Wake, I == ClipId::Sleep ? 0.05 : 0.12, fast ? 0.08 : 0.0);
            pA_.full = !fast;
        } else if (I == ClipId::Wake && fast && pA_.full) {
            if (pA_.t > riseAt_) toIdle(0.16);
            else pA_.full = false;
        }
    }

    void queuePaw(PawSide side) {
        if (pA_.name == ClipId::Purr360) switchState(ClipId::Idle, 0.12);
        if (isRestClip(pA_.name) || pA_.name == ClipId::Wake || pA_.name == ClipId::Loading || pA_.name == ClipId::Roll) {
            switchState(ClipId::Idle, 0.13); WA_ = 0.0; nA_ = ClipId::Idle;
        }
        if (!j_.active) {
            j_ = {}; j_.active = true; j_.side = side;
            xA_.clear();
            return;
        }
        if (xA_.size() < 3) xA_.push_back(side);
        else xA_[2] = side;
    }

    void enterRest(ClipId id) {
        zA_.reset();
        XA_ = (id == ClipId::Sleep) ? 2.2 : 1.0;
        switchState(id, id == ClipId::LieDown ? 0.16 : 0.32);
    }

    std::pair<double, double> pointerVel() const {
        const auto& h = RA_.hist;
        if (h.size() < 2) return {0.0, 0.0};
        double I = std::max(lV_, h.back().t);
        double E = I - 50.0;
        size_t S = h.size() - 1;
        while (S > 0 && h[S].t > E) --S;
        HistPt U = h[S];
        if (U.t < E && S + 1 < h.size()) {
            const auto& D = h[S + 1];
            double u = clamp((E - U.t) / std::max(1.0, D.t - U.t), 0.0, 1.0);
            U = (D.t - U.t > 120.0) ? D : HistPt{mix(U.x, D.x, u), mix(U.y, D.y, u), E};
        }
        const auto& m = h.back();
        return {(m.x - U.x) / 0.05, (m.y - U.y) / 0.05};
    }

    double pickRestYaw() const {
        double i = CatPose::wrap(q_);
        constexpr double I = -1.35, E = -0.5;
        auto penalty = [&](double D) {
            double sn = std::sin(D), cs = std::cos(D);
            double u = toScrX(wq(RA_.x) - oA_ * sn);
            double k = toScrY(Bq(RA_.y) - oA_ * cs);
            double px = std::max({0.0, 20.0 - u / GA_, u / GA_ - (PA_ / GA_ - 20.0)});
            // Avoid parking directly below the cursor facing straight North (cos < -0.35, |sin| < 0.75),
            // where the cat's 2.5D projected torso & head rise directly over the cursor hotspot.
            double northCover = std::max(0.0, (-cs - 0.35) / 0.65) *
                                std::max(0.0, (0.75 - std::fabs(sn)) / 0.75);
            return 0.06 * px + 18.0 * northCover + ((k > 60.0 * GA_ && k < Uq_) ? 0.0 : 50.0);
        };
        if (i > I && i < E && penalty(i) == 0.0) return i;
        double bestU = i, bestCost = 1e9;
        for (int D = -20; D <= 20; ++D) {
            double u = D * PI / 20.0;
            double cost = std::fabs(CatPose::wrap(u - i)) + 3.0 * std::fabs(CatPose::wrap(u - clamp(u, I + 0.25, E - 0.25))) + penalty(u);
            if (cost < bestCost) { bestCost = cost; bestU = u; }
        }
        return bestU;
    }

    void stepMove(double dt, Vec2 target, Vec2 vel) {
        double S = target.x - t_.x, U = target.z - t_.z;
        double m = std::hypot(S, U); if (m < 1e-6) m = 1e-6;
        double D = std::hypot(vel.x, vel.z * FQ);
        if (!P_ && L_ > 7.0 && D > 110.0 && eV_ == 0.0 && !Z_.active && m < 1.25 * oA_) P_ = true;
        if (P_ && (D < 70.0 || eV_ > 0.0 || m > 1.35 * oA_ || S * vel.x + U * vel.z > 0.3 * oA_ * std::hypot(vel.x, vel.z))) P_ = false;
        double u = mix(0.045, 0.115, ss(150.0, 420.0, D)) * (1.0 - eV_);
        double k = vel.x * u, f = vel.z * u;
        double v = std::hypot(k, f), BA = 1.6 * oA_;
        if (v > BA) { k *= BA / v; f *= BA / v; }
        double uA = S + k, AA = U + f;
        if (Z_.active) g_ = CatPose::wrap(g_ + clamp(CatPose::wrap(Z_.to - g_), -Z_.w * dt, Z_.w * dt));
        else if (P_) g_ = std::atan2(vel.x, vel.z);
        else if (eV_ < 0.3 && std::hypot(uA, AA) > mix(0.45, 0.2, ss(150.0, 420.0, D)) * oA_) g_ = std::atan2(uA, AA);

        double N = CatPose::wrap(g_ - q_);
        if (std::fabs(N) > 2.6 && r_ == 0.0) r_ = (std::sin(q_) > 0.0) ? -1.0 : 1.0;
        double sgnN = (N > 0.0) ? 1.0 : (N < 0.0 ? -1.0 : 0.0);
        if (std::fabs(N) > 2.4 && r_ != 0.0 && sgnN != r_) N += TAU * r_;
        else r_ = (std::fabs(N) > 0.6) ? sgnN : 0.0;

        constexpr double O = 21.0;
        double H = O * O * N - 2.0 * O * V_;
        V_ = clamp(V_ + H * dt, -17.0, 17.0);
        q_ = CatPose::wrap(q_ + V_ * dt);

        double aA = t_.x, MA = t_.z;
        if (Z_.active) {
            double x = target.x - oA_ * std::sin(q_) - t_.x;
            double gA = target.z - oA_ * std::cos(q_) - t_.z;
            double d = std::hypot(x, gA); if (d < 1e-9) d = 1.0;
            double TA = std::min(1.0, 700.0 * dt / d);
            t_.x += x * TA; t_.z += gA * TA;
        } else if (m > oA_) {
            double x = m - oA_, gA;
            if (w_.active) {
                if (isClassicFollow()) {
                    w_.max = std::max(w_.max, x / 0.35);
                    w_.v = std::min({w_.v + w_.max / 0.07 * dt, w_.max, x / 0.055 + 40.0});
                } else {
                    double factor = followMultiplier();
                    w_.max = std::min(2600.0 * factor, std::max(w_.max, x / 0.35 * factor));
                    w_.v = std::min({w_.v + std::max(w_.max / 0.09, 3600.0 * factor) * dt, w_.max, x / 0.065 + 60.0});
                }
                gA = std::max(0.0, x - w_.v * dt);
                if (gA < 5.0) w_.active = false;
            } else if (isClassicFollow()) {
                // v1.0.0 bounds the remaining gap, not velocity. Large flicks can jump by design.
                gA = std::min(x * std::exp(-dt / 0.026), 34.0);
            } else {
                // Smooth velocity-bounded chase scaled continuously by followMultiplier() (0.5x..3.0x)
                double factor = followMultiplier();
                double targetSpd = mix(720.0, 2400.0, ss(35.0, 380.0, x)) * factor;
                chaseV_ = std::min(targetSpd, chaseV_ + 6800.0 * factor * dt);
                double tau = clamp(0.028 / std::sqrt(factor), 0.015, 0.056);
                double wantStep = x * (1.0 - std::exp(-dt / tau));
                double maxStep = chaseV_ * dt;
                gA = std::max(0.0, x - std::min(wantStep, maxStep));
            }
            t_.x += S / m * (x - gA);
            t_.z += U / m * (x - gA);
        } else {
            w_.active = false;
            chaseV_ = std::max(720.0 * followMultiplier(), chaseV_ * std::exp(-dt / 0.08));
        }

        if (!Z_.active && !w_.active) {
            S = target.x - t_.x; U = target.z - t_.z;
            m = std::hypot(S, U); if (m < 1e-6) m = 1e-6;
            double x = std::sin(q_), gA = std::cos(q_);
            double TA = (m < 0.45 * oA_) ? 1.0 : ss(-0.1, 0.7, (S * x + U * gA) / m);
            double NA = S - oA_ * x, Cq = U - oA_ * gA;
            double K = std::hypot(NA, Cq);
            double denom = std::hypot(NA, Cq * FQ); if (denom < 1e-9) denom = 1.0;
            double sA = 200.0 * (K / denom) * TA * (1.0 - 0.92 * ss(260.0, 700.0, D)) * (m < oA_ + 0.5 ? 1.0 : 0.4) * (P_ ? 0.15 : 1.0);
            double dA = ss(4.0, 13.0, L_) * (1.0 - ss(95.0, 125.0, D));
            double proj = vel.x * x + vel.z * gA;
            double KA = (1.0 - 0.85 * dA * ss(4.0, 25.0, -proj)) * std::min(K * (1.0 - std::exp(-dt / 0.06)), sA * dt);
            if (K > 1e-6) { t_.x += NA / K * KA; t_.z += Cq / K * KA; }
            if (proj < -4.0) {
                L_ = std::min(60.0, L_ - proj * dt * std::hypot(x, gA * FQ));
                double Dq = vel.x * gA - vel.z * x;
                if ((std::fabs(Dq) > 0.3 * D) ? (L_ < 10.0) : (EA_ == 0.0)) {
                    EA_ = (std::fabs(Dq) > 0.3 * D) ? (Dq > 0.0 ? -1.0 : 1.0) : (x > 0.0 ? 1.0 : -1.0);
                }
                double bq = std::min(5.5 * dA * -proj, 430.0) * dt;
                t_.x += gA * bq * EA_;
                t_.z -= x * bq * EA_;
            } else {
                L_ = std::max(0.0, L_ - 40.0 * dt - std::max(0.0, proj) * dt);
                if (L_ == 0.0) EA_ = 0.0;
            }
        }
        l_.x = (t_.x - aA) / dt;
        l_.z = (t_.z - MA) / dt;
    }

    double matchGaitPhase(ClipId id) const {
        const auto& clips = CatClips::instance();
        double bestP = 0.0, bestErr = 1e9;
        double cs = std::cos(q_), sn = std::sin(q_);
        for (int m = 0; m < 24; ++m) {
            CatPose D = clips.eval(id, m / 24.0);
            double u = 0.0;
            for (int k = 0; k < 4; ++k) {
                if (!feet_[k].inited) return 0.0;
                double vx = feet_[k].x - t_.x, vz = feet_[k].z - t_.z;
                double uA = vx * sn + vz * cs;
                u += (uA - D.leg(k).z) * (uA - D.leg(k).z) + 2.0 * (feet_[k].y - D.leg(k).y) * (feet_[k].y - D.leg(k).y);
            }
            if (u < bestErr) { bestErr = u; bestP = m / 24.0; }
        }
        return bestP;
    }

    void applyPawOverlay(CatPose& pose, double dt) {
        const auto& clips = CatClips::instance();
        auto pawClip = [&]() {
            return (j_.side == PawSide::Left) ? ClipId::PawLeft : (j_.side == PawSide::Right ? ClipId::PawRight : ClipId::PawBoth);
        };
        double S = xA_.empty() ? 1.0 : 1.7;
        j_.t += dt / clips.meta(pawClip()).duration * (j_.t < hitAt_ ? S : S * 1.25);
        if (j_.t >= hitAt_ && !j_.hit) {
            j_.hit = true; j_.hasH = true; j_.hx = C_.x; j_.hz = C_.z;
        }
        if (!xA_.empty() && j_.hit && j_.t > hitAt_ + 0.08) {
            PawSide nxt = xA_.front();
            xA_.erase(xA_.begin());
            j_ = {}; j_.active = true; j_.side = nxt; j_.t = 0.1; j_.chained = true;
            startBlend(0.07);
        }
        if (j_.t >= 1.0) { j_.active = false; XA_ = 0.0; return; }

        ClipId cid = pawClip();
        CatPose m = clips.eval(cid, j_.t, q_);
        CatPose D = clips.eval(cid, 0.0, q_);
        int mask = (j_.side == PawSide::Left) ? 1 : (j_.side == PawSide::Right ? 2 : 3);
        double k = (nA_ == ClipId::Idle) ? 0.0 : 1.0;
        if (!j_.hasMv) { j_.mv = k; j_.hasMv = true; }
        else j_.mv += (k - j_.mv) * (1.0 - std::exp(-dt / 0.05));
        double f = (j_.chained ? 1.0 : ss(0.0, 0.1, j_.t)) * (1.0 - ss(0.76, 1.0, j_.t));
        double v = j_.mv;

        auto addDiff = [](double& dst, double mv, double dv, double w) { dst += (mv - dv) * w; };
        double wRoot = 1.0 - 0.6 * v, wPelv = 1.0 - 0.55 * v, wChest = 1.0 - 0.3 * v, wOth = 1.0 - 0.15 * v, wLeg = 1.0 - v;
        addDiff(pose.root.x, m.root.x, D.root.x, wRoot); addDiff(pose.root.y, m.root.y, D.root.y, wRoot);
        addDiff(pose.root.z, m.root.z, D.root.z, wRoot); addDiff(pose.root.yaw, m.root.yaw, D.root.yaw, wRoot);
        addDiff(pose.root.pitch, m.root.pitch, D.root.pitch, wRoot); addDiff(pose.root.roll, m.root.roll, D.root.roll, wRoot);
        addDiff(pose.root.pivotY, m.root.pivotY, D.root.pivotY, wRoot); addDiff(pose.root.squash, m.root.squash, D.root.squash, wRoot);
        addDiff(pose.pelvis.x, m.pelvis.x, D.pelvis.x, wPelv); addDiff(pose.pelvis.y, m.pelvis.y, D.pelvis.y, wPelv);
        addDiff(pose.pelvis.z, m.pelvis.z, D.pelvis.z, wPelv); addDiff(pose.pelvis.roll, m.pelvis.roll, D.pelvis.roll, wPelv);
        addDiff(pose.chest.x, m.chest.x, D.chest.x, wChest); addDiff(pose.chest.y, m.chest.y, D.chest.y, wChest);
        addDiff(pose.chest.z, m.chest.z, D.chest.z, wChest); addDiff(pose.chest.roll, m.chest.roll, D.chest.roll, wChest);
        addDiff(pose.head.x, m.head.x, D.head.x, wOth); addDiff(pose.head.y, m.head.y, D.head.y, wOth);
        addDiff(pose.head.z, m.head.z, D.head.z, wOth); addDiff(pose.head.yaw, m.head.yaw, D.head.yaw, wOth);
        addDiff(pose.head.pitch, m.head.pitch, D.head.pitch, wOth); addDiff(pose.head.roll, m.head.roll, D.head.roll, wOth);
        addDiff(pose.earL.pitch, m.earL.pitch, D.earL.pitch, wOth); addDiff(pose.earL.splay, m.earL.splay, D.earL.splay, wOth);
        addDiff(pose.earR.pitch, m.earR.pitch, D.earR.pitch, wOth); addDiff(pose.earR.splay, m.earR.splay, D.earR.splay, wOth);
        addDiff(pose.tail.lift, m.tail.lift, D.tail.lift, wOth); addDiff(pose.tail.side, m.tail.side, D.tail.side, wOth);
        addDiff(pose.tail.curlUp, m.tail.curlUp, D.tail.curlUp, wOth); addDiff(pose.tail.curlSide, m.tail.curlSide, D.tail.curlSide, wOth);
        addDiff(pose.tail.wave, m.tail.wave, D.tail.wave, wOth); addDiff(pose.tail.phase, m.tail.phase, D.tail.phase, wOth);
        addDiff(pose.tail.ground, m.tail.ground, D.tail.ground, wOth);
        addDiff(pose.eyes.open, m.eyes.open, D.eyes.open, wOth); addDiff(pose.eyes.lookX, m.eyes.lookX, D.eyes.lookX, wOth);
        addDiff(pose.eyes.lookY, m.eyes.lookY, D.eyes.lookY, wOth); addDiff(pose.eyes.happy, m.eyes.happy, D.eyes.happy, wOth);
        addDiff(pose.eyes.dizzy, m.eyes.dizzy, D.eyes.dizzy, wOth); addDiff(pose.eyes.phase, m.eyes.phase, D.eyes.phase, wOth);
        addDiff(pose.mouth.open, m.mouth.open, D.mouth.open, wOth);
        addDiff(pose.fx.impactL, m.fx.impactL, D.fx.impactL, 1.0);
        addDiff(pose.fx.impactR, m.fx.impactR, D.fx.impactR, 1.0);
        for (int i = 0; i < 4; ++i) {
            auto& dl = pose.leg(i);
            const auto& ml = m.leg(i);
            const auto& d0 = D.leg(i);
            if ((mask >> i) & 1) {
                dl.x = mix(dl.x, ml.x, f); dl.y = mix(dl.y, ml.y, f);
                dl.z = mix(dl.z, ml.z, f); dl.curl = mix(dl.curl, ml.curl, f);
            } else {
                addDiff(dl.x, ml.x, d0.x, wLeg); addDiff(dl.y, ml.y, d0.y, wLeg);
                addDiff(dl.z, ml.z, d0.z, wLeg); addDiff(dl.curl, ml.curl, d0.curl, wLeg);
            }
        }
    }

    void applySecondarySprings(CatPose& i, double dt, Vec2 E, double S, double U) {
        ClipId D = pA_.name;
        bool u = (D == ClipId::Idle && !kA_);
        AV_.w += ((u ? 1.0 : (D == ClipId::Sit || D == ClipId::Loading ? 0.25 : 0.0)) - AV_.w) * (1.0 - std::exp(-dt / 0.09));
        double f = dt * 0.25;
        for (int s = 0; s < 4; ++s) {
            EV_.vx += (l_.x - EV_.vx) * (1.0 - std::exp(-f / 0.03));
            EV_.vz += (l_.z - EV_.vz) * (1.0 - std::exp(-f / 0.03));
            EV_.ax += ((EV_.vx - EV_.tx) * 300.0 - EV_.ax * 17.0) * f;
            EV_.az += ((EV_.vz - EV_.tz) * 300.0 - EV_.az * 17.0) * f;
            EV_.tx += EV_.ax * f;
            EV_.tz += EV_.az * f;
            mV_.v += ((clamp(V_, -9.0, 9.0) * 0.075 - mV_.x) * 210.0 - mV_.v * 13.0) * f;
            mV_.x += mV_.v * f;
        }
        if (kA_) return;
        double v = std::cos(q_), BA = std::sin(q_);
        double uA = EV_.tx - EV_.vx, AA = EV_.tz - EV_.vz;
        double N = AV_.w;
        double O = softSat((uA * BA + AA * v) * 0.02, 6.0) * N;
        double H = softSat((uA * v - AA * BA) * 0.016, 4.0) * N;
        i.pelvis.z += O * 0.4; i.chest.z += O * 0.8; i.head.z += O * 1.35;
        i.head.y -= std::fabs(O) * 0.3; i.chest.y -= std::fabs(O) * 0.15;
        i.head.pitch += O * 0.022;
        i.pelvis.x += H * 0.3; i.chest.x += H * 0.6; i.head.x += H * 1.1;
        i.head.roll -= H * 0.02;
        i.earL.pitch += std::max(0.0, -O) * 0.02;
        i.earR.pitch += std::max(0.0, -O) * 0.02;
        double aA = softSat(mV_.x, 0.75) * N;
        i.tail.side -= aA * 0.6;
        i.tail.curlSide -= aA * 1.5;
        i.tail.curlUp += softSat(O * 0.05, 0.3);

        double MA = S + E.x * 0.12 - t_.x;
        double x = U + E.z * 0.12 - t_.z;
        double gA = std::hypot(MA, x);
        double TA = 0.0, NA = 0.0, Cq = 0.0;
        if (u && gA > 0.5 * oA_) {
            double sA = CatPose::wrap(std::atan2(MA, x) - q_);
            TA = clamp(sA, -0.85, 0.85) * (std::fabs(sA) > 2.6 ? 0.3 : 1.0);
            NA = clamp(sA * 1.4, -1.0, 1.0);
            Cq = -clamp((oA_ - gA) / oA_, 0.0, 0.6) - 0.35 * (j_.active ? 1.0 : 0.0);
        }
        double K = 1.0 - std::exp(-dt / 0.055);
        AV_.yaw += (TA * 0.8 - AV_.yaw) * K;
        AV_.ex += (NA - AV_.ex) * K;
        AV_.ey += (Cq - AV_.ey) * K;
        i.head.yaw += AV_.yaw * N;
        i.head.roll -= AV_.yaw * 0.12 * N;
        i.eyes.lookX = clamp(i.eyes.lookX + AV_.ex * N, -1.0, 1.0);
        i.eyes.lookY = clamp(i.eyes.lookY + AV_.ey * N, -1.0, 1.0);
    }

    void applyFootPinning(CatPose& pose, double dt, ClipId E, int pawMask, double hopY) {
        pendingFootprintCount_ = 0;
        const auto& clips = CatClips::instance();
        double m = q_ + pose.root.yaw;
        double D = std::cos(m), u = std::sin(m);
        double k = t_.x + pose.root.x, f = t_.z + pose.root.z;
        bool v = (E == ClipId::Idle || E == ClipId::Sit || E == ClipId::Loading);
        bool BA = (hopY > 1.2 || !v);
        int activeSteps = 0;
        for (int i = 0; i < 4; ++i) if (feet_[i].inited && feet_[i].stepping) ++activeSteps;
        bool AA = (rq_ < 14.0 && std::fabs(V_) < 0.6);
        double N = std::hypot(l_.x, l_.z * FQ) + std::fabs(V_) * 20.0;
        double O = clamp(0.17 - N * 2e-4, 0.09, 0.17);
        bool movingForPrint = !kA_ && v && (nA_ == ClipId::Walk || nA_ == ClipId::Run) && rq_ > 28.0 && !w_.active;
        double screenHeading = std::atan2(u, -D * DV);

        auto tryEmitFootprint = [&](int idx, double gx, double gz) {
            if (!movingForPrint || pendingFootprintCount_ >= 4) return;
            double sx = toScrX(gx);
            double sy = toScrY(gz);
            double minGap = 24.0 * GA_;
            if (hasLastPrint_) {
                if ((lV_ - lastPrintMs_) < 115.0) return;
                if (std::hypot(sx - lastPrintX_, sy - lastPrintY_) < minGap) return;
            }
            hasLastPrint_ = true;
            lastPrintX_ = sx;
            lastPrintY_ = sy;
            lastPrintMs_ = lV_;
            pendingFootprints_[pendingFootprintCount_++] = {sx, sy, screenHeading, GA_, idx < 2};
        };

        struct Cand { double err; int idx; };
        std::vector<Cand> H;
        for (int idx = 0; idx < 4; ++idx) {
            const auto& NA = pose.leg(idx);
            double Cq = k + NA.x * D + NA.z * u;
            double K = f - NA.x * u + NA.z * D;
            auto& sA = feet_[idx];
            if (!sA.inited) {
                sA = {}; sA.inited = true; sA.x = Cq; sA.z = K; sA.y = NA.y; sA.down = true;
            }
            bool wasDown = sA.down;
            sA.bx = Cq; sA.bz = K; sA.curl = NA.curl; sA.by = NA.y;
            bool isPaw = ((pawMask >> idx) & 1) != 0;
            if (BA || NA.y > 0.9 || isPaw) {
                sA.stepping = false; sA.down = false;
                double dec = std::exp(-dt / (isPaw ? 0.03 : (BA ? 0.05 : 0.04)));
                sA.rx *= dec; sA.rz *= dec; sA.h *= dec;
            } else if (sA.stepping) {
                auto& st = sA.step;
                st.u = std::min(1.0, st.u + dt / st.dur);
                double KA = ss(0.0, 1.0, st.u);
                double Dq = st.hasTarget ? (1.0 - ss(0.35, 0.7, st.u)) : 1.0;
                double bq = Cq + clamp(l_.x * st.dur * 0.6, -14.0, 14.0);
                double QV = K + clamp(l_.z * st.dur * 0.6, -14.0, 14.0);
                if (!st.hasTarget || Dq == 1.0) { st.tx = bq; st.tz = QV; st.hasTarget = true; }
                else { st.tx = mix(st.tx, bq, Dq); st.tz = mix(st.tz, QV, Dq); }
                sA.rx = mix(st.x, st.tx, KA) - Cq;
                sA.rz = mix(st.z, st.tz, KA) - K;
                sA.h = st.h * std::sin(PI * st.u);
                sA.curl = std::max(sA.curl, 0.5 * std::sin(PI * st.u));
                if (st.u >= 1.0) {
                    sA.stepping = false; sA.down = true; sA.h = 0.0;
                    tryEmitFootprint(idx, Cq + sA.rx, K + sA.rz);
                }
            } else {
                if (sA.down) { sA.rx = sA.x - Cq; sA.rz = sA.z - K; }
                else {
                    sA.down = true;
                    if (!wasDown) tryEmitFootprint(idx, Cq + sA.rx, K + sA.rz);
                }
                sA.h *= std::exp(-dt / 0.03);
                if (vq_ > 0.0 && nA_ != ClipId::Idle) {
                    double dec = std::exp(-dt / 0.05 * vq_);
                    sA.rx *= dec; sA.rz *= dec;
                }
                H.push_back({std::hypot(sA.rx, sA.rz * FQ), idx});
            }
        }
        std::sort(H.begin(), H.end(), [](const Cand& a, const Cand& b) { return a.err > b.err; });
        static constexpr int pairLeg[4] = {1, 0, 3, 2};
        double MA = (AA && nA_ == ClipId::Idle) ? 2.2 : 9.0;
        double x = 17.0 * (nA_ == ClipId::Run ? 1.4 : 1.0);
        int gA = activeSteps;
        for (const auto& c : H) {
            if (c.err > x || (c.err > MA && gA < 2 && !feet_[pairLeg[c.idx]].stepping)) {
                auto& sA = feet_[c.idx];
                sA.stepping = true;
                sA.step = {0.0, c.err > x ? O * 0.75 : O, sA.x, sA.z, 0.0, 0.0, clamp(3.0 + c.err * 0.35, 3.0, 9.0), false};
                ++gA;
            }
        }

        int pawCount = ((pawMask & 1) ? 1 : 0) + ((pawMask & 2) ? 1 : 0);
        for (int idx = 0; idx < 4; ++idx) {
            auto& NA = feet_[idx];
            auto& Cq = pose.leg(idx);
            double K = NA.bx + NA.rx, sA = NA.bz + NA.rz;
            bool isPaw = ((pawMask >> idx) & 1) != 0;
            if (mA_.active && !j_.active && isPaw) {
                double Dq = std::cos(q_), bq = std::sin(q_), QV = mA_.g;
                double hV = C_.x - (t_.x + oA_ * bq), Yq = C_.z - (t_.z + oA_ * Dq);
                double CA = std::hypot(hV, Yq);
                if (CA > 26.0) { hV *= 26.0 / CA; Yq *= 26.0 / CA; }
                mA_.x = t_.x + oA_ * bq + hV;
                mA_.z = t_.z + oA_ * Dq + Yq;
                K += hV * QV; sA += Yq * QV;
                pose.chest.x += (hV * Dq - Yq * bq) * 0.15 * QV;
                pose.chest.z += (hV * bq + Yq * Dq) * 0.15 * QV;
            } else if (isPaw && j_.active) {
                ClipId cid = (j_.side == PawSide::Left) ? ClipId::PawLeft : (j_.side == PawSide::Right ? ClipId::PawRight : ClipId::PawBoth);
                CatPose hitPose = clips.eval(cid, hitAt_, q_);
                double qvx = (pawCount > 1) ? 0.0 : hitPose.leg(idx).x;
                double qvz = hitPose.leg(idx).z;
                double hV = 0.25 / std::max(1, pawCount);
                double Yq = ss(0.12, hitAt_, j_.t) * (1.0 - ss(0.56, 0.86, j_.t));
                double CA = std::cos(q_), sq = std::sin(q_);
                double Vq = qvz + 1.8;
                double Mq = j_.hit ? j_.hx : C_.x;
                double Jq = j_.hit ? j_.hz : C_.z;
                double sV = Mq - (t_.x + qvx * CA + Vq * sq);
                double CV = Jq - (t_.z - qvx * sq + Vq * CA);
                double cV = std::hypot(sV, CV);
                if (cV > 26.0) { sV *= 26.0 / cV; CV *= 26.0 / cV; }
                j_.cx = sV * Yq; j_.cz = CV * Yq;
                K += j_.cx; sA += j_.cz;
                pose.chest.x += (j_.cx * CA - j_.cz * sq) * hV;
                pose.chest.z += (j_.cx * sq + j_.cz * CA) * hV;
            }
            NA.x = K; NA.z = sA; NA.y = Cq.y + NA.h;
            double dx = K - k, dz = sA - f;
            Cq.x = dx * D - dz * u;
            Cq.z = dx * u + dz * D;
            Cq.y = NA.y;
            Cq.curl = NA.curl;
        }
    }

    // Facts computed at construction
    double sitAt_ = 0.0, riseAt_ = 0.35, oA_ = 41.8, hitAt_ = 0.4, spinRate_ = 1.0, spin0_ = 0.0;
    GaitFact gaitWalk_, gaitRun_;
    int blendMap_[CatPose::BLEND_FIELDS]{};
    bool blendIsAngle_[CatPose::BLEND_FIELDS]{};
    bool blendIsTail_[CatPose::BLEND_FIELDS]{};
    int rootYawBlendIdx_ = 3;

    // Config & bounds
    double GA_ = 1.0;
    bool kA_ = false;
    double PA_ = 1e30, Uq_ = 1e30;

    // Pointer & shake state
    struct { double x = 0, y = 0, t = 0; bool hasT = false, seen = false; std::vector<HistPt> hist; } RA_;
    ShakeDetector shake_;
    ShakeResult shakeRes_;
    double lV_ = 0.0, eV_ = 0.0, MV_ = 0.0, M_ = 0.0;
    bool hA_ = true, s_ = false;
    double d_ = -1e9, DA_ = -1e9, n_ = -1e9;
    std::optional<ClipId> pendingTrick_;
    double pendingSpinDir_ = 1.0;

    // Root motion
    Vec2 t_{0, 0}, l_{0, 0}, C_{0, 0};
    double q_ = HA, V_ = 0.0, r_ = 0.0, g_ = HA;
    struct { bool active = false; double v = 0, max = 0; } w_;
    int followSpeed_ = kFollowSpeedDefault;
    double chaseV_ = 720.0;
    double L_ = 0.0, EA_ = 0.0;
    bool P_ = false;
    struct { bool active = false; double to = 0, w = 0; } Z_;
    struct { bool active = false; double px = 0, py = 0, x = 0, z = 0; } IA_;
    std::optional<ClipId> zA_;

    // Animation state machine
    double rq_ = 0.0, WA_ = 0.0, vA_ = 0.0, jq_ = 0.0, YA_ = 0.0, vq_ = 0.0, hq_ = 0.0, oq_ = 0.0, XA_ = 0.0, FA_ = 0.0;
    ClipId nA_ = ClipId::Idle;
    struct { double x = 0, y = 0; } Sq_{0, 0};
    struct { ClipId name = ClipId::Idle; double t = 0, hx = 0, hz = 0, len = 40, farTime = 0, v = 0, sum = 0, spinDir = 1.0; bool hasH = false, full = false; } pA_;
    bool mq_ = false;
    double qV_ = 0.0, uq_ = 0.0, yV_ = 0.0;

    // Playful animation state & cooldowns (zero heap allocation, ~120 bytes total)
    bool funAnims_ = true;
    bool edgePerch_ = false;
    bool idlePlayToggle_ = false;
    int wallEdge_ = 0, wallStretchSide_ = -1, lastWallSide_ = 0;
    bool wallStretchedThisVisit_ = false;
    double wallHoldDur_ = 0.0, wallStartX_ = 0.0, nextWallStretchMs_ = -1e9;
    double perchW_ = 0.0, perchClock_ = 0.0;
    double runDur_ = 0.0, calmStillDur_ = 0.0;
    double startleT_ = 0.0, clipPopT_ = 0.0, clipDeliverT_ = 0.0;
    double clipNoteAlpha_ = 0.0, clipTossT_ = 0.0;
    bool hasPrevPtr_ = false;
    double prevPtrX_ = 0.0, prevPtrY_ = 0.0, prevHeadDist_ = 1e9, headAimHold_ = 0.0;
    double pounceArmedUntil_ = -1e9;
    double clickTimes_[3]{0.0, 0.0, 0.0};
    int clickIdx_ = 0;
    double clipCarryUntil_ = -1e9;
    double nextTripleMeowMs_ = -1e9, nextWakeMeowMs_ = -1e9;
    double nextPounceMs_ = -1e9, nextBigStretchMs_ = -1e9, nextHeadShakeMs_ = -1e9;
    double nextIdlePlayMs_ = -1e9, nextStartleMs_ = -1e9, nextClipPopMs_ = -1e9, nextClipPasteMs_ = -1e9;

    struct { bool active = false; PawSide side = PawSide::Left; double t = 0, hx = 0, hz = 0, mv = 0, cx = 0, cz = 0; bool hit = false, hasH = false, hasMv = false, chained = false; } j_;
    std::vector<PawSide> xA_, eA_;
    bool hasQueuedDashPress_ = false;
    struct { bool active = false; double t = 0, clock = 0, loud = 1, to = 1; } tq_;
    struct { bool active = false, on = false, tug = false; double g = 0, tugW = 0, h = 0, dy = 0, off = 0, t = 0, until = 1e30, x = 0, z = 0; } mA_;
    struct { double d = 0, dir = 1, rate = 0, until = -1e9, demo = -1e9; } bA_;

    // Pose transition blender
    std::array<double, CatPose::BLEND_FIELDS> Xq_{}, zq_{}, Nq_{}, Zq_{}, Aq_{};
    struct { bool active = false; double dur = 0.16, t = 0; bool fresh = false; } dq_;
    double Lq_ = 1.0 / 60.0, nV_ = 0.0, SV_ = 0.0;

    // Secondary springs & gaze
    struct { double vx = 0, vz = 0, tx = 0, tz = 0, ax = 0, az = 0; } EV_;
    struct { double x = 0, v = 0; } mV_;
    struct { double yaw = 0, ex = 0, ey = 0, w = 1; } AV_;

    // Foot IK pinning
    struct FootStep { double u = 0, dur = 0.15, x = 0, z = 0, tx = 0, tz = 0, h = 0; bool hasTarget = false; };
    struct Foot { bool inited = false, down = true, stepping = false; double x = 0, z = 0, y = 0, bx = 0, bz = 0, by = 0, rx = 0, rz = 0, h = 0, curl = 0; FootStep step; };
    Foot feet_[4]{};
    std::array<FootprintOut, 4> pendingFootprints_{};
    int pendingFootprintCount_ = 0;
    bool hasLastPrint_ = false;
    double lastPrintX_ = 0.0, lastPrintY_ = 0.0, lastPrintMs_ = -1e9;

    FrameOut lastOut_{};
    bool hasLastOut_ = false;
};

} // namespace cat
