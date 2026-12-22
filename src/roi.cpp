/**
 * @file roi.cpp
 * @brief Rechnung mit Bildausschnitten.
 */
#include "roi.h"

#include <algorithm>

namespace {

struct Span {
    int pos;
    int size;
};

int down(int value, int step) { return value / step * step; }
int nearest(int value, int step) { return down(value + step / 2, step); }

// Größte zulässige Größe, die in space passt.
int fitSize(int space, const RoiAxis& a) { return space < a.minSize ? a.minSize : a.minSize + down(space - a.minSize, a.sizeStep); }

int snapSize(int size, const RoiAxis& a, int space) {
    return std::min(a.minSize + nearest(std::max(0, size - a.minSize), a.sizeStep), fitSize(space, a));
}

int snapPos(int pos, int size, const RoiAxis& a) { return std::clamp(nearest(std::max(0, pos), a.posStep), 0, down(std::max(0, a.total - size), a.posStep)); }

Span snap(Span s, const RoiAxis& a) {
    s.size = snapSize(s.size, a, a.total);
    s.pos = snapPos(s.pos, s.size, a);
    return s;
}

Span drag(Span s, bool low, bool high, int delta, const RoiAxis& a) {
    if (low && high) return {snapPos(s.pos + delta, s.size, a), s.size};
    if (high) return {s.pos, snapSize(s.size + delta, a, a.total - s.pos)};
    if (low) {
        // Der andere Rand soll stehen bleiben. Passen die Schrittweiten nicht zusammen, rückt er höchstens einen Schritt nach innen.
        const int end = s.pos + s.size;
        const int pos = std::clamp(nearest(std::max(0, s.pos + delta), a.posStep), 0, down(std::max(0, end - a.minSize), a.posStep));
        return {pos, fitSize(end - pos, a)};
    }
    return s;
}

}

Roi RoiLimits::full() const { return {0, 0, fitSize(horizontal.total, horizontal), fitSize(vertical.total, vertical)}; }

Roi snapRoi(const Roi& wanted, const RoiLimits& limits) {
    const Span h = snap({wanted.x, wanted.width}, limits.horizontal);
    const Span v = snap({wanted.y, wanted.height}, limits.vertical);
    return {h.pos, v.pos, h.size, v.size};
}

Roi dragRoi(const Roi& start, int edges, int dx, int dy, const RoiLimits& limits) {
    const Span h = drag({start.x, start.width}, edges & roiLeft, edges & roiRight, dx, limits.horizontal);
    const Span v = drag({start.y, start.height}, edges & roiTop, edges & roiBottom, dy, limits.vertical);
    return {h.pos, v.pos, h.size, v.size};
}
