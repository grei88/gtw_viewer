/**
 * @file test_files.cpp
 * @brief Sequenzen, TIFF und die Umrechnung für Video.
 *
 * Aufruf: test_files [Ordner]. Mit Ordner bleiben dort Dateien für den Test des Python-Lesers liegen, und die Schreibrate
 * wird gemessen.
 */
#include "convert.h"
#include "sequencefile.h"
#include "synthetic.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string_view>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const char* what, std::string_view detail = {}, int a = 0) {
    if (ok) return;
    if (++failures < 30) std::printf("FEHLER %s, %.*s (%d)\n", what, static_cast<int>(detail.size()), detail.data(), a);
}

template <class F>
bool throws(F&& f) {
    try {
        f();
        return false;
    } catch (const FileError&) {
        return true;
    }
}

std::vector<uint8_t> load(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void save(const fs::path& p, const std::vector<uint8_t>& data) {
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

struct Held {
    Frame frame;
    std::vector<uint8_t> data;
};

FramePtr randomFrame(const char* name, int width, int height, bool dense, uint64_t id) {
    static std::mt19937 generator(5);
    const PixelFormat& f = *findPixelFormat(std::string_view(name));
    auto held = std::make_shared<Held>();
    const size_t bits = static_cast<size_t>(width) * f.storedBits();
    const size_t stride = dense && bits % 8 ? 0 : (bits + 7) / 8;
    held->data.resize(stride ? stride * height : (bits * height + 7) / 8);
    for (int y = 0; y < height; ++y)
        for (int i = 0; i < width * f.channels; ++i)
            packValue(f.packing, held->data.data() + stride * y, (stride ? 0 : static_cast<uint64_t>(y) * width * f.channels) + i, static_cast<uint16_t>(generator() & f.maxValue()));
    Frame& r = held->frame;
    r.data = held->data.data();
    r.size = held->data.size();
    r.width = width;
    r.height = height;
    r.stride = stride;
    r.format = &f;
    r.code = f.code;
    r.id = id;
    r.timestamp = id * 1000;
    return FramePtr(held, &held->frame);
}

void testSequence(const fs::path& folder) {
    const fs::path path = folder / u8"Größe ü.gtwseq";
    for (const auto& [format, width, height, dense] : {std::tuple("Mono8", 640, 480, false), std::tuple("Mono10p", 33, 17, true), std::tuple("BayerRG12p", 1000, 301, false), std::tuple("RGB8", 5, 3, false)}) {
        std::vector<FramePtr> frames;
        const std::string text(static_cast<size_t>(width) * 11, 'x');  // Beschreibung über mehrere Blöcke
        for (int i = 0; i < 5; ++i) frames.push_back(randomFrame(format, width, height, dense, 100 + 2 * i));
        {
            SequenceWriter writer(path, *frames[0], text);
            for (int i = 0; i < 5; ++i) {
                expect(writer.fits(*frames[i]), "fits", format);
                writer.write(*frames[i], {frames[i]->id, frames[i]->timestamp, static_cast<uint64_t>(i) * 7, static_cast<uint64_t>(i ? 1 : 0), i == 3 ? 1u : 0u, 0});
            }
            expect(!writer.fits(*randomFrame(format, width + 8, height, dense, 0)), "fits bei anderer Größe", format);
            writer.finish();
        }
        SequenceReader reader(path);
        expect(reader.isComplete() && reader.size() == 5 && reader.description() == text, "Kopf", format);
        for (const size_t i : {4u, 0u, 2u, 3u, 1u}) {
            const FramePtr f = reader.read(i);
            const Frame& want = *frames[i];
            expect(f->size == want.size && std::memcmp(f->data, want.data, want.size) == 0, "Daten", format, static_cast<int>(i));
            expect(f->width == width && f->height == height && f->stride == want.stride && f->format == want.format && f->id == want.id && f->timestamp == want.timestamp, "Angaben", format, static_cast<int>(i));
            expect(f->incomplete == (i == 3) && f->lost == (i ? 1u : 0u) && reader.entry(i).hostTime == i * 7, "Verzeichnis", format, static_cast<int>(i));
        }

        // Ohne Verzeichnis, wie nach einem Absturz: Die Bilder sind noch da.
        std::vector<uint8_t> data = load(path);
        SequenceHeader header;
        std::memcpy(&header, data.data(), sizeof header);
        std::vector<uint8_t> cut(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(header.headerSize + 3 * header.slotSize + 17));
        header.frameCount = header.indexOffset = 0;
        std::memcpy(cut.data(), &header, sizeof header);
        const fs::path broken = folder / "broken.gtwseq";
        save(broken, cut);
        {
            SequenceReader rest(broken);
            expect(!rest.isComplete() && rest.size() == 3 && std::memcmp(rest.read(2)->data, frames[2]->data, frames[2]->size) == 0, "abgebrochene Datei", format);
        }
    }
    // Beschädigte Köpfe dürfen weder abstürzen noch riesigen Speicher anfordern.
    std::vector<uint8_t> good = load(path);
    std::mt19937 generator(9);
    const fs::path fuzz = folder / "fuzz.gtwseq";
    int readable = 0;
    for (int i = 0; i < 400; ++i) {
        std::vector<uint8_t> bad = good;
        for (int k = 0; k < 3; ++k) bad[generator() % sizeof(SequenceHeader)] = static_cast<uint8_t>(generator());
        save(fuzz, bad);
        try {
            SequenceReader r(fuzz);
            for (size_t n = 0; n < std::min<size_t>(r.size(), 3); ++n) static_cast<void>(r.read(n)->drawable());
            ++readable;
        } catch (const FileError&) {
        }
    }
    expect(readable < 400, "beschädigte Dateien werden erkannt");
    save(fuzz, {1, 2, 3});
    expect(throws([&] { SequenceReader r(fuzz); }) && throws([&] { SequenceReader r(folder / "gibt es nicht"); }), "keine Sequenz");
    expect(throws([&] { DirectFile f(folder / "fehlt" / "x"); }), "Ordner fehlt");
}

uint32_t number(const std::vector<uint8_t>& d, size_t at, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(d[at + i]) << (8 * i);
    return v;
}

void testTiff(const fs::path& folder) {
    for (const int channels : {1, 3})
        for (const int bits : {8, 12, 16}) {
            std::vector<uint16_t> values(static_cast<size_t>(37) * 21 * channels);
            for (size_t i = 0; i < values.size(); ++i) values[i] = static_cast<uint16_t>(i * 7919 & ((1u << bits) - 1));
            const fs::path path = folder / ("t" + std::to_string(channels) + "_" + std::to_string(bits) + ".tif");
            writeTiff(path, values.data(), 37, 21, channels, bits, "{\"a\": 1}");
            const std::vector<uint8_t> d = load(path);
            uint32_t tags[300] = {};
            const uint32_t at = number(d, 4, 4);
            uint32_t before = 0;
            for (uint32_t i = 0; i < number(d, at, 2); ++i) {
                const size_t e = at + 2 + i * 12;
                const uint32_t tag = number(d, e, 2);
                expect(tag > before, "TIFF-Felder sortiert", {}, static_cast<int>(tag));
                before = tag;
                if (tag < 300) tags[tag] = number(d, e + 8, number(d, e + 2, 2) == 3 && number(d, e + 4, 4) == 1 ? 2 : 4);
            }
            const int bytes = bits > 8 ? 2 : 1;
            expect(d[0] == 'I' && d[2] == 42 && tags[256] == 37 && tags[257] == 21 && tags[277] == static_cast<uint32_t>(channels), "TIFF-Kopf", {}, bits);
            expect(tags[279] == values.size() * bytes && d.size() == tags[273] + tags[279], "TIFF-Größe", {}, bits);
            bool same = true;
            for (size_t i = 0; same && i < values.size(); ++i) same = number(d, tags[273] + i * bytes, bytes) == values[i];
            expect(same, "TIFF-Werte", {}, channels * 100 + bits);
        }
}

void testColor(ThreadPool& pool) {
    // Einfarbige Fläche: Nach der Umrechnung muss überall dieselbe Farbe stehen, auch am Rand.
    for (const char* name : {"BayerRG12p", "BayerGR8", "BayerGB16", "BayerBG10p", "RGB8", "BGR8", "Mono12"}) {
        const PixelFormat& f = *findPixelFormat(std::string_view(name));
        const int color[3] = {f.maxValue() * 3 / 4, f.maxValue() / 2, f.maxValue() / 5};
        auto held = std::make_shared<Held>();
        const int width = 24;
        const int height = 18;
        const size_t stride = (static_cast<size_t>(width) * f.storedBits() + 7) / 8;
        held->data.resize(stride * height);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                for (int c = 0; c < f.channels; ++c) {
                    int channel = 1;
                    if (f.colors == Colors::bayer) channel = (x % 2 != f.redX) + (y % 2 != f.redY);
                    if (f.colors == Colors::rgb) channel = f.redX ? 2 - c : c;
                    packValue(f.packing, held->data.data() + stride * y, static_cast<uint64_t>(x) * f.channels + c, static_cast<uint16_t>(color[channel]));
                }
        Frame& frame = held->frame;
        frame.data = held->data.data();
        frame.size = held->data.size();
        frame.width = width;
        frame.height = height;
        frame.stride = stride;
        frame.format = &f;
        const FramePtr shared(held, &held->frame);
        const bool mono = f.colors == Colors::mono;
        const Raster r = colorFrame(frame, pool);
        bool same = r.channels == (mono ? 1 : 3) && r.bits == f.bits;
        for (size_t i = 0; same && i < r.values.size(); ++i) same = r.values[i] == color[mono ? 1 : i % 3];
        expect(same, "colorFrame", name);
        for (const int limit : {100, 10}) {
            Tone tone;
            tone.gamma = 1.5f;
            const Picture p = renderFrame(shared, {0, 0, width, height}, limit, limit, tone, pool);
            expect(p.width % 2 == 0 && p.height % 2 == 0 && p.width <= limit && p.height <= limit && p.width >= 6, "Größe", name, limit);
            bool close = true;
            for (size_t i = 0; i < p.bgra.size(); i += 4)
                for (int k = 0; k < 3; ++k) {
                    const float want = tone.apply(static_cast<float>(color[mono ? 1 : k]) / static_cast<float>(f.maxValue())) * 255;
                    close = close && std::abs(static_cast<float>(p.bgra[i + 2 - k]) - want) <= 1.01f;
                }
            expect(close, "renderFrame", name, limit);
        }
        const FramePtr copy = copyFrame(frame);
        expect(copy->data != frame.data && std::memcmp(copy->data, frame.data, frame.size) == 0, "copyFrame", name);
    }
}

void measure(const fs::path& folder) {
    SyntheticSource source(14192, 10640, *findPixelFormat(std::string_view("BayerRG12p")), 1000, 1);
    FramePtr frame;
    source.start([&](FramePtr f) { frame = std::move(f); }, {});
    while (!frame) std::this_thread::yield();
    source.stop();
    const auto begin = std::chrono::steady_clock::now();
    int count = 0;
    {
        SequenceWriter writer(folder / "speed.gtwseq", *frame, "{}");
        for (; count < 40; ++count) writer.write(*frame, {});
        writer.finish();
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::printf("Schreiben: %.0f MB/s (%.1f GB)\n", static_cast<double>(frame->size) * count / 1e6 / seconds, static_cast<double>(frame->size) * count / 1e9);
    ThreadPool pool;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) static_cast<void>(renderFrame(frame, {0, 0, frame->width, frame->height}, 3840, 2160, {}, pool));
    std::printf("Videobild aus 151 MP: %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 10);
    fs::remove(folder / "speed.gtwseq");
}

}

int main(int argc, char** argv) {
    const fs::path folder = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / ("gtw_viewer_test_" + std::to_string(std::random_device{}()));
    fs::create_directories(folder);
    ThreadPool pool;
    testSequence(folder);
    testTiff(folder);
    testColor(pool);
    if (argc > 1) measure(folder);
    else fs::remove_all(folder);
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
