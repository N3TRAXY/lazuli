#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cat {

constexpr double PI = 3.14159265358979323846;
constexpr double TAU = 6.28318530717958647692;
constexpr double DEG = PI / 180.0;

struct RGBA {
    uint8_t r = 0, g = 0, b = 0, a = 255;

    static constexpr RGBA fromHex(uint32_t rgb, uint8_t alpha = 255) {
        return RGBA{
            static_cast<uint8_t>((rgb >> 16) & 0xFF),
            static_cast<uint8_t>((rgb >> 8) & 0xFF),
            static_cast<uint8_t>(rgb & 0xFF),
            alpha
        };
    }

    static RGBA fromFloatAlpha(uint8_t r_, uint8_t g_, uint8_t b_, double alpha) {
        int ia = static_cast<int>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255.0));
        return RGBA{r_, g_, b_, static_cast<uint8_t>(std::clamp(ia, 0, 255))};
    }
};

// Shared rasterization scratch buffers so multiple sprite windows reuse ONE allocation.
struct RasterScratch {
    std::vector<float> cover;
    std::vector<uint8_t> clipMask;
    int coverW = 0, coverH = 0;

    void ensureCover(int stride, int h) {
        size_t need = static_cast<size_t>(stride) * h;
        if (cover.size() < need) {
            cover.assign(need, 0.0f);
        }
        coverW = stride;
        coverH = h;
    }

    void ensureClipMask(int w, int h) {
        size_t need = static_cast<size_t>(w) * h;
        if (clipMask.size() < need) {
            clipMask.resize(need);
        }
    }

    void shrinkTo(int w, int h) {
        int stride = w + 2;
        size_t needCover = static_cast<size_t>(stride) * h;
        if (cover.capacity() > needCover * 2 + 16384) {
            std::vector<float>(needCover, 0.0f).swap(cover);
        }
        if (!clipMask.empty()) {
            size_t needClip = static_cast<size_t>(w) * h;
            if (clipMask.capacity() > needClip * 2 + 16384) {
                std::vector<uint8_t>().swap(clipMask);
            }
        }
    }
};

// Premultiplied BGRA32 software 2D vector canvas with exact analytic
// scanline anti-aliasing (non-zero winding), lazy anti-aliased clip mask,
// dirty-row clearing, and artifact-free round-cap/round-join stroking.
// Zero GPU / zero VRAM / zero GDI+.
class Canvas2D {
public:
    struct Mat2D {
        double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

        void transformPoint(double x, double y, double& ox, double& oy) const {
            ox = a * x + c * y + e;
            oy = b * x + d * y + f;
        }
        double scaleFactor() const {
            return std::hypot(a, b);
        }
    };

    struct State {
        Mat2D mat;
        double globalAlpha = 1.0;
        RGBA fillStyle{0, 0, 0, 255};
        RGBA strokeStyle{0, 0, 0, 255};
        double lineWidth = 1.0;
        bool clipActive = false;
    };

    struct Pt {
        float x, y;
    };

    struct Subpath {
        std::vector<Pt> pts;
        bool closed = false;
    };

    void setScratch(RasterScratch* shared) {
        sharedScratch_ = shared;
    }

    void resize(int w, int h, uint32_t* externalPixels = nullptr) {
        width_ = w;
        height_ = h;
        stride_ = w + 2;
        if (externalPixels) {
            pixels_ = externalPixels;
            std::vector<uint32_t>().swap(ownedPixels_);
        } else if (w > 0 && h > 0) {
            ownedPixels_.assign(static_cast<size_t>(w) * h, 0);
            pixels_ = ownedPixels_.data();
        } else {
            std::vector<uint32_t>().swap(ownedPixels_);
            pixels_ = nullptr;
        }
        if (w > 0 && h > 0) {
            scratch().ensureCover(stride_, h);
        } else if (!sharedScratch_) {
            std::vector<float>().swap(localScratch_.cover);
            std::vector<uint8_t>().swap(localScratch_.clipMask);
        }
        dirtyMinY_ = 0;
        dirtyMaxY_ = h - 1;
        resetState();
    }

    int width() const { return width_; }
    int height() const { return height_; }
    uint32_t* pixels() const { return pixels_; }

    void resetState() {
        state_ = State{};
        stack_.clear();
        subpathCount_ = 0;
        curSub_ = -1;
    }

