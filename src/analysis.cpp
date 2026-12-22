/**
 * @file analysis.cpp
 * @brief Umsetzung von Histogramm und Profilen.
 */
#include "analysis.h"

#include "unpack.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace {

// Kanal (0 R, 1 G, 2 B) eines Bayer-Pixels
int bayerChannel(const PixelFormat& f, int x, int y) { return (x % 2 != f.redX) + (y % 2 != f.redY); }

int channelCount(const PixelFormat& f) { return f.colors == Colors::mono ? 1 : 3; }

ChannelStats describe(const std::vector<uint64_t>& counts) {
    ChannelStats s;
    double sum = 0;
    for (size_t v = 0; v < counts.size(); ++v) {
        if (!counts[v]) continue;
        if (!s.count) s.minimum = static_cast<int>(v);
        s.maximum = static_cast<int>(v);
        s.count += counts[v];
        sum += static_cast<double>(counts[v]) * static_cast<double>(v);
    }
    if (!s.count) return s;
    const auto n = static_cast<double>(s.count);
    s.mean = sum / n;
    double squares = 0;
    for (size_t v = 0; v < counts.size(); ++v) {
        const double d = static_cast<double>(v) - s.mean;
        squares += static_cast<double>(counts[v]) * d * d;
    }
    s.deviation = std::sqrt(squares / n);
    s.saturated = static_cast<double>(counts.back()) / n;
    return s;
}

struct Window {
    int first;
    int count;
};

// average Zeilen oder Spalten rund um center, bei Bayer auf gerade Grenzen erweitert.
Window around(int center, int average, int limit, bool bayer) {
    const int n = std::clamp(average, 1, limit);
    int first = std::clamp(center - n / 2, 0, limit - n);
    int last = first + n;
    if (bayer) {
        first = first / 2 * 2;
        last = std::min((last + 1) / 2 * 2, limit / 2 * 2);
        first = std::min(first, last - 2);
    }
    return {first, last - first};
}

}

int Histogram::percentile(double fraction) const {
    uint64_t total = 0;
    for (int c = 0; c < channels; ++c) total += stats[c].count;
    const double limit = fraction * static_cast<double>(total);
    uint64_t sum = 0;
    for (int v = 0; v <= maxValue; ++v) {
        for (int c = 0; c < channels; ++c) sum += counts[c][v];
        if (sum && static_cast<double>(sum) >= limit) return v;
    }
    return maxValue;
}

Histogram makeHistogram(const Frame& frame, const PixelRect& area, int rowStep, ThreadPool& pool) {
    const PixelFormat& f = *frame.format;
    const bool bayer = f.colors == Colors::bayer;
    const int block = bayer ? 2 : 1;
    const int left = std::clamp(area.left, 0, frame.width) / block * block;
    const int top = std::clamp(area.top, 0, frame.height) / 2 * 2;
    const int right = std::clamp(area.right, 0, frame.width) / block * block;
    const int bottom = std::clamp(area.bottom, 0, frame.height) / block * block;
    Histogram h;
    if (right <= left || bottom <= top) return h;
    h.channels = channelCount(f);
    h.maxValue = f.maxValue();
    h.rowStep = std::max(1, rowStep);
    const size_t bins = static_cast<size_t>(h.maxValue) + 1;
    for (int c = 0; c < h.channels; ++c) h.counts[c].assign(bins, 0);

    // Jede Aufgabe zählt für sich und addiert am Ende, sonst bremsen sich die Threads gegenseitig.
    const int pairs = (bottom - top + 1) / 2;
    const int used = (pairs + h.rowStep - 1) / h.rowStep;
    const int tasks = std::min(used, 16);
    const int width = right - left;
    std::mutex mutex;
    pool.run(tasks, [&](int task) {
        thread_local std::vector<uint32_t> local;
        thread_local std::vector<uint16_t> row;
        local.assign(bins * h.channels, 0);
        row.resize(static_cast<size_t>(width) * f.channels);
        for (int p = used * task / tasks; p < used * (task + 1) / tasks; ++p) {
            const int first = top + p * h.rowStep * 2;
            for (int y = first; y < std::min(first + 2, bottom); ++y) {
                unpackRow(frame, y, left, width, row.data());
                // Schadhafte Daten könnten in 16-Bit-Containern Werte über maxValue enthalten.
                const auto bin = [&](size_t i) { return static_cast<size_t>(std::min<int>(row[i], h.maxValue)); };
                if (bayer) {
                    uint32_t* const even = local.data() + bins * bayerChannel(f, 0, y);
                    uint32_t* const odd = local.data() + bins * bayerChannel(f, 1, y);
                    for (size_t x = 0; x < row.size(); x += 2) {
                        ++even[bin(x)];
                        ++odd[bin(x + 1)];
                    }
                } else if (h.channels == 3) {
                    uint32_t* const a = local.data() + bins * f.redX;
                    uint32_t* const b = local.data() + bins;
                    uint32_t* const c = local.data() + bins * (2 - f.redX);
                    for (size_t x = 0; x < row.size(); x += 3) {
                        ++a[bin(x)];
                        ++b[bin(x + 1)];
                        ++c[bin(x + 2)];
                    }
                } else {
                    for (size_t x = 0; x < row.size(); ++x) ++local[bin(x)];
                }
            }
        }
        const std::lock_guard lock(mutex);
        for (int c = 0; c < h.channels; ++c)
            for (size_t v = 0; v < bins; ++v) h.counts[c][v] += local[bins * c + v];
    });
    for (int c = 0; c < h.channels; ++c) h.stats[c] = describe(h.counts[c]);
    return h;
}

