#pragma once
#include "cat_look.h"

#include "canvas2d.h"
#include <array>
#include <cmath>
#include <vector>

namespace cat {

// Exact port of Resources/yarn.js: 3D rotating golden yarn ball with 15-segment trailing string.
class YarnBall {
public:
    static constexpr double ELEV = 22.0 * DEG;
    static constexpr double SE = 0.3746065934159120; // sin(22 deg)
    static constexpr double CE = 0.9271838545667874; // cos(22 deg)

    struct TailNode {
        double x = 0, z = 0;
    };

    double x = 0, z = 0, y = 0;
    double vx = 0, vz = 0, vy = 0;
    double r = 20.0;
    std::array<double, 9> m{0.8, 0.36, 0.48, -0.6, 0.48, 0.64, 0.0, -0.8, 0.6};
    std::vector<TailNode> tail;

    double bx0 = 0, bx1 = 1, bz0 = 0, bz1 = 1;
    bool inited = false;

    YarnBall() {
        // Precompute 3-axis wrapped yarn strand arcs on unit sphere
        for (int E = 0; E < 3; ++E) {
            for (int S : {1, -1}) {
                for (int U = -2; U <= 2; ++U) {
                    int mAxis = (E + 1) % 3;
                    int oAxis = 3 - E - mAxis;
                    double D = U * 0.27;
                    double u = std::sqrt(1.0 - D * D);
                    std::vector<std::array<double, 3>> curve;
                    for (int f = -9; f <= 9; ++f) {
                        double v = (f / 9.0) * 0.86;
                        std::array<double, 3> pt{0, 0, 0};
                        pt[mAxis] = D;
                        pt[E] = S * u * std::cos(v);
                        pt[oAxis] = u * std::sin(v);
                        if (std::fabs(pt[E]) >= std::max(std::fabs(pt[mAxis]), std::fabs(pt[oAxis])) - 0.03) {
                            curve.push_back(pt);
                        }
                    }
                    if (curve.size() > 1) strands_.push_back(std::move(curve));
                }
            }
        }
    }

    void setBounds(double x0, double w, double y0, double h, double scale, bool reset) {
        r = 17.0 * scale;
        if (reset) {
            inited = false;
            tail.clear();
            vx = vz = vy = y = 0;
            m = {0.8, 0.36, 0.48, -0.6, 0.48, 0.64, 0.0, -0.8, 0.6};
        }
        double k = r + 8.0;
        bx0 = x0 + k;
        bx1 = x0 + w - k - r * 0.4;
        bz0 = (y0 + k * 1.2) / SE;
        bz1 = (h - r * 0.6) / SE;
        if (!inited) {
            inited = true;
            x = x0 + w * (w < 560.0 ? 0.8 : 0.74);
            z = (y0 + (h - y0) * (w < 560.0 ? 0.88 : 0.78)) / SE;
            tail.resize(15);
            for (int f = 0; f < 15; ++f) {
                tail[f] = TailNode{x + r * 0.2 + f * r * 0.2, z + r * 0.5 + std::sin(f * 0.62) * r * 0.42};
            }
        }
        x = std::clamp(x, bx0, bx1);
        z = std::clamp(z, bz0, bz1);
    }

    void beginAt(double px, double py, double viewW, double viewH, double scale) {
        setBounds(0.0, viewW, 0.0, viewH, scale, true);
        x = px;
        z = (py + r * CE) / SE;
        for (size_t i = 0; i < tail.size(); ++i) {
            tail[i].x = px + static_cast<double>(i) * r * 0.2;
            tail[i].z = z + std::sin(static_cast<double>(i) * 0.62) * r * 0.42;
        }
    }

    void carry(double nx, double nz, double dt) {
        double dx = nx - x;
        double dz = nz - z;
        double u = 1.0 - std::exp(-dt / 0.06);
        double inv = 1.0 / std::max(dt, 0.004);
        x = nx;
        z = nz;
        y = vy = 0.0;
        rollMatrix(dx, dz);
        vx += (dx * inv - vx) * u;
        vz += (dz * inv - vz) * u;
    }

    void releaseVelocity() {
        double spd = std::hypot(vx, vz);
        double factor = (spd < 60.0) ? 0.0 : std::min(1.0, 1100.0 / spd);
        vx *= factor;
        vz *= factor;
    }

    void step(double dt, bool held) {
        double spd = held ? 0.0 : std::hypot(vx, vz);
        double pull = 1.0 - std::exp(-dt / 0.09);
        if (!held) {
            double ox = (x < bx0) ? (bx0 - x) : (x > bx1 ? (bx1 - x) : 0.0);
            if (ox != 0.0) { x += (std::fabs(ox) < 0.5 ? ox : ox * pull); vx = 0.0; }
            double oz = (z < bz0) ? (bz0 - z) : (z > bz1 ? (bz1 - z) : 0.0);
            if (oz != 0.0) { z += (std::fabs(oz) < 0.5 ? oz : oz * pull); vz = 0.0; }
        }
        if (spd > 0.0) {
            double nf = std::max(0.0, spd * std::exp(-1.05 * dt) - 46.0 * dt);
            double sc = nf / spd;
            vx *= sc;
            vz *= sc;
            double dx = vx * dt;
            double dz = vz * dt;
            x += dx;
            z += dz;
            rollMatrix(dx, dz);
            if (x < bx0 && vx < 0.0) { x = bx0; vx = std::fabs(vx) * 0.72; }
            if (x > bx1 && vx > 0.0) { x = bx1; vx = -std::fabs(vx) * 0.72; }
            if (z < bz0 && vz < 0.0) { z = bz0; vz = std::fabs(vz) * 0.72; }
            if (z > bz1 && vz > 0.0) { z = bz1; vz = -std::fabs(vz) * 0.72; }
        }
        if (y > 0.0 || vy > 0.0) {
            vy -= 1500.0 * dt;
            y += vy * dt;
            if (y <= 0.0) {
                y = 0.0;
                vy = (vy < -90.0) ? -vy * 0.42 : 0.0;
            }
        }
        double px = x, pz = z, seg = r * 0.55;
        for (size_t f = 0; f < tail.size(); ++f) {
            double dx = tail[f].x - px;
            double dz = tail[f].z - pz;
            double dist = std::hypot(dx, dz);
            if (dist < 1e-6) dist = 1.0;
            if (dist > seg) {
                double nx = dx / dist, nz = dz / dist;
                double wobble = std::min(dist - seg, seg) * 0.5 * std::sin(static_cast<double>(f) * 0.75);
                tail[f].x = px + nx * seg - nz * wobble;
                tail[f].z = pz + nz * seg + nx * wobble;
            }
            px = tail[f].x;
            pz = tail[f].z;
            seg = r * 0.24;
        }
    }