    // Only zeroes rows that were touched on the previous frame!
    void clear() {
        if (!pixels_ || width_ <= 0 || height_ <= 0) return;
        if (dirtyMinY_ <= dirtyMaxY_) {
            int y0 = std::clamp(dirtyMinY_, 0, height_ - 1);
            int y1 = std::clamp(dirtyMaxY_, 0, height_ - 1);
            std::memset(pixels_ + static_cast<size_t>(y0) * width_, 0,
                        static_cast<size_t>(y1 - y0 + 1) * width_ * 4);
        }
        dirtyMinY_ = height_;
        dirtyMaxY_ = -1;
    }

    void save() { stack_.push_back(state_); }
    void restore() {
        if (!stack_.empty()) {
            state_ = stack_.back();
            stack_.pop_back();
        }
    }

    void translate(double tx, double ty) {
        state_.mat.e += state_.mat.a * tx + state_.mat.c * ty;
        state_.mat.f += state_.mat.b * tx + state_.mat.d * ty;
    }

    void scale(double sx, double sy) {
        state_.mat.a *= sx;
        state_.mat.b *= sx;
        state_.mat.c *= sy;
        state_.mat.d *= sy;
    }

    void rotate(double rad) {
        double cs = std::cos(rad), sn = std::sin(rad);
        double na = state_.mat.a * cs + state_.mat.c * sn;
        double nb = state_.mat.b * cs + state_.mat.d * sn;
        double nc = -state_.mat.a * sn + state_.mat.c * cs;
        double nd = -state_.mat.b * sn + state_.mat.d * cs;
        state_.mat.a = na; state_.mat.b = nb;
        state_.mat.c = nc; state_.mat.d = nd;
    }

    void transform(double a, double b, double c, double d, double e, double f) {
        Mat2D m = state_.mat;
        state_.mat.a = m.a * a + m.c * b;
        state_.mat.b = m.b * a + m.d * b;
        state_.mat.c = m.a * c + m.c * d;
        state_.mat.d = m.b * c + m.d * d;
        state_.mat.e = m.a * e + m.c * f + m.e;
        state_.mat.f = m.b * e + m.d * f + m.f;
    }

    double getTransformScale() const { return state_.mat.scaleFactor(); }
    void setGlobalAlpha(double a) { state_.globalAlpha = std::clamp(a, 0.0, 1.0); }
    double globalAlpha() const { return state_.globalAlpha; }
    void setFillStyle(RGBA c) { state_.fillStyle = c; }
    void setStrokeStyle(RGBA c) { state_.strokeStyle = c; }
    void setLineWidth(double w) { state_.lineWidth = w; }

    void beginPath() {
        subpathCount_ = 0;
        curSub_ = -1;
    }

    void moveTo(double x, double y) {
        double dx, dy;
        state_.mat.transformPoint(x, y, dx, dy);
        if (subpathCount_ >= subpaths_.size()) {
            subpaths_.emplace_back();
            subpaths_.back().pts.reserve(32);
        }
        auto& sp = subpaths_[subpathCount_];
        sp.pts.clear();
        sp.pts.push_back(Pt{static_cast<float>(dx), static_cast<float>(dy)});
        sp.closed = false;
        curSub_ = static_cast<int>(subpathCount_);
        ++subpathCount_;
    }

    void lineTo(double x, double y) {
        if (curSub_ < 0) { moveTo(x, y); return; }
        double dx, dy;
        state_.mat.transformPoint(x, y, dx, dy);
        subpaths_[curSub_].pts.push_back(Pt{static_cast<float>(dx), static_cast<float>(dy)});
    }

    void closePath() {
        if (curSub_ >= 0 && !subpaths_[curSub_].pts.empty()) {
            subpaths_[curSub_].closed = true;
        }
    }

    void quadraticCurveTo(double cx, double cy, double x, double y) {
        if (curSub_ < 0 || subpaths_[curSub_].pts.empty()) moveTo(cx, cy);
        double x1, y1, x2, y2;
        state_.mat.transformPoint(cx, cy, x1, y1);
        state_.mat.transformPoint(x, y, x2, y2);
        const Pt p0 = subpaths_[curSub_].pts.back();
        flattenQuad(p0.x, p0.y, static_cast<float>(x1), static_cast<float>(y1),
                    static_cast<float>(x2), static_cast<float>(y2), 0);
    }

