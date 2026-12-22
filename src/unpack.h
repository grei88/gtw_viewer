/**
 * @file unpack.h
 * @brief Pixel einer Zeile als 16-Bit-Zahlen.
 */
#pragma once

#include "frame.h"

/**
 * @brief Entpackt einen Teil einer Zeile. Die Werte bleiben unverändert (rechtsbündig).
 * @param[in]  frame Das Bild, Frame::drawable() muss gelten
 * @param[in]  y     Zeile
 * @param[in]  x     Erstes Pixel
 * @param[in]  count Zahl der Pixel
 * @param[out] out   Speicher für count * channels Werte
 */
void unpackRow(const Frame& frame, int y, int x, int count, uint16_t* out);

/// @brief acc[i] += row[i]. @param[in,out] acc Summen @param[in] row Summanden @param[in] count Anzahl
void addRow(uint16_t* acc, const uint16_t* row, size_t count);

/// @brief Schaltet AVX2 ab, nur für Tests. @param allowed false rechnet ohne AVX2
void allowAvx2(bool allowed);

/// @cond Schnelle Teile in unpack_avx2.cpp. Sie liefern die Zahl der erledigten Werte, den Rest macht unpack.cpp.
namespace avx2 {
size_t from8(const uint8_t* in, uint16_t* out, size_t count);
size_t fromLsb10(const uint8_t* in, uint16_t* out, size_t count);
size_t fromLsb12(const uint8_t* in, uint16_t* out, size_t count);
size_t fromGev10(const uint8_t* in, uint16_t* out, size_t count);
size_t fromGev12(const uint8_t* in, uint16_t* out, size_t count);
size_t add(uint16_t* acc, const uint16_t* row, size_t count);
}
/// @endcond
