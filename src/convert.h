/**
 * @file convert.h
 * @brief Bilder kopieren, in Farbe umrechnen und so aufbereiten, wie die Anzeige sie zeigt.
 */
#pragma once

#include "analysis.h"
#include "colormap.h"
#include "excerpt.h"

#include <vector>

/// @brief Eigenständige Kopie, unabhängig von der Quelle. @param frame Das Bild @return Die Kopie
FramePtr copyFrame(const Frame& frame);

/// @brief Entpacktes Bild mit 16 Bit je Wert, Zeilen ohne Lücken.
struct Raster {
    int width = 0;                 ///< Breite
    int height = 0;                ///< Höhe
    int channels = 1;              ///< 1 oder 3 (R, G, B)
    int bits = 8;                  ///< Gültige Bits je Wert, rechtsbündig
    std::vector<uint16_t> values;  ///< Die Werte
};

/// @brief Entpackt ein Bild unverändert, Bayer bleibt als Muster erhalten. @param frame Das Bild @param pool Threads @return Das Bild
Raster unpackFrame(const Frame& frame, ThreadPool& pool);
/// @brief Wie unpackFrame(), aber Bayer in Farbe umgerechnet (bilinear, wie die Anzeige). @param frame Das Bild @param pool Threads @return Das Bild
Raster colorFrame(const Frame& frame, ThreadPool& pool);

/// @brief Bild mit 8 Bit für Video und Bildschirm.
struct Picture {
    int width = 0;              ///< Breite, immer gerade
    int height = 0;             ///< Höhe, immer gerade
    std::vector<uint8_t> bgra;  ///< Blau, Grün, Rot, 255 je Pixel
};

/**
 * @brief Rechnet ein Bild um, wie die Anzeige es zeigt: mit Kontrast, Gamma und Falschfarben.
 * @param frame     Das Bild, Frame::drawable() muss gelten
 * @param area      Bereich
 * @param maxWidth  Größte Breite, größere Bilder werden durch Mitteln verkleinert
 * @param maxHeight Größte Höhe
 * @param tone      Kontrast und Farben
 * @param pool      Threads
 * @return Das Bild, leer wenn der Bereich zu klein ist
 */
Picture renderFrame(const FramePtr& frame, const PixelRect& area, int maxWidth, int maxHeight, const Tone& tone, ThreadPool& pool);
