/**
 * @file test_roi.cpp
 * @brief Prüft, dass beim Ziehen und Runden nur zulässige Ausschnitte entstehen.
 */
#include "roi.h"

#include <cstdio>
#include <cstdlib>
#include <random>

namespace {

int failures = 0;

void expect(bool ok, const char* what, const Roi& r) {
    if (ok) return;
    if (++failures < 20) std::printf("FEHLER %s: %d,%d %dx%d\n", what, r.x, r.y, r.width, r.height);
}

bool allowed(int pos, int size, const RoiAxis& a) {
    return pos >= 0 && pos % a.posStep == 0 && size >= a.minSize && (size - a.minSize) % a.sizeStep == 0 && pos + size <= a.total;
}

bool allowed(const Roi& r, const RoiLimits& l) { return allowed(r.x, r.width, l.horizontal) && allowed(r.y, r.height, l.vertical); }

}

int main() {
    const RoiLimits svs{{1392, 16, 4, 1}, {1040, 2, 1, 1}};
    expect(svs.full() == Roi{0, 0, 1392, 1040}, "ganzer Sensor", svs.full());
    Roi r = snapRoi({101, 7, 203, 99}, svs);
    expect(r == Roi{101, 7, 204, 99}, "runden", r);
    r = dragRoi({100, 100, 200, 200}, roiMove, -500, 2000, svs);
    expect(r == Roi{0, 840, 200, 200}, "verschieben bis an den Rand", r);
    r = dragRoi({100, 100, 200, 200}, roiRight, 41, 77, svs);
    expect(r == Roi{100, 100, 240, 200}, "rechter Rand", r);
    r = dragRoi({100, 100, 200, 200}, roiLeft | roiTop, 40, -30, svs);
    expect(r == Roi{140, 70, 160, 230}, "Ecke links oben", r);
    r = dragRoi({100, 100, 200, 200}, roiLeft, 5000, 0, svs);
    expect(r == Roi{284, 100, 16, 200}, "nicht kleiner als erlaubt", r);
    r = dragRoi({100, 100, 200, 200}, 0, 50, 50, svs);
    expect(r == Roi{100, 100, 200, 200}, "ohne Rand", r);

    // Auch krumme Schrittweiten und Sensorgrößen dürfen nie etwas Unzulässiges ergeben.
    std::mt19937 generator(1);
    const auto random = [&](int from, int to) { return std::uniform_int_distribution<int>(from, to)(generator); };
    for (int i = 0; i < 200000; ++i) {
        const auto axis = [&] {
            RoiAxis a;
            a.minSize = random(1, 64);
            a.sizeStep = random(1, 32);
            a.posStep = random(1, 32);
            a.total = a.minSize + random(0, 5000);
            return a;
        };
        const RoiLimits l{axis(), axis()};
        const Roi start = snapRoi({random(-100, 6000), random(-100, 6000), random(-10, 6000), random(-10, 6000)}, l);
        expect(allowed(start, l), "snapRoi", start);
        expect(snapRoi(start, l) == start, "snapRoi ändert Zulässiges", start);
        const int edges = random(0, 15);
        const Roi moved = dragRoi(start, edges, random(-6000, 6000), random(-6000, 6000), l);
        expect(allowed(moved, l), "dragRoi", moved);
        const int shift = start.x + start.width - (moved.x + moved.width);
        if ((edges & (roiLeft | roiRight)) == roiLeft) expect(shift >= 0 && shift < l.horizontal.sizeStep, "fester rechter Rand", moved);
    }
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