    void draw(Canvas2D& ctx) const {
        double cx = x;
        double cy = z * SE - (y + r) * CE;
        ctx.save();

        // Soft ground shadow (6 concentric alpha-0.03 ellipses)
        double shX = x + r * 0.5 + y * 0.34;
        double shY = z * SE + r * 0.1 + y * 0.08;
        ctx.setFillStyle(RGBA::fromFloatAlpha(0, 0, 0, 0.03));
        for (int d = 0; d < 6; ++d) {
            double rad = r * (1.22 - d * 0.12);
            ctx.beginPath();
            ctx.ellipse(shX, shY, rad, rad * SE, 0.0, 0.0, TAU);
            ctx.fill();
        }

        // Tail spline points
        std::vector<std::pair<double, double>> pts;
        pts.reserve(tail.size() + 1);
        pts.push_back({x, z * SE - 2.0});
        for (const auto& t : tail) pts.push_back({t.x, t.z * SE - 1.5});

        auto traceTail = [&]() {
            ctx.beginPath();
            ctx.moveTo(pts[0].first, pts[0].second);
            for (size_t i = 1; i + 1 < pts.size(); ++i) {
                ctx.quadraticCurveTo(pts[i].first, pts[i].second,
                                     0.5 * (pts[i].first + pts[i + 1].first),
                                     0.5 * (pts[i].second + pts[i + 1].second));
            }
            ctx.lineTo(pts.back().first, pts.back().second);
        };

        // White sticker outline for tail and ball
        traceTail();
        ctx.setStrokeStyle(RGBA::fromHex(0xF6F6F3));
        ctx.setLineWidth(r * 0.135 + 5.0);
        ctx.stroke();

        ctx.beginPath();
        ctx.arc(cx, cy, r + 3.4, 0.0, TAU);
        ctx.setFillStyle(RGBA::fromHex(0xF6F6F3));
        ctx.fill();

        // Golden tail
        traceTail();
        ctx.setStrokeStyle(RGBA::fromHex(g_look.yarn));
        ctx.setLineWidth(r * 0.135);
        ctx.stroke();

        // Golden ball clipped for strands
        ctx.beginPath();
        ctx.arc(cx, cy, r, 0.0, TAU);
        ctx.setFillStyle(RGBA::fromHex(g_look.yarn));
        ctx.fill();
        ctx.clip();

        // 3D rotated yarn strand lines
        ctx.setStrokeStyle((g_look.yarn == 0xE9B53A ? RGBA::fromHex(0xB98717) : shade(RGBA::fromHex(g_look.yarn), -0.25)));
        ctx.setLineWidth(std::max(1.3, r * 0.085));
        ctx.beginPath();
        for (const auto& curve : strands_) {
            bool pen = false;
            for (const auto& pt : curve) {
                double rx = m[0] * pt[0] + m[1] * pt[1] + m[2] * pt[2];
                double ry = m[3] * pt[0] + m[4] * pt[1] + m[5] * pt[2];
                double rz = m[6] * pt[0] + m[7] * pt[1] + m[8] * pt[2];
                if (rz * CE + ry * SE < 0.0) {
                    pen = false;
                    continue;
                }
                double sx = cx + rx * r;
                double sy = cy + (rz * SE - ry * CE) * r;
                if (pen) ctx.lineTo(sx, sy);
                else ctx.moveTo(sx, sy);
                pen = true;
            }
        }
        ctx.stroke();
        ctx.restore();
    }

private:
    void rollMatrix(double dx, double dz) {
        double dist = std::hypot(dx, dz);
        if (dist < 1e-4) return;
        double ang = dist / r;
        double ax = dz / dist;
        double az = -dx / dist;
        double cs = std::cos(ang), sn = std::sin(ang), oc = 1.0 - cs;
        std::array<double, 9> rot{
            oc * ax * ax + cs, -sn * az, oc * ax * az,
            sn * az,           cs,       -sn * ax,
            oc * ax * az,      sn * ax,  oc * az * az + cs
        };
        std::array<double, 9> res{};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                res[row * 3 + col] =
                    rot[row * 3 + 0] * m[0 + col] +
                    rot[row * 3 + 1] * m[3 + col] +
                    rot[row * 3 + 2] * m[6 + col];
            }
        }
        m = res;
    }

    std::vector<std::vector<std::array<double, 3>>> strands_;
};

} // namespace cat
