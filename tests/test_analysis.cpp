/**
 * @file test_analysis.cpp
 * @brief Vergleicht Histogramm und Profile mit einer einfachen Rechnung Pixel für Pixel.
 */
#include "analysis.h"
#include "synthetic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, const char* what, std::string_view format, int a = 0) {
    if (ok) return;
    if (++failures < 30) std::printf("FEHLER %s, %.*s (%d)\n", what, static_cast<int>(format.size()), format.data(), a);
}

struct Picture {
    std::vector<uint8_t> data;
    std::vector<uint16_t> values;
    Frame frame;

    Picture(const PixelFormat& f, int width, int height) : values(static_cast<size_t>(width) * height * f.channels) {
        static std::mt19937 generator(3);
        const size_t stride = (static_cast<size_t>(width) * f.storedBits() + 7) / 8 + 3;
        data.assign(stride * height, 0);
        for (int y = 0; y < height; ++y)
            for (int i = 0; i < width * f.channels; ++i) {
                // Quadratisch verteilt, mit einigen gesättigten
                const double r = static_cast<double>(generator()) / 4294967296.0;
                const auto v = static_cast<uint16_t>(r > 0.97 ? f.maxValue() : r * r * f.maxValue());
                values[static_cast<size_t>(y) * width * f.channels + i] = v;
                packValue(f.packing, data.data() + stride * y, i, v);
            }
        frame.data = data.data();
        frame.size = data.size();
        frame.width = width;
        frame.height = height;
        frame.stride = stride;
        frame.format = &f;
    }
    int at(int x, int y, int c = 0) const { return values[(static_cast<size_t>(y) * frame.width + x) * frame.format->channels + c]; }
    // Alle Werte eines Kanals im Rechteck
    template <class F>
    void each(int x0, int y0, int x1, int y1, F&& use) const {
        const PixelFormat& f = *frame.format;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                if (f.colors == Colors::rgb)
                    for (int c = 0; c < 3; ++c) use(f.redX ? 2 - c : c, at(x, y, c), x, y);
                else if (f.colors == Colors::bayer) use((x % 2 != f.redX) + (y % 2 != f.redY), at(x, y), x, y);
                else use(0, at(x, y), x, y);
            }
    }
};

void checkHistogram(const PixelFormat& f, ThreadPool& pool) {
    const Picture p(f, 131, 97);
    const bool bayer = f.colors == Colors::bayer;
    for (const int step : {1, 3}) {
        const Histogram h = makeHistogram(p.frame, {8, 6, 121, 91}, step, pool);
        std::array<std::vector<uint64_t>, 3> want;
        for (auto& w : want) w.assign(static_cast<size_t>(f.maxValue()) + 1, 0);
        std::array<std::vector<double>, 3> all;
        p.each(8, 6, bayer ? 120 : 121, bayer ? 90 : 91, [&](int c, int v, int, int y) {
            if ((y - 6) / 2 % step) return;
            ++want[c][v];
            all[c].push_back(v);
        });
        const int channels = f.colors == Colors::mono ? 1 : 3;
        expect(h.channels == channels && h.maxValue == f.maxValue(), "Kanäle", f.name, step);
        std::vector<double> together;
        for (int c = 0; c < channels; ++c) {
            expect(h.counts[c] == want[c], "Häufigkeiten", f.name, step * 10 + c);
            double mean = 0;
            for (double v : all[c]) mean += v / static_cast<double>(all[c].size());
            double variance = 0;
            for (double v : all[c]) variance += (v - mean) * (v - mean) / static_cast<double>(all[c].size());
            const ChannelStats& s = h.stats[c];
            expect(std::abs(s.mean - mean) < 1e-6 * f.maxValue() && std::abs(s.deviation - std::sqrt(variance)) < 1e-6 * f.maxValue(), "Mittelwert, Streuung", f.name, c);
            const auto [low, high] = std::minmax_element(all[c].begin(), all[c].end());
            expect(s.minimum == *low && s.maximum == *high && s.count == all[c].size(), "Grenzen", f.name, c);
            const auto full = std::count(all[c].begin(), all[c].end(), static_cast<double>(f.maxValue()));
            expect(std::abs(s.saturated - static_cast<double>(full) / static_cast<double>(all[c].size())) < 1e-12, "gesättigt", f.name, c);
            together.insert(together.end(), all[c].begin(), all[c].end());
        }
        std::sort(together.begin(), together.end());
        for (const double q : {0.01, 0.5, 0.9}) {
            const auto index = static_cast<size_t>(std::ceil(q * static_cast<double>(together.size()))) - 1;
            expect(h.percentile(q) == together[index], "Perzentil", f.name, static_cast<int>(q * 100));
        }
    }
}