    void bezierCurveTo(double c1x, double c1y, double c2x, double c2y, double x, double y) {
        if (curSub_ < 0 || subpaths_[curSub_].pts.empty()) moveTo(c1x, c1y);
        double x1, y1, x2, y2, x3, y3;
        state_.mat.transformPoint(c1x, c1y, x1, y1);
        state_.mat.transformPoint(c2x, c2y, x2, y2);
        state_.mat.transformPoint(x, y, x3, y3);
        const Pt p0 = subpaths_[curSub_].pts.back();
        flattenCubic(p0.x, p0.y, static_cast<float>(x1), static_cast<float>(y1),
                     static_cast<float>(x2), static_cast<float>(y2),
                     static_cast<float>(x3), static_cast<float>(y3), 0);
    }

    void arc(double cx, double cy, double r, double a0, double a1) {
        ellipse(cx, cy, r, r, 0.0, a0, a1);
    }

    void ellipse(double cx, double cy, double rx, double ry, double rot, double a0, double a1) {
        double da = a1 - a0;
        if (std::abs(da) < 1e-7) return;
        double s = state_.mat.scaleFactor();
        double maxR = std::max(rx, ry) * std::max(1.0, s);
        int segs = std::clamp(static_cast<int>(std::ceil(std::abs(da) * std::sqrt(std::max(4.0, maxR)) * 1.15)), 12, 96);
        double csR = std::cos(rot), snR = std::sin(rot);
        bool firstNeedMove = (curSub_ < 0 || subpaths_[curSub_].pts.empty());
        for (int i = 0; i <= segs; ++i) {
            double ang = a0 + da * (static_cast<double>(i) / segs);
            double lx = rx * std::cos(ang);
            double ly = ry * std::sin(ang);
            double wx = cx + lx * csR - ly * snR;
            double wy = cy + lx * snR + ly * csR;
            if (i == 0 && firstNeedMove) moveTo(wx, wy);
            else lineTo(wx, wy);
        }
    }

    void clip() {
        if (width_ <= 0 || height_ <= 0) return;
        auto& sc = scratch();
        sc.ensureCover(stride_, height_);
        sc.ensureClipMask(width_, height_);
        std::memset(sc.clipMask.data(), 0, static_cast<size_t>(width_) * height_);
        int minY = height_, maxY = -1, minX = width_, maxX = -1;
        for (size_t i = 0; i < subpathCount_; ++i) {
            rasterizePolygonEdges(subpaths_[i].pts, minX, minY, maxX, maxY);
        }
        if (minY <= maxY) {
            for (int y = minY; y <= maxY; ++y) {
                float* row = sc.cover.data() + static_cast<size_t>(y) * stride_;
                uint8_t* maskRow = sc.clipMask.data() + static_cast<size_t>(y) * width_;
                float acc = 0.0f;
                int xEnd = std::min(width_ - 1, maxX + 1);
                for (int x = 0; x <= xEnd; ++x) {
                    acc += row[x];
                    row[x] = 0.0f;
                    float cov = std::fabs(acc);
                    if (cov > 1.0f) cov = 1.0f;
                    maskRow[x] = static_cast<uint8_t>(cov * 255.0f + 0.5f);
                }
                row[width_] = 0.0f;
                row[width_ + 1] = 0.0f;
            }
        }
        state_.clipActive = true;
    }

    void fill() {
        if (!pixels_ || width_ <= 0 || height_ <= 0) return;
        double effAlpha = (state_.fillStyle.a / 255.0) * state_.globalAlpha;
        if (effAlpha <= 1e-4) return;
        scratch().ensureCover(stride_, height_);
        int minY = height_, maxY = -1, minX = width_, maxX = -1;
        for (size_t si = 0; si < subpathCount_; ++si) {
            rasterizePolygonEdges(subpaths_[si].pts, minX, minY, maxX, maxY);
        }
        if (minY <= maxY) {
            compositeCoverage(minY, maxY, maxX, state_.fillStyle, effAlpha);
        }
    }

