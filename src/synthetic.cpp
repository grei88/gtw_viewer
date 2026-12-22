/**
 * @file synthetic.cpp
 * @brief Umsetzung von SyntheticSource.
 */
#include "synthetic.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <emmintrin.h>
#include <mutex>

namespace {

constexpr int patternRows = 512;

// Kopiert am Cache vorbei, wie eine Grabberkarte per DMA schreibt.
void streamCopy(uint8_t* out, const uint8_t* in, size_t size) {
    size_t i = std::min(size, (16 - reinterpret_cast<uintptr_t>(out) % 16) % 16);
    std::memcpy(out, in, i);
    for (; i + 16 <= size; i += 16) _mm_stream_si128(reinterpret_cast<__m128i*>(out + i), _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + i)));
    std::memcpy(out + i, in + i, size - i);
}

}

void packValue(Packing packing, uint8_t* line, uint64_t index, uint16_t value) {
    const auto byte = [](int v) { return static_cast<uint8_t>(v); };
    switch (packing) {
    case Packing::bytes8: line[index] = byte(value); break;
    case Packing::bytes16:
        line[2 * index] = byte(value);
        line[2 * index + 1] = byte(value >> 8);
        break;
    case Packing::lsb10:
    case Packing::lsb12: {
        const uint64_t bit = index * (packing == Packing::lsb10 ? 10 : 12);
        const int v = value << (bit % 8);
        line[bit / 8] |= byte(v);
        line[bit / 8 + 1] |= byte(v >> 8);
        break;
    }
    case Packing::gev10:
    case Packing::gev12: {
        const int low = packing == Packing::gev10 ? 2 : 4;
        uint8_t* p = line + index / 2 * 3;
        p[index % 2 ? 2 : 0] = byte(value >> low);
        p[1] |= byte((value & ((1 << low) - 1)) << (index % 2 ? 4 : 0));
        break;
    }
    }
}

struct SyntheticSource::Shared {
    std::mutex mutex;
    std::vector<std::vector<uint8_t>> buffers;
    std::vector<int> free;
};

SyntheticSource::SyntheticSource(int w, int h, const PixelFormat& f, double rate, int buffers)
    : width(w), height(h), format(f), fps(rate), stride((static_cast<size_t>(w) * f.storedBits() + 7) / 8), bytes(stride * h), pattern(stride * patternRows), normal(buffers), wanted(buffers) {
    allocate();
    // Farbverlauf mit Kreisen, Periode 512 in beiden Richtungen.
    pool.run(patternRows, [&](int y) {
        uint8_t* line = pattern.data() + stride * y;
        for (int x = 0; x < width; ++x) {
            const double u = x % patternRows / 512.0;
            const double v = y / 512.0;
            const double r = std::hypot(u - 0.5, v - 0.5);
            const double ring = r < 0.45 ? 0.5 + 0.5 * std::cos(r * r * 400) : 0.15;
            const double rgb[3] = {ring * (0.3 + 0.7 * u), ring * (0.3 + 0.7 * v), ring * (1 - 0.6 * u)};
            for (int c = 0; c < format.channels; ++c) {
                double value = ring;
                if (format.colors == Colors::bayer) value = rgb[(x % 2 != format.redX) + (y % 2 != format.redY)];
                if (format.colors == Colors::rgb) value = rgb[format.redX ? 2 - c : c];
                packValue(format.packing, line, static_cast<uint64_t>(x) * format.channels + c, static_cast<uint16_t>(value * format.maxValue()));
            }
        }
    });
}

// Bilder, die noch jemand hält, behalten ihre alten Buffer.
void SyntheticSource::allocate() {
    if (shared && static_cast<int>(shared->buffers.size()) == wanted) return;
    shared = std::make_shared<Shared>();
    for (int i = 0; i < wanted; ++i) {
        shared->buffers.emplace_back(bytes);
        shared->free.push_back(i);
    }
}

SyntheticSource::~SyntheticSource() { SyntheticSource::stop(); }

void SyntheticSource::start(FrameSink sink, ProblemSink) {
    if (thread.joinable()) return;
    allocate();
    thread = std::jthread([this, sink = std::move(sink)](std::stop_token token) { work(token, sink); });
}

void SyntheticSource::stop() {
    if (!thread.joinable()) return;
    thread.request_stop();
    thread.join();
}

void SyntheticSource::draw(uint8_t* out, uint64_t number) {
    constexpr int rows = 64;
    pool.run((height + rows - 1) / rows, [&](int task) {
        for (int y = task * rows; y < std::min(height, (task + 1) * rows); ++y) streamCopy(out + stride * y, pattern.data() + stride * ((y + 2 * number) % patternRows), stride);
        _mm_sfence();
    });
}

void SyntheticSource::work(std::stop_token token, const FrameSink& sink) {
    using Clock = std::chrono::steady_clock;
    const auto begin = Clock::now();
    const auto period = std::chrono::duration<double>(1 / fps);
    uint64_t missing = 0;
    for (uint64_t number = 0; !token.stop_requested(); ++number) {
        const auto due = begin + std::chrono::duration_cast<Clock::duration>(period * static_cast<double>(number));
        int index = -1;
        if (Clock::now() < due + period) {  // sonst ist der Rechner zu langsam für diese Rate
            const std::lock_guard lock(shared->mutex);
            if (!shared->free.empty()) {
                index = shared->free.back();
                shared->free.pop_back();
            }
        }
        if (index < 0) {
            ++missing;
            std::this_thread::sleep_until(due);
            continue;
        }
        uint8_t* data = shared->buffers[index].data();
        draw(data, number);
        auto* frame = new Frame;
        frame->data = data;
        frame->size = bytes;
        frame->width = width;
        frame->height = height;
        frame->stride = stride;
        frame->code = format.code;
        frame->format = &format;
        frame->id = number;
        frame->timestamp = static_cast<uint64_t>(std::chrono::nanoseconds(Clock::now() - begin).count());
        frame->lost = missing;
        missing = 0;
        FramePtr owned(frame, [keep = shared, index](const Frame* f) {
            delete f;
            const std::lock_guard lock(keep->mutex);
            keep->free.push_back(index);
        });
        std::this_thread::sleep_until(due);
        sink(std::move(owned));
    }
}