void checkProfiles(const PixelFormat& f, ThreadPool& pool) {
    const Picture p(f, 131, 97);
    const bool bayer = f.colors == Colors::bayer;
    const int step = bayer ? 2 : 1;
    const int channels = f.colors == Colors::mono ? 1 : 3;
    for (const int average : {1, 2, 5, 500})
        for (const int position : {0, 1, 50, 96, 1000}) {
            for (const bool horizontal : {true, false}) {
                const Profile r = horizontal ? rowProfile(p.frame, position, average) : columnProfile(p.frame, position, average, pool);
                const int length = horizontal ? 131 : 97;
                const int limit = horizontal ? 97 : 131;
                // Erwartetes Fenster quer zum Profil
                const int n = std::min(average, limit);
                int first = std::clamp(position - n / 2, 0, limit - n);
                int last = first + n;
                if (bayer) {
                    first = first / 2 * 2;
                    last = std::min((last + 1) / 2 * 2, limit / 2 * 2);
                    first = std::min(first, last - 2);
                }
                std::array<std::vector<double>, 3> sum, count;
                for (int c = 0; c < 3; ++c) {
                    sum[c].assign(static_cast<size_t>(length), 0);
                    count[c].assign(static_cast<size_t>(length), 0);
                }
                const int used = length / step * step;
                const auto add = [&](int c, int v, int x, int y) {
                    const int i = (horizontal ? x : y) / step;
                    sum[c][i] += v;
                    ++count[c][i];
                };
                if (horizontal) p.each(0, first, used, last, add);
                else p.each(first, 0, last, used, add);
                bool same = r.channels == channels && r.step == step;
                for (int c = 0; same && c < channels; ++c) {
                    same = r.values[c].size() == static_cast<size_t>(length / step);
                    for (size_t i = 0; same && i < r.values[c].size(); ++i) same = std::abs(r.values[c][i] - sum[c][i] / count[c][i]) < 1e-3 * f.maxValue();
                }
                expect(same, horizontal ? "waagrechtes Profil" : "senkrechtes Profil", f.name, average * 10000 + position);
            }
        }
}

}

int main() {
    ThreadPool pool;
    for (const char* name : {"Mono8", "Mono12", "Mono12p", "Mono16", "BayerGR8", "BayerRG12p", "BayerGB12Packed", "BayerBG10p", "RGB8", "BGR8"}) {
        const PixelFormat* f = findPixelFormat(std::string_view(name));
        checkHistogram(*f, pool);
        checkProfiles(*f, pool);
    }
    // Leere Bereiche und winzige Bilder dürfen nicht abstürzen.
    const PixelFormat& bayer = *findPixelFormat(std::string_view("BayerRG8"));
    const Picture tiny(bayer, 1, 1);
    expect(makeHistogram(tiny.frame, {0, 0, 1, 1}, 1, pool).channels == 0 && rowProfile(tiny.frame, 0, 1).channels == 0 && columnProfile(tiny.frame, 0, 1, pool).channels == 0, "1 Pixel", "BayerRG8");
    const Picture small(bayer, 40, 30);
    expect(makeHistogram(small.frame, {50, 50, 60, 60}, 1, pool).channels == 0 && makeHistogram(small.frame, {10, 10, 5, 5}, 1, pool).channels == 0, "leerer Bereich", "BayerRG8");
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
