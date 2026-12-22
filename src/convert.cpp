/**
 * @file convert.cpp
 * @brief Umsetzung der Umrechnungen.
 */
#include "convert.h"

#include "unpack.h"

#include <algorithm>
#include <array>

namespace {

constexpr int rowsPerTask = 32;

template <class F>
void eachRow(int height, ThreadPool& pool, F&& row) {
    pool.run((height + rowsPerTask - 1) / rowsPerTask, [&](int task) {
        for (int y = task * rowsPerTask; y < std::min(height, (task + 1) * rowsPerTask); ++y) row(y);
    });
}

/// @brief Bayer-Bild als Zahlenfeld, Zugriff mit Spiegelung am Rand wie in view.frag.
struct Mosaic {
    const uint16_t* values;
    int width;
    int height;
    int redX;
    int redY;

    int at(int x, int y) const {
        x = std::abs(x);
        y = std::abs(y);
        x = width - 1 - std::abs(width - 1 - x);
        y = height - 1 - std::abs(height - 1 - y);
        return values[static_cast<size_t>(y) * width + x];
    }
    std::array<int, 3> color(int x, int y) const {
        const int c = at(x, y);
        const int h = (at(x - 1, y) + at(x + 1, y) + 1) / 2;
        const int v = (at(x, y - 1) + at(x, y + 1) + 1) / 2;
        const bool evenX = (x + redX) % 2 == 0;
        const bool evenY = (y + redY) % 2 == 0;
        if (evenX != evenY) return evenY ? std::array{h, c, v} : std::array{v, c, h};
        const int d = (at(x - 1, y - 1) + at(x + 1, y - 1) + at(x - 1, y + 1) + at(x + 1, y + 1) + 2) / 4;
        const int g = (h + v + 1) / 2;
        return evenX ? std::array{c, g, d} : std::array{d, g, c};
    }
};

}

FramePtr copyFrame(const Frame& frame) {
    struct Copy {
        Frame frame;
        std::vector<uint8_t> data;
    };
    auto copy = std::make_shared<Copy>();
    copy->data.assign(frame.data, frame.data + frame.size);
    copy->frame = frame;
    copy->frame.data = copy->data.data();
    return FramePtr(copy, &copy->frame);
}

Raster unpackFrame(const Frame& frame, ThreadPool& pool) {
    Raster r;
    r.width = frame.width;
    r.height = frame.height;
    r.channels = frame.format->channels;
    r.bits = frame.format->bits;
    const size_t line = static_cast<size_t>(r.width) * r.channels;
    r.values.resize(line * r.height);
    eachRow(r.height, pool, [&](int y) {
        uint16_t* out = r.values.data() + line * y;
        unpackRow(frame, y, 0, r.width, out);
        if (r.channels == 3 && frame.format->redX)
            for (int x = 0; x < r.width; ++x) std::swap(out[3 * x], out[3 * x + 2]);
    });
    return r;
}

Raster colorFrame(const Frame& frame, ThreadPool& pool) {
    Raster raw = unpackFrame(frame, pool);
    if (frame.format->colors != Colors::bayer || raw.width < 2 || raw.height < 2) return raw;
    Raster r;
    r.width = raw.width;
    r.height = raw.height;
    r.channels = 3;
    r.bits = raw.bits;
    r.values.resize(raw.values.size() * 3);
    const Mosaic mosaic{raw.values.data(), raw.width, raw.height, frame.format->redX, frame.format->redY};
    eachRow(r.height, pool, [&](int y) {
        uint16_t* out = r.values.data() + static_cast<size_t>(y) * r.width * 3;
        for (int x = 0; x < r.width; ++x)
            for (const int v : mosaic.color(x, y)) *out++ = static_cast<uint16_t>(v);
    });
    return r;
}

Picture renderFrame(const FramePtr& frame, const PixelRect& area, int maxWidth, int maxHeight, const Tone& tone, ThreadPool& pool) {
    const PixelRect a{std::clamp(area.left, 0, frame->width), std::clamp(area.top, 0, frame->height), std::clamp(area.right, 0, frame->width), std::clamp(area.bottom, 0, frame->height)};
    Picture p;
    if (a.right - a.left < 2 || a.bottom - a.top < 2) return p;
    const int binning = std::max({1, (a.right - a.left + maxWidth - 1) / maxWidth, (a.bottom - a.top + maxHeight - 1) / maxHeight});
    const Excerpt e = makeExcerpt(frame, a.left, a.top, a.right, a.bottom, binning, pool);
    // Videokodierer verlangen gerade Maße. Der Ausschnitt rundet nach außen, deshalb hier begrenzen.
    p.width = std::min(e.width, maxWidth) / 2 * 2;
    p.height = std::min(e.height, maxHeight) / 2 * 2;
    if (p.width < 2 || p.height < 2) return {};
    p.bgra.resize(static_cast<size_t>(p.width) * p.height * 4);

    const bool rgb = e.format->colors == Colors::rgb;
    const bool bayer = e.format->colors == Colors::bayer;
    const int top = rgb ? 255 : 65535;
    const float scale = e.scale / static_cast<float>(top);
    // Je Eingangswert einmal rechnen statt je Pixel.
    std::vector<uint8_t> level(static_cast<size_t>(top) + 1);
    std::vector<std::array<uint8_t, 3>> colors(tone.map ? level.size() : 0);
    for (size_t v = 0; v < level.size(); ++v) {
        const float t = tone.apply(static_cast<float>(v) * scale);
        level[v] = static_cast<uint8_t>(t * 255 + 0.5f);
        if (!tone.map) continue;
        const std::array<float, 3> c = colormap(tone.map, t);
        for (int k = 0; k < 3; ++k) colors[v][k] = static_cast<uint8_t>(c[k] * 255 + 0.5f);
    }
    const auto* mono = reinterpret_cast<const uint16_t*>(e.data.data());
    const Mosaic mosaic{mono, e.width, e.height, e.format->redX, e.format->redY};
    eachRow(p.height, pool, [&](int y) {
        uint8_t* out = p.bgra.data() + static_cast<size_t>(y) * p.width * 4;
        for (int x = 0; x < p.width; ++x, out += 4) {
            const size_t i = static_cast<size_t>(y) * e.width + x;
            std::array<int, 3> c;
            if (rgb) c = {e.data[4 * i], e.data[4 * i + 1], e.data[4 * i + 2]};
            else if (bayer) c = mosaic.color(x, y);
            else c = {mono[i], mono[i], mono[i]};
            if (tone.map) {
                const int v = rgb || bayer ? static_cast<int>(0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2] + 0.5f) : c[0];
                for (int k = 0; k < 3; ++k) out[2 - k] = colors[std::min(v, top)][k];
            } else {
                for (int k = 0; k < 3; ++k) out[2 - k] = level[c[k]];
            }
            // Dieselben Markierungen wie in view.frag
            if (tone.clipping) {
                const float highest = static_cast<float>(std::max({c[0], c[1], c[2]})) * scale;
                if (highest >= 0.9995f) {
                    out[2] = 255;
                    out[1] = out[0] = 26;
                } else if (highest <= 0.00001f) {
                    out[2] = 38;
                    out[1] = 89;
                    out[0] = 255;
                }
            }
            out[3] = 255;
        }
    });
    return p;
}
