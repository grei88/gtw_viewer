/**
 * @file unpack.cpp
 * @brief Entpacken der Pixelformate, mit AVX2 wenn vorhanden.
 */
#include "unpack.h"

#include <cstring>

#ifdef _MSC_VER
#include <immintrin.h>
#include <intrin.h>
#endif

namespace {

bool detectAvx2() {
#ifdef _MSC_VER
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return false;
    __cpuid(r, 1);
    const bool osSaves = (r[2] & (1 << 27)) && (r[2] & (1 << 28)) && (_xgetbv(0) & 6) == 6;
    __cpuidex(r, 7, 0);
    return osSaves && (r[1] & (1 << 5));
#else
    return __builtin_cpu_supports("avx2");
#endif
}

const bool hasAvx2 = detectAvx2();
bool useAvx2 = hasAvx2;

// Ein Wert, index zählt ab line.
uint16_t valueAt(Packing packing, const uint8_t* line, uint64_t index) {
    switch (packing) {
    case Packing::bytes8: return line[index];
    case Packing::bytes16: return static_cast<uint16_t>(line[2 * index] | line[2 * index + 1] << 8);
    case Packing::lsb10: {
        const uint8_t* p = line + index * 10 / 8;
        return static_cast<uint16_t>((p[0] | p[1] << 8) >> (index * 10 % 8) & 0x3FF);
    }
    case Packing::lsb12: {
        const uint8_t* p = line + index * 12 / 8;
        return static_cast<uint16_t>((p[0] | p[1] << 8) >> (index * 12 % 8) & 0xFFF);
    }
    case Packing::gev10: {
        const uint8_t* p = line + index / 2 * 3;
        return static_cast<uint16_t>(index % 2 ? p[2] << 2 | (p[1] >> 4 & 3) : p[0] << 2 | (p[1] & 3));
    }
    case Packing::gev12: {
        const uint8_t* p = line + index / 2 * 3;
        return static_cast<uint16_t>(index % 2 ? p[2] << 4 | p[1] >> 4 : p[0] << 4 | (p[1] & 15));
    }
    }
    return 0;
}

}

void allowAvx2(bool allowed) { useAvx2 = allowed && hasAvx2; }

void unpackRow(const Frame& frame, int y, int x, int count, uint16_t* out) {
    const PixelFormat& f = *frame.format;
    // Ohne stride laufen die Pixel über die Zeilengrenzen hinweg lückenlos weiter.
    const uint8_t* line = frame.stride ? frame.data + static_cast<size_t>(y) * frame.stride : frame.data;
    uint64_t index = (frame.stride ? 0 : static_cast<uint64_t>(y) * frame.width) + x;
    index *= f.channels;
    const uint64_t end = index + static_cast<uint64_t>(count) * f.channels;

    if (f.packing == Packing::bytes16) {
        std::memcpy(out, line + 2 * index, static_cast<size_t>(end - index) * 2);
        return;
    }
    // Bis zum Anfang einer Gruppe einzeln, danach können die schnellen Fassungen übernehmen.
    const uint64_t group = f.packing == Packing::bytes8 ? 1 : f.packing == Packing::lsb10 ? 4 : 2;
    while (index < end && index % group) *out++ = valueAt(f.packing, line, index++);
    if (useAvx2 && index < end) {
        const auto left = static_cast<size_t>(end - index);
        size_t done = 0;
        switch (f.packing) {
        case Packing::bytes8: done = avx2::from8(line + index, out, left); break;
        case Packing::lsb10: done = avx2::fromLsb10(line + index / 4 * 5, out, left); break;
        case Packing::lsb12: done = avx2::fromLsb12(line + index / 2 * 3, out, left); break;
        case Packing::gev10: done = avx2::fromGev10(line + index / 2 * 3, out, left); break;
        case Packing::gev12: done = avx2::fromGev12(line + index / 2 * 3, out, left); break;
        case Packing::bytes16: break;
        }
        index += done;
        out += done;
    }
    while (index < end) *out++ = valueAt(f.packing, line, index++);
}

void addRow(uint16_t* acc, const uint16_t* row, size_t count) {
    for (size_t i = useAvx2 ? avx2::add(acc, row, count) : 0; i < count; ++i) acc[i] = static_cast<uint16_t>(acc[i] + row[i]);
}
