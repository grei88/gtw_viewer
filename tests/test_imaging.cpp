/**
 * @file test_imaging.cpp
 * @brief Vergleicht Entpacken und Ausschnitt mit einer einfachen Rechnung Pixel für Pixel.
 */
#include "excerpt.h"
#include "synthetic.h"
#include "unpack.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace {

int failures = 0;

void expect(bool ok, const char* what, std::string_view format, int a = 0, int b = 0) {
    if (ok) return;
    ++failures;
    std::printf("FEHLER %s, %.*s (%d, %d)\n", what, static_cast<int>(format.size()), format.data(), a, b);
}

struct Picture {
    std::vector<uint8_t> data;     // gepackt, genau so lang wie nötig
    std::vector<uint16_t> values;  // dieselben Werte einzeln
    FramePtr frame;
};

Picture random(const PixelFormat& f, int width, int height, bool padded) {
    static std::mt19937 generator(1);
    Picture p;
    auto frame = std::make_shared<Frame>();
    const size_t bits = static_cast<size_t>(width) * f.storedBits();
    // Ohne Füllbytes laufen Zeilen gepackter Formate lückenlos weiter, dann ist stride 0.
    const size_t stride = padded ? (bits + 7) / 8 + 5 : bits % 8 ? 0 : bits / 8;
    const size_t size = stride ? stride * (height - 1) + (bits + 7) / 8 : (bits * height + 7) / 8;
    p.data.assign(size, 0);
    p.values.resize(static_cast<size_t>(width) * height * f.channels);
    for (int y = 0; y < height; ++y)
        for (int i = 0; i < width * f.channels; ++i) {
            const auto v = static_cast<uint16_t>(generator() & f.maxValue());
            p.values[static_cast<size_t>(y) * width * f.channels + i] = v;
            packValue(f.packing, p.data.data() + stride * y, (stride ? 0 : static_cast<uint64_t>(y) * width * f.channels) + i, v);
        }
    frame->data = p.data.data();
    frame->size = p.data.size();
    frame->width = width;
    frame->height = height;
    frame->stride = stride;
    frame->format = &f;
    p.frame = frame;
    return p;
}

void checkUnpack(const PixelFormat& f, int width, bool padded) {
    const Picture p = random(f, width, 6, padded);
    expect(p.frame->drawable(), "drawable", f.name, width);
    for (int y = 0; y < 6; ++y)
        for (int x : {0, 1, 2, 3, 5, 16}) {
            if (x >= width) continue;
            const int count = width - x;
            std::vector<uint16_t> out(static_cast<size_t>(count) * f.channels + 1, 0xABCD);
            unpackRow(*p.frame, y, x, count, out.data());
            for (int i = 0; i < count * f.channels; ++i) {
                if (out[i] == p.values[(static_cast<size_t>(y) * width + x) * f.channels + i]) continue;
                expect(false, "unpackRow", f.name, x + i, y);
                break;
            }
            expect(out.back() == 0xABCD, "unpackRow schreibt zu weit", f.name, width, x);
        }
}

void checkExcerpt(const PixelFormat& f, int n, ThreadPool& pool) {
    const Picture p = random(f, 203, 131, false);
    const Excerpt e = makeExcerpt(p.frame, 37, 21, 190, 131, n, pool);
    const int step = f.colors == Colors::bayer ? 2 : 1;
    const int block = step * n;
    expect(e.x <= 37 && e.y <= 21 && e.x % block == 0 && e.y % block == 0, "Lage", f.name, n);
    expect(e.x + e.width * n >= std::min(190, 203 / block * block) && e.y + e.height * n == 131 / block * block, "Größe", f.name, n);
    const bool rgb = f.colors == Colors::rgb;
    for (int oy = 0; oy < e.height; ++oy)
        for (int ox = 0; ox < e.width; ++ox)
            for (int c = 0; c < f.channels; ++c) {
                double sum = 0;
                for (int ky = 0; ky < n; ++ky)
                    for (int kx = 0; kx < n; ++kx) {
                        const int sx = e.x + ox / step * block + ox % step + kx * step;
                        const int sy = e.y + oy / step * block + oy % step + ky * step;
                        sum += p.values[(static_cast<size_t>(sy) * 203 + sx) * f.channels + (rgb && f.redX ? 2 - c : c)];
                    }
                const double mean = sum / (n * n) / f.maxValue();
                const size_t at = static_cast<size_t>(oy) * e.width + ox;
                const double got = rgb ? e.data[4 * at + c] / 255.0 : reinterpret_cast<const uint16_t*>(e.data.data())[at] / 65535.0 * e.scale;
                if (std::abs(mean - got) > (rgb ? 0.51 / 255 : 1.0 / 65535)) {
                    expect(false, "Ausschnitt", f.name, n, ox);
                    return;
                }
            }
}

}

int main() {
    ThreadPool pool;
    const char* const names[] = {"Mono8", "Mono10", "Mono12", "Mono14", "Mono16", "Mono10Packed", "Mono12Packed", "Mono10p", "Mono12p", "BayerGR8", "BayerRG12", "BayerGB16", "BayerBG10p", "BayerRG12p", "BayerGB12Packed", "BayerGR10Packed", "RGB8", "BGR8"};
    for (const bool fast : {false, true}) {
        allowAvx2(fast);
        for (const char* name : names) {
            const PixelFormat* f = findPixelFormat(std::string_view(name));
            expect(f && findPixelFormat(f->code) == f, "Format", name);
            if (!f) continue;
            for (int width = 1; width < 90; ++width)
                for (const bool padded : {false, true}) checkUnpack(*f, width, padded);
            for (int n : {1, 2, 3, 7, 20}) checkExcerpt(*f, n, pool);
        }
    }
    // Volle 16-Bit-Werte dürfen beim Summieren nicht überlaufen.
    Picture white = random(*findPixelFormat(std::string_view("Mono16")), 600, 600, false);
    std::fill(white.data.begin(), white.data.end(), uint8_t{255});
    const Excerpt e = makeExcerpt(white.frame, 0, 0, 600, 600, 256, pool);
    expect(e.width == 2 && reinterpret_cast<const uint16_t*>(e.data.data())[0] == 65535, "Überlauf", "Mono16", e.width);

    Frame small = *white.frame;
    small.size -= 1;
    expect(!small.drawable(), "zu wenig Daten", "Mono16");
    if (failures) std::printf("%d Fehler\n", failures);
    else std::printf("alles in Ordnung\n");
    return failures ? 1 : 0;
}