    void stroke() {
        if (!pixels_ || width_ <= 0 || height_ <= 0) return;
        double effAlpha = (state_.strokeStyle.a / 255.0) * state_.globalAlpha;
        if (effAlpha <= 1e-4) return;
        float hw = static_cast<float>(0.5 * state_.lineWidth * state_.mat.scaleFactor());
        if (hw <= 1e-3f) return;

        scratch().ensureCover(stride_, height_);
        int minY = height_, maxY = -1, minX = width_, maxX = -1;
        int arcSegs = std::clamp(static_cast<int>(std::ceil(std::sqrt(std::max(2.0f, hw)) * 3.0f)), 6, 20);
        strokeScratch_.clear();

        for (size_t si = 0; si < subpathCount_; ++si) {
            const auto& sp = subpaths_[si];
            const size_t n = sp.pts.size();
            if (n == 0) continue;
            if (n == 1) {
                emitCircle(sp.pts[0].x, sp.pts[0].y, hw, arcSegs * 2, minX, minY, maxX, maxY);
                continue;
            }
            bool anySeg = false;
            size_t segCount = sp.closed ? n : (n - 1);
            for (size_t i = 0; i < segCount; ++i) {
                const Pt& p0 = sp.pts[i];
                const Pt& p1 = sp.pts[(i + 1) % n];
                float dx = p1.x - p0.x;
                float dy = p1.y - p0.y;
                float len = std::hypot(dx, dy);
                if (len < 1e-3f) continue;
                anySeg = true;
                emitCapsule(p0.x, p0.y, p1.x, p1.y, dx / len, dy / len, hw, arcSegs, minX, minY, maxX, maxY);
            }
            if (!anySeg) {
                emitCircle(sp.pts[0].x, sp.pts[0].y, hw, arcSegs * 2, minX, minY, maxX, maxY);
            }
        }
        if (minY <= maxY) {
            compositeCoverage(minY, maxY, maxX, state_.strokeStyle, effAlpha);
        }
    }

private:
    static constexpr float FLAT_TOL_SQ = 0.04f;

    RasterScratch& scratch() { return sharedScratch_ ? *sharedScratch_ : localScratch_; }

    void flattenQuad(float x0, float y0, float x1, float y1, float x2, float y2, int depth) {
        float mx = 0.5f * (x0 + x2) - x1;
        float my = 0.5f * (y0 + y2) - y1;
        if (depth >= 7 || (mx * mx + my * my) <= FLAT_TOL_SQ) {
            subpaths_[curSub_].pts.push_back(Pt{x2, y2});
            return;
        }
        float x01 = 0.5f * (x0 + x1), y01 = 0.5f * (y0 + y1);
        float x12 = 0.5f * (x1 + x2), y12 = 0.5f * (y1 + y2);
        float x012 = 0.5f * (x01 + x12), y012 = 0.5f * (y01 + y12);
        flattenQuad(x0, y0, x01, y01, x012, y012, depth + 1);
        flattenQuad(x012, y012, x12, y12, x2, y2, depth + 1);
    }

    void flattenCubic(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, int depth) {
        float dx = x3 - x0, dy = y3 - y0;
        float d1 = std::fabs((x1 - x3) * dy - (y1 - y3) * dx);
        float d2 = std::fabs((x2 - x3) * dy - (y2 - y3) * dx);
        float lenSq = dx * dx + dy * dy;
        float err = d1 + d2;
        if (depth >= 7 || err * err <= FLAT_TOL_SQ * 4.0f * (lenSq + 1e-4f)) {
            subpaths_[curSub_].pts.push_back(Pt{x3, y3});
            return;
        }
        float x01 = 0.5f * (x0 + x1), y01 = 0.5f * (y0 + y1);
        float x12 = 0.5f * (x1 + x2), y12 = 0.5f * (y1 + y2);
        float x23 = 0.5f * (x2 + x3), y23 = 0.5f * (y2 + y3);
        float x012 = 0.5f * (x01 + x12), y012 = 0.5f * (y01 + y12);
        float x123 = 0.5f * (x12 + x23), y123 = 0.5f * (y12 + y23);
        float x0123 = 0.5f * (x012 + x123), y0123 = 0.5f * (y012 + y123);
        flattenCubic(x0, y0, x01, y01, x012, y012, x0123, y0123, depth + 1);
        flattenCubic(x0123, y0123, x123, y123, x23, y23, x3, y3, depth + 1);
    }

    void emitCircle(float cx, float cy, float r, int segs, int& minX, int& minY, int& maxX, int& maxY) {
        strokeScratch_.clear();
        strokeScratch_.reserve(segs);
        for (int i = 0; i < segs; ++i) {
            float a = static_cast<float>(TAU * i / segs);
            strokeScratch_.push_back(Pt{cx + r * std::cos(a), cy + r * std::sin(a)});
        }
        rasterizePolygonEdges(strokeScratch_, minX, minY, maxX, maxY);
    }