Profile rowProfile(const Frame& frame, int y, int average) {
    const PixelFormat& f = *frame.format;
    const bool bayer = f.colors == Colors::bayer;
    Profile p;
    if (bayer && (frame.width < 2 || frame.height < 2)) return p;
    p.channels = channelCount(f);
    p.maxValue = f.maxValue();
    p.step = bayer ? 2 : 1;
    const Window rows = around(y, average, frame.height, bayer);
    const int width = frame.width / p.step * p.step;
    std::vector<uint16_t> row(static_cast<size_t>(width) * f.channels);
    for (int c = 0; c < p.channels; ++c) p.values[c].assign(static_cast<size_t>(width / p.step), 0);
    for (int r = rows.first; r < rows.first + rows.count; ++r) {
        unpackRow(frame, r, 0, width, row.data());
        for (int x = 0; x < width; ++x) {
            if (bayer) p.values[bayerChannel(f, x, r)][x / 2] += row[x];
            else if (p.channels == 1) p.values[0][x] += row[x];
            else
                for (int c = 0; c < 3; ++c) p.values[f.redX ? 2 - c : c][x] += row[3 * x + c];
        }
    }
    // Je Block gibt es in zwei Zeilen einmal Rot, zweimal Grün und einmal Blau.
    for (int c = 0; c < p.channels; ++c) {
        const float n = static_cast<float>(rows.count) * (bayer ? c == 1 ? 1.0f : 0.5f : 1.0f);
        for (float& v : p.values[c]) v /= n;
    }
    return p;
}

Profile columnProfile(const Frame& frame, int x, int average, ThreadPool& pool) {
    const PixelFormat& f = *frame.format;
    const bool bayer = f.colors == Colors::bayer;
    Profile p;
    if (bayer && (frame.width < 2 || frame.height < 2)) return p;
    p.channels = channelCount(f);
    p.maxValue = f.maxValue();
    p.step = bayer ? 2 : 1;
    const Window columns = around(x, average, frame.width, bayer);
    const int cells = frame.height / p.step;
    for (int c = 0; c < p.channels; ++c) p.values[c].assign(static_cast<size_t>(cells), 0);
    constexpr int cellsPerTask = 256;
    pool.run((cells + cellsPerTask - 1) / cellsPerTask, [&](int task) {
        std::vector<uint16_t> row(static_cast<size_t>(columns.count) * f.channels);
        for (int cell = task * cellsPerTask; cell < std::min(cells, (task + 1) * cellsPerTask); ++cell) {
            float sum[3] = {};
            for (int r = cell * p.step; r < (cell + 1) * p.step; ++r) {
                unpackRow(frame, r, columns.first, columns.count, row.data());
                for (int i = 0; i < columns.count; ++i) {
                    if (bayer) sum[bayerChannel(f, columns.first + i, r)] += row[i];
                    else if (p.channels == 1) sum[0] += row[i];
                    else
                        for (int c = 0; c < 3; ++c) sum[f.redX ? 2 - c : c] += row[3 * i + c];
                }
            }
            for (int c = 0; c < p.channels; ++c) p.values[c][cell] = sum[c] / (static_cast<float>(columns.count) * (bayer ? c == 1 ? 1.0f : 0.5f : 1.0f));
        }
    });
    return p;
}
