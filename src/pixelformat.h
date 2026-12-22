/**
 * @file pixelformat.h
 * @brief Aufbau der Pixelformate nach PFNC.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

/// @brief Wie die Bits eines Pixels im Speicher liegen.
enum class Packing {
    bytes8,   ///< 1 Byte je Wert
    bytes16,  ///< 2 Byte je Wert, Little Endian
    lsb10,    ///< Mono10p: 4 Pixel in 5 Byte
    lsb12,    ///< Mono12p: 2 Pixel in 3 Byte
    gev10,    ///< Mono10Packed nach GigE Vision: 2 Pixel in 3 Byte
    gev12     ///< Mono12Packed nach GigE Vision: 2 Pixel in 3 Byte
};

/// @brief Bedeutung der Werte.
enum class Colors { mono, bayer, rgb };

/// @brief Beschreibung eines Pixelformats.
struct PixelFormat {
    uint32_t code;          ///< Wert nach PFNC
    std::string_view name;  ///< Name nach PFNC
    Packing packing;        ///< Lage der Bits
    int bits;               ///< Gültige Bits je Wert
    Colors colors;          ///< Bedeutung
    int redX = 0;           ///< Bayer: Spalte von Rot im 2x2-Muster. RGB: Stelle von Rot im Pixel
    int redY = 0;           ///< Bayer: Zeile von Rot im 2x2-Muster
    int channels = 1;       ///< Werte je Pixel

    /// @brief Belegte Bits je Pixel. @return Zum Beispiel 12 bei Mono12p
    int storedBits() const { return static_cast<int>(code >> 16 & 0xFF); }
    /// @brief Größter Wert. @return Zum Beispiel 4095
    int maxValue() const { return (1 << bits) - 1; }
};

/// @brief Sucht ein Format. @param code Wert nach PFNC @return Das Format, nullptr wenn es nicht darstellbar ist
const PixelFormat* findPixelFormat(uint32_t code);
/// @brief Sucht ein Format. @param name Name nach PFNC @return Das Format oder nullptr
const PixelFormat* findPixelFormat(std::string_view name);