    void emitCapsule(float x0, float y0, float x1, float y1,
                     float tx, float ty, float r, int arcSegs,
                     int& minX, int& minY, int& maxX, int& maxY) {
        float nx = -ty, ny = tx;
        strokeScratch_.clear();
        strokeScratch_.reserve(static_cast<size_t>(arcSegs) * 2 + 2);
        for (int i = 0; i <= arcSegs; ++i) {
            float a = static_cast<float>(PI * i / arcSegs);
            float cs = std::cos(a), sn = std::sin(a);
            strokeScratch_.push_back(Pt{x1 + (-nx * cs + tx * sn) * r, y1 + (-ny * cs + ty * sn) * r});
        }
        for (int i = 0; i <= arcSegs; ++i) {
            float a = static_cast<float>(PI * i / arcSegs);
            float cs = std::cos(a), sn = std::sin(a);
            strokeScratch_.push_back(Pt{x0 + (nx * cs - tx * sn) * r, y0 + (ny * cs - ty * sn) * r});
        }
        rasterizePolygonEdges(strokeScratch_, minX, minY, maxX, maxY);
    }

    void rasterizePolygonEdges(const std::vector<Pt>& pts, int& minX, int& minY, int& maxX, int& maxY) {
        const size_t n = pts.size();
        if (n < 3) return;
        for (size_t i = 0; i < n; ++i) {
            const Pt& a = pts[i];
            const Pt& b = pts[(i + 1) % n];
            addEdge(a.x, a.y, b.x, b.y, minX, minY, maxX, maxY);
        }
    }

    void addEdge(float x0, float y0, float x1, float y1, int& minX, int& minY, int& maxX, int& maxY) {
        if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return;
        if (y0 == y1) return;
        float dir = 1.0f;
        if (y0 > y1) {
            std::swap(x0, x1);
            std::swap(y0, y1);
            dir = -1.0f;
        }
        if (y1 <= 0.0f || y0 >= static_cast<float>(height_)) return;

        float dxdy = (x1 - x0) / (y1 - y0);
        if (y0 < 0.0f) { x0 += (0.0f - y0) * dxdy; y0 = 0.0f; }
        if (y1 > static_cast<float>(height_)) { x1 -= (y1 - static_cast<float>(height_)) * dxdy; y1 = static_cast<float>(height_); }

        int iyStart = std::max(0, static_cast<int>(std::floor(y0)));
        int iyEnd = std::min(height_ - 1, static_cast<int>(std::floor(y1 - 1e-6f)));
        if (iyStart > iyEnd) return;
        if (iyStart < minY) minY = iyStart;
        if (iyEnd > maxY) maxY = iyEnd;

        float* coverData = scratch().cover.data();
        const float wf = static_cast<float>(width_);
        float curY = y0, curX = x0;

        for (int iy = iyStart; iy <= iyEnd; ++iy) {
            float nextY = std::min(y1, static_cast<float>(iy + 1));
            float nextX = (nextY == y1) ? x1 : (x0 + (nextY - y0) * dxdy);
            float dy = nextY - curY;
            if (dy > 0.0f) {
                float* row = coverData + static_cast<size_t>(iy) * stride_;
                float xL = curX, xR = nextX;
                if (xL > xR) std::swap(xL, xR);

                if (xR <= 0.0f) {
                    row[0] += dir * dy;
                    if (0 < minX) minX = 0;
                    if (width_ - 1 > maxX) maxX = width_ - 1;
                } else if (xL >= wf) {
                    if (width_ - 1 > maxX) maxX = width_ - 1;
                } else {
                    float segDx = xR - xL;
                    if (segDx < 1e-5f) {
                        int ix = std::clamp(static_cast<int>(std::floor(0.5f * (xL + xR))), 0, width_ - 1);
                        float frac = std::clamp(0.5f * (xL + xR) - static_cast<float>(ix), 0.0f, 1.0f);
                        row[ix] += dir * dy * (1.0f - frac);
                        row[ix + 1] += dir * dy * frac;
                        if (ix < minX) minX = ix;
                        if (ix + 1 > maxX) maxX = ix + 1;
                    } else {
                        float dyPerX = dy / segDx;
                        if (xL < 0.0f) {
                            row[0] += dir * (0.0f - xL) * dyPerX;
                            xL = 0.0f;
                            if (0 < minX) minX = 0;
                            if (width_ - 1 > maxX) maxX = width_ - 1;
                        }
                        if (xR > wf) xR = wf;
                        int ix0 = static_cast<int>(std::floor(xL));
                        int ix1 = std::min(width_ - 1, static_cast<int>(std::floor(xR - 1e-6f)));
                        if (ix0 < minX) minX = ix0;
                        if (ix1 + 1 > maxX) maxX = ix1 + 1;
                        float sx = xL;
                        for (int ix = ix0; ix <= ix1; ++ix) {
                            float ex = std::min(xR, static_cast<float>(ix + 1));
                            float subDx = ex - sx;
                            if (subDx > 0.0f) {
                                float subDy = subDx * dyPerX;
                                float mid = 0.5f * (sx + ex) - static_cast<float>(ix);
                                row[ix] += dir * subDy * (1.0f - mid);
                                row[ix + 1] += dir * subDy * mid;
                            }
                            sx = ex;
                        }
                    }
                }
            }
            curY = nextY;
            curX = nextX;
        }
    }

