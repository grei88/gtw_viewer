/**
 * @file excerpt.cpp
 * @brief Umsetzung von makeExcerpt().
 */
#include "excerpt.h"

#include "unpack.h"

#include <algorithm>

namespace {

// Speicher je Thread, damit nicht jede Zeile neu anfordert.
struct Scratch {
    std::vector<uint16_t> row;    // entpackte Zeile
    std::vector<uint16_t> small;  // Summen, solange sie in 16 Bit passen
    std::vector<uint32_t> sum;    // Summen je Spalte
};

// Summiert die zu einer Ausgabezeile gehörenden Bildzeilen spaltenweise nach s.sum.
void sumRows(const Frame& f, int x, int count, int firstRow, int step, int rows, Scratch& s) {
    const size_t values = static_cast<size_t>(count) * f.format->channels;
    s.row.resize(values);
    s.small.assign(values, 0);
    s.sum.assign(values, 0);
    const int capacity = 65535 / f.format->maxValue();
    int used = 0;
    const auto flush = [&] {
        for (size_t i = 0; i < values; ++i) s.sum[i] += s.small[i];
        std::fill(s.small.begin(), s.small.end(), uint16_t{0});
        used = 0;
    };
    for (int r = 0; r < rows; ++r) {
        unpackRow(f, firstRow + r * step, x, count, s.row.data());
        if (used == capacity) flush();
        addRow(s.small.data(), s.row.data(), values);
        ++used;
    }
    flush();
}

}

Excerpt makeExcerpt(const FramePtr& frame, int left, int top, int right, int bottom, int binning, ThreadPool& pool, std::vector<uint8_t> reuse) {
    const Frame& f = *frame;
    const int n = std::clamp(binning, 1, 256);
    const bool bayer = f.format->colors == Colors::bayer;
    const bool rgb = f.format->colors == Colors::rgb;
    const int perBlock = bayer ? 2 : 1;  // Ausgabepixel je Block
    const int block = perBlock * n;      // Bildpixel je Block

    Excerpt e;
    e.format = f.format;
    e.imageWidth = f.width;
    e.imageHeight = f.height;
    e.binning = n;
    e.data = std::move(reuse);
    const int firstX = std::clamp(left, 0, f.width) / block;
    const int firstY = std::clamp(top, 0, f.height) / block;
    const int lastX = std::min((std::clamp(right, 0, f.width) + block - 1) / block, f.width / block);
    const int lastY = std::min((std::clamp(bottom, 0, f.height) + block - 1) / block, f.height / block);
    if (lastX <= firstX || lastY <= firstY) return e;
    e.x = firstX * block;
    e.y = firstY * block;
    e.width = (lastX - firstX) * perBlock;
    e.height = (lastY - firstY) * perBlock;
    const int shift = 16 - f.format->bits;
    e.scale = rgb ? 1.0f : 65535.0f / static_cast<float>(f.format->maxValue() << shift);
    const size_t lineBytes = static_cast<size_t>(e.width) * (rgb ? 4 : 2);
    e.data.resize(lineBytes * e.height);

    const int sourceWidth = e.width * n;
    const auto channel = [&](int c) { return f.format->redX ? 2 - c : c; };
    const uint32_t samples = static_cast<uint32_t>(n) * n;
    const double factor = static_cast<double>(1 << shift) / samples;

    constexpr int linesPerTask = 8;
    pool.run((e.height + linesPerTask - 1) / linesPerTask, [&](int task) {
        thread_local Scratch s;
        for (int oy = task * linesPerTask; oy < std::min(e.height, (task + 1) * linesPerTask); ++oy) {
            uint8_t* const out = e.data.data() + lineBytes * oy;
            auto* const out16 = reinterpret_cast<uint16_t*>(out);
            if (n == 1 && !rgb) {
                unpackRow(f, e.y + oy, e.x, e.width, out16);
                for (int ox = 0; shift && ox < e.width; ++ox) out16[ox] = static_cast<uint16_t>(out16[ox] << shift);
                continue;
            }
            if (n == 1) {
                s.row.resize(static_cast<size_t>(e.width) * 3);
                unpackRow(f, e.y + oy, e.x, e.width, s.row.data());
                for (int ox = 0; ox < e.width; ++ox) {
                    for (int c = 0; c < 3; ++c) out[4 * ox + c] = static_cast<uint8_t>(s.row[3 * ox + channel(c)]);
                    out[4 * ox + 3] = 255;
                }
                continue;
            }
            sumRows(f, e.x, sourceWidth, e.y + oy / perBlock * block + oy % perBlock, perBlock, n, s);
            const uint32_t* in = s.sum.data();
            if (rgb) {
                for (int ox = 0; ox < e.width; ++ox, in += 3 * n) {
                    for (int c = 0; c < 3; ++c) {
                        uint32_t a = samples / 2;
                        for (int k = 0; k < n; ++k) a += in[3 * k + channel(c)];
                        out[4 * ox + c] = static_cast<uint8_t>(a / samples);
                    }
                    out[4 * ox + 3] = 255;
                }
            } else if (bayer) {
                for (int ox = 0; ox < e.width; ox += 2, in += block) {
                    uint32_t a = 0;
                    uint32_t b = 0;
                    for (int k = 0; k < block; k += 2) {
                        a += in[k];
                        b += in[k + 1];
                    }
                    out16[ox] = static_cast<uint16_t>(a * factor + 0.5);
                    out16[ox + 1] = static_cast<uint16_t>(b * factor + 0.5);
                }
            } else {
                for (int ox = 0; ox < e.width; ++ox, in += n) {
                    uint32_t a = 0;
                    for (int k = 0; k < n; ++k) a += in[k];
                    out16[ox] = static_cast<uint16_t>(a * factor + 0.5);
                }
            }
        }
    });
    return e;
}
