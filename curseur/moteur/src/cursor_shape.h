#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace cat {

// Pure CPU, zero-OS-header cursor bitmap shape classifier shared by macOS and Windows.
// Recognizes app-defined custom cursors that don't match system IDC_IBEAM / [NSCursor IBeamCursor]:
//   1. Spreadsheet cell-selection crosshairs (thick white '+' in Excel / WPS Spreadsheets / Numbers / Calc,
//      and thin '+' fill-handle / precision crosshairs).
//   2. Custom-drawn I-Beam text cursors (Qt/WPS, Electron, Office, IDEs).
// Strictly rejects pointer arrows, pointing hands, 4-way move arrows (✥), directional resize arrows (↔ ↕ ↖↘ ↗↙),
// and colorful wait/tool cursors. Designed to run ONCE per cursor change (seed/HCURSOR cached -> O(1) steady state).
inline bool isTextOrSpreadsheetCursorPixels(const uint32_t* bgra, int w, int h, double hx, double hy) {
    if (!bgra || w < 8 || h < 8 || w > 128 || h > 128) return false;

    auto isOpaque = [&](int x, int y) -> bool {
        if (x < 0 || x >= w || y < 0 || y >= h) return false;
        // Threshold 128 ignores soft translucent drop shadows & anti-aliasing fringes on macOS/Win11 cursors.
        return ((bgra[static_cast<size_t>(y) * w + x] >> 24) & 0xFFu) >= 128u;
    };

    int minX = w, maxX = -1, minY = h, maxY = -1;
    int opaqueCount = 0;
    int colorfulCount = 0;
    for (int y = 0; y < h; ++y) {
        const uint32_t* row = bgra + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            uint32_t p = row[x];
            if (((p >> 24) & 0xFFu) < 128u) continue;
            ++opaqueCount;
            if (x < minX) minX = x;
            if (x > maxX) maxX = x;
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
            int r = static_cast<int>((p >> 16) & 0xFFu);
            int g = static_cast<int>((p >> 8) & 0xFFu);
            int b = static_cast<int>(p & 0xFFu);
            if (std::max({r, g, b}) - std::min({r, g, b}) > 75) {
                ++colorfulCount;
            }
        }
    }
    if (opaqueCount < 10 || maxX < minX || maxY < minY) return false;
    // Reject vividly colored cursors (rainbow beachball, colored brush/game cursors).
    if (colorfulCount * 3 > opaqueCount) return false;

    const int bw = maxX - minX + 1;
    const int bh = maxY - minY + 1;
    if (bw < 2 || bh < 8) return false;

    const double cx = (minX + maxX) * 0.5;
    const double cy = (minY + maxY) * 0.5;

    // Helper arrays for opaque spans per row and per column inside the tight bounding box.
    std::vector<int> rowSpan(static_cast<size_t>(bh), 0);
    std::vector<int> rowCnt(static_cast<size_t>(bh), 0);
    std::vector<double> rowMid(static_cast<size_t>(bh), cx);
    for (int ry = 0; ry < bh; ++ry) {
        int y = minY + ry;
        int lx = w, rx = -1, cnt = 0;
        for (int x = minX; x <= maxX; ++x) {
            if (isOpaque(x, y)) {
                if (x < lx) lx = x;
                if (x > rx) rx = x;
                ++cnt;
            }
        }
        if (cnt > 0) {
            rowSpan[ry] = rx - lx + 1;
            rowCnt[ry] = cnt;
            rowMid[ry] = (lx + rx) * 0.5;
        }
    }

    std::vector<int> colSpan(static_cast<size_t>(bw), 0);
    std::vector<int> colCnt(static_cast<size_t>(bw), 0);
    for (int rx = 0; rx < bw; ++rx) {
        int x = minX + rx;
        int ty = h, by = -1, cnt = 0;
        for (int y = minY; y <= maxY; ++y) {
            if (isOpaque(x, y)) {
                if (y < ty) ty = y;
                if (y > by) by = y;
                ++cnt;
            }
        }
        if (cnt > 0) {
            colSpan[rx] = by - ty + 1;
            colCnt[rx] = cnt;
        }
    }

    // ---- Shape 1: Spreadsheet cell-selection '+' cross (thick white Excel/WPS '+' or thin fill-handle '+') ----
    if (bw >= 9 && bh >= 9 &&
        std::max(bw, bh) <= static_cast<int>(std::ceil(std::min(bw, bh) * 1.28)) &&
        std::fabs(hx - cx) <= std::max(2.5, bw * 0.24) &&
        std::fabs(hy - cy) <= std::max(2.5, bh * 0.24)) {

        // 1a) Center horizontal & vertical bars must span cleanly across left-to-right and top-to-bottom.
        int hBand = std::max(1, bh / 8);
        int vBand = std::max(1, bw / 8);
        int midY = bh / 2;
        int midX = bw / 2;
        int maxHorizSpan = 0, maxHorizCnt = 0;
        for (int ry = std::max(0, midY - hBand); ry <= std::min(bh - 1, midY + hBand); ++ry) {
            maxHorizSpan = std::max(maxHorizSpan, rowSpan[ry]);
            maxHorizCnt  = std::max(maxHorizCnt,  rowCnt[ry]);
        }
        int maxVertSpan = 0, maxVertCnt = 0;
        for (int rx = std::max(0, midX - vBand); rx <= std::min(bw - 1, midX + vBand); ++rx) {
            maxVertSpan = std::max(maxVertSpan, colSpan[rx]);
            maxVertCnt  = std::max(maxVertCnt,  colCnt[rx]);
        }

        if (maxHorizSpan >= static_cast<int>(std::floor(bw * 0.85)) &&
            maxHorizCnt  >= static_cast<int>(std::floor(bw * 0.72)) &&
            maxVertSpan  >= static_cast<int>(std::floor(bh * 0.85)) &&
            maxVertCnt   >= static_cast<int>(std::floor(bh * 0.72))) {

            // 1b) All 4 outer diagonal corners must be transparent (rejects circles, hands, diagonal arrows, boxes).
            int cw = std::max(2, static_cast<int>(std::floor(bw * 0.25)));
            int ch = std::max(2, static_cast<int>(std::floor(bh * 0.25)));
            auto cornerEmpty = [&](int x0, int y0) -> bool {
                int hits = 0;
                for (int y = y0; y < y0 + ch; ++y) {
                    for (int x = x0; x < x0 + cw; ++x) {
                        if (isOpaque(x, y)) ++hits;
                    }
                }
                return hits * 10 <= cw * ch; // <= 10% opaque
            };
            // On a disc/circle (diagonal rim sits at 0.146*D from corner), all 4 points at 20% inset
            // sit strictly inside the circle; on even a chunky 56%-bar '+' cross they lie in empty quadrants.
            int qxL = minX + bw / 5, qxR = maxX - bw / 5;
            int qyT = minY + bh / 5, qyB = maxY - bh / 5;
            int diagQuadHits = (isOpaque(qxL, qyT) ? 1 : 0) + (isOpaque(qxR, qyT) ? 1 : 0) +
                               (isOpaque(qxL, qyB) ? 1 : 0) + (isOpaque(qxR, qyB) ? 1 : 0);

            if (diagQuadHits <= 1 &&
                cornerEmpty(minX, minY) &&
                cornerEmpty(maxX - cw + 1, minY) &&
                cornerEmpty(minX, maxY - ch + 1) &&
                cornerEmpty(maxX - cw + 1, maxY - ch + 1)) {

                // 1c) Distinguish '+' cross (square or rounded-end, 1x..2x DPI) from 4-way move arrows (✥)
                // and spreadsheet column/row split cursors (⇔ / ⇕):
                // Arrowheads flare wide near the tip and then drop back down to a narrower inner shaft
                // (or form a wide pointed triangle), whereas '+' cross bars stay uniform width into the center.
                auto armLooksLikePlus = [](const std::vector<int>& spans, int len, bool fromStart) -> bool {
                    int maxScan = std::max(3, static_cast<int>(std::floor(len * 0.36)));
                    int centerBarThresh = static_cast<int>(std::floor(len * 0.68));
                    int peakW = 0;
                    int minAfterPeak = 999;
                    int armLen = 0;
                    for (int i = 0; i < maxScan && i < len; ++i) {
                        int idx = fromStart ? i : (len - 1 - i);
                        int wNow = spans[static_cast<size_t>(idx)];
                        if (i >= 2 && wNow >= centerBarThresh) break; // reached perpendicular center bar
                        armLen = i + 1;
                        if (wNow > peakW) {
                            peakW = wNow;
                            minAfterPeak = 999;
                        } else if (peakW > 0 && wNow < minAfterPeak) {
                            minAfterPeak = wNow;
                        }
                    }
                    if (peakW <= 0 || armLen < 2) return false;
                    // Reject flared arrowhead dropping back to a narrower shaft (✥, ⇔, ⇕).
                    if (peakW >= 5 && minAfterPeak < 999 &&
                        (peakW - minAfterPeak) >= 2 && peakW * 2 >= minAfterPeak * 3) {
                        return false;
                    }
                    // Reject wide sharp triangular arrowheads touching the center bar without a shaft gap.
                    int i0 = fromStart ? 0 : (len - 1);
                    int i1 = fromStart ? std::min(1, len - 1) : std::max(0, len - 2);
                    int outer2 = std::max(spans[static_cast<size_t>(i0)], spans[static_cast<size_t>(i1)]);
                    if (peakW >= std::max(7, (len * 38) / 100) && outer2 * 2 < peakW) {
                        return false;
                    }
                    return true;
                };

                if (armLooksLikePlus(rowSpan, bh, true) &&
                    armLooksLikePlus(rowSpan, bh, false) &&
                    armLooksLikePlus(colSpan, bw, true) &&
                    armLooksLikePlus(colSpan, bw, false)) {
                    return true;
                }
            }
        }
    }

    // ---- Shape 2: Custom-drawn vertical I-Beam text cursor (Qt/WPS, Electron, Office, IDEs) ----
    if (bh >= 10 && bw >= 2 &&
        bh >= static_cast<int>(std::ceil(bw * 1.45)) &&
        std::fabs(hx - cx) <= std::max(2.5, bw * 0.35) &&
        std::fabs(hy - cy) <= std::max(3.5, bh * 0.30)) {

        int midStart = static_cast<int>(std::floor(bh * 0.30));
        int midEnd   = static_cast<int>(std::ceil(bh * 0.70));
        int midRows = 0, midValid = 0, midMaxSpan = 0;
        std::vector<int> midSpans;
        double midCenterErrSum = 0.0;
        for (int ry = midStart; ry < midEnd && ry < bh; ++ry) {
            ++midRows;
            if (rowCnt[ry] > 0) {
                ++midValid;
                midSpans.push_back(rowSpan[ry]);
                midMaxSpan = std::max(midMaxSpan, rowSpan[ry]);
                midCenterErrSum += std::fabs(rowMid[ry] - cx);
            }
        }
        if (midRows > 0 && midValid * 10 >= midRows * 9 &&
            midMaxSpan <= std::max(5, static_cast<int>(std::ceil(bw * 0.58))) &&
            (midCenterErrSum / midValid) <= std::max(2.0, bw * 0.25)) {

            // Case 2a: Minimal thin vertical bar I-beam (e.g. 2..5px wide, >= 12px tall)
            if (bw <= 5 && bh >= std::max(12, bw * 3)) {
                return true;
            }

            // Case 2b: Serifed I-beam — top & bottom caps wider than stem with flat/winged outer edges
            // (rejects pointed vertical resize arrows ↕ whose outermost 2 rows are narrow tips).
            std::sort(midSpans.begin(), midSpans.end());
            int midMed = midSpans[midSpans.size() / 2];
            int capRows = std::max(2, static_cast<int>(std::ceil(bh * 0.20)));
            int topMax = 0, botMax = 0;
            for (int i = 0; i < capRows && i < bh; ++i) {
                topMax = std::max(topMax, rowSpan[i]);
                botMax = std::max(botMax, rowSpan[bh - 1 - i]);
            }
            int topOuter2 = std::max(rowSpan[0], rowSpan[std::min(1, bh - 1)]);
            int botOuter2 = std::max(rowSpan[bh - 1], rowSpan[std::max(0, bh - 2)]);

            if (topMax >= midMed + 2 && botMax >= midMed + 2 &&
                topOuter2 * 10 >= topMax * 7 &&
                botOuter2 * 10 >= botMax * 7) {
                return true;
            }
        }
    }

    return false;
}

} // namespace cat