    static inline uint32_t div255(uint32_t x) {
        return (x + 128 + ((x + 128) >> 8)) >> 8;
    }

    void compositeCoverage(int minY, int maxY, int maxX, RGBA color, double effAlpha) {
        if (minY < dirtyMinY_) dirtyMinY_ = minY;
        if (maxY > dirtyMaxY_) dirtyMaxY_ = maxY;

        auto& sc = scratch();
        const float alphaScale = static_cast<float>(effAlpha * 255.0);
        const uint32_t sr = color.r, sg = color.g, sb = color.b;
        const bool clipped = state_.clipActive;
        const int xEnd = std::min(width_ - 1, std::max(0, maxX + 1));

        for (int y = minY; y <= maxY; ++y) {
            float* row = sc.cover.data() + static_cast<size_t>(y) * stride_;
            uint32_t* dstRow = pixels_ + static_cast<size_t>(y) * width_;
            const uint8_t* maskRow = clipped ? (sc.clipMask.data() + static_cast<size_t>(y) * width_) : nullptr;
            float acc = 0.0f;

            for (int x = 0; x <= xEnd; ++x) {
                acc += row[x];
                row[x] = 0.0f;
                float cov = std::fabs(acc);
                if (cov <= 1e-4f) continue;
                if (cov > 1.0f) cov = 1.0f;
                uint32_t sa = static_cast<uint32_t>(cov * alphaScale + 0.5f);
                if (clipped) sa = div255(sa * maskRow[x]);
                if (sa == 0) continue;

                uint32_t psb = div255(sb * sa);
                uint32_t psg = div255(sg * sa);
                uint32_t psr = div255(sr * sa);

                if (sa >= 255) {
                    dstRow[x] = (255u << 24) | (psr << 16) | (psg << 8) | psb;
                } else {
                    uint32_t d = dstRow[x];
                    uint32_t inv = 255u - sa;
                    uint32_t db = psb + div255((d & 0xFFu) * inv);
                    uint32_t dg = psg + div255(((d >> 8) & 0xFFu) * inv);
                    uint32_t dr = psr + div255(((d >> 16) & 0xFFu) * inv);
                    uint32_t da = sa + div255(((d >> 24) & 0xFFu) * inv);
                    dstRow[x] = (std::min(255u, da) << 24) |
                                (std::min(255u, dr) << 16) |
                                (std::min(255u, dg) << 8) |
                                std::min(255u, db);
                }
            }
            row[width_] = 0.0f;
            row[width_ + 1] = 0.0f;
        }
    }

    int width_ = 0, height_ = 0, stride_ = 0;
    int dirtyMinY_ = 0, dirtyMaxY_ = -1;
    uint32_t* pixels_ = nullptr;
    std::vector<uint32_t> ownedPixels_;
    RasterScratch localScratch_;
    RasterScratch* sharedScratch_ = nullptr;
    State state_;
    std::vector<State> stack_;
    std::vector<Subpath> subpaths_;
    size_t subpathCount_ = 0;
    std::vector<Pt> strokeScratch_;
    int curSub_ = -1;
};

} // namespace cat
