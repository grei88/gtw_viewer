/**
 * @file unpack_avx2.cpp
 * @brief Entpacken mit AVX2, je Durchlauf 16 Pixel. Wird nur auf passenden CPUs aufgerufen.
 */
#include <cstddef>
#include <cstdint>
#include <immintrin.h>

// unpack.h wird absichtlich nicht eingebunden: Dessen inline-Funktionen würden hier mit AVX2 übersetzt, und der Linker
// könnte diese Fassung auch für CPUs ohne AVX2 nehmen.
namespace avx2 {

namespace {

// Zwei Blöcke zu step Byte, einer je Hälfte. Gelesen werden step + 16 Byte.
__m256i load(const uint8_t* in, size_t step) {
    return _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(in))),
                                   _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + step)), 1);
}

void store(uint16_t* out, __m256i v) { _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), v); }

// 12 Byte je Hälfte -> 8 Worte (b0 b1)(b1 b2), jeweils niederwertiges Byte zuerst.
__m256i pairsLsb(__m256i v) {
    return _mm256_shuffle_epi8(v, _mm256_broadcastsi128_si256(_mm_setr_epi8(0, 1, 1, 2, 3, 4, 4, 5, 6, 7, 7, 8, 9, 10, 10, 11)));
}

// Wie oben, aber (b1 b0)(b1 b2): Das gemeinsame Byte steht immer unten.
__m256i pairsGev(__m256i v) {
    return _mm256_shuffle_epi8(v, _mm256_broadcastsi128_si256(_mm_setr_epi8(1, 0, 1, 2, 4, 3, 4, 5, 7, 6, 7, 8, 10, 9, 10, 11)));
}

}

size_t from8(const uint8_t* in, uint16_t* out, size_t count) {
    size_t i = 0;
    for (; i + 16 <= count; i += 16) store(out + i, _mm256_cvtepu8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i*>(in + i))));
    return i;
}

// i + 24: Es werden mehr Byte gelesen als gebraucht, sie müssen noch zu den Daten gehören.
size_t fromLsb10(const uint8_t* in, uint16_t* out, size_t count) {
    const __m256i order = _mm256_broadcastsi128_si256(_mm_setr_epi8(0, 1, 1, 2, 2, 3, 3, 4, 5, 6, 6, 7, 7, 8, 8, 9));
    const __m256i up = _mm256_set1_epi64x(0x0001000400100040);  // Bits an den oberen Rand: * 64, 16, 4, 1
    size_t i = 0;
    for (; i + 24 <= count; i += 16, in += 20) store(out + i, _mm256_srli_epi16(_mm256_mullo_epi16(_mm256_shuffle_epi8(load(in, 10), order), up), 6));
    return i;
}

size_t fromLsb12(const uint8_t* in, uint16_t* out, size_t count) {
    const __m256i mask = _mm256_set1_epi16(0x0FFF);
    size_t i = 0;
    for (; i + 24 <= count; i += 16, in += 24) {
        const __m256i v = pairsLsb(load(in, 12));
        store(out + i, _mm256_blend_epi16(_mm256_and_si256(v, mask), _mm256_srli_epi16(v, 4), 0xAA));
    }
    return i;
}

size_t fromGev10(const uint8_t* in, uint16_t* out, size_t count) {
    const __m256i high = _mm256_set1_epi16(0x03FC);
    const __m256i low = _mm256_set1_epi16(3);
    size_t i = 0;
    for (; i + 24 <= count; i += 16, in += 24) {
        const __m256i v = pairsGev(load(in, 12));
        const __m256i lsb = _mm256_blend_epi16(v, _mm256_srli_epi16(v, 4), 0xAA);
        store(out + i, _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(v, 6), high), _mm256_and_si256(lsb, low)));
    }
    return i;
}

size_t fromGev12(const uint8_t* in, uint16_t* out, size_t count) {
    const __m256i high = _mm256_set1_epi16(0x0FF0);
    const __m256i low = _mm256_set1_epi16(15);
    size_t i = 0;
    for (; i + 24 <= count; i += 16, in += 24) {
        const __m256i v = pairsGev(load(in, 12));
        const __m256i lsb = _mm256_blend_epi16(v, _mm256_srli_epi16(v, 4), 0xAA);
        store(out + i, _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(v, 4), high), _mm256_and_si256(lsb, low)));
    }
    return i;
}

size_t add(uint16_t* acc, const uint16_t* row, size_t count) {
    size_t i = 0;
    for (; i + 16 <= count; i += 16)
        store(acc + i, _mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(acc + i)), _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row + i))));
    return i;
}

}
