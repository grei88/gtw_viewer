/**
 * @file excerpt.h
 * @brief Holt aus einem Rohbild den sichtbaren Teil, bei Bedarf verkleinert.
 */
#pragma once

#include "frame.h"
#include "threadpool.h"

#include <vector>

/// @brief Ausschnitt eines Bilds, fertig für die Textur.
struct Excerpt {
    const PixelFormat* format = nullptr;  ///< Pixelformat des Bilds, nullptr ohne Bild
    int imageWidth = 0;         ///< Breite des ganzen Bilds
    int imageHeight = 0;        ///< Höhe des ganzen Bilds
    int x = 0;                  ///< Linker Rand im Bild
    int y = 0;                  ///< Oberer Rand im Bild
    int binning = 1;            ///< So viele Bildpixel je Richtung ergeben ein Pixel des Ausschnitts
    int width = 0;              ///< Breite des Ausschnitts
    int height = 0;             ///< Höhe des Ausschnitts
    float scale = 1;            ///< Texturwert (0 bis 1) mal scale: 1 entspricht dem größten Pixelwert
    std::vector<uint8_t> data;  ///< Mono und Bayer: 16 Bit je Pixel. RGB: 4 Byte (R, G, B, 255)
};

/**
 * @brief Holt einen Ausschnitt.
 *
 * Verkleinert wird durch Mitteln. Bei Bayer werden nur gleichfarbige Pixel gemittelt, das Muster bleibt erhalten. Unvollständige
 * Blöcke am rechten und unteren Bildrand entfallen.
 *
 * @param frame   Das Bild, Frame::drawable() muss gelten
 * @param left    Linker Rand, wird abgerundet
 * @param top     Oberer Rand, wird abgerundet
 * @param right   Rechter Rand (ausschließlich), wird aufgerundet
 * @param bottom  Unterer Rand (ausschließlich), wird aufgerundet
 * @param binning Verkleinerung, 1 bis 256
 * @param pool    Threads zum Rechnen
 * @param reuse   Speicher eines alten Ausschnitts, spart das Anfordern
 * @return Der Ausschnitt, mit Breite 0 wenn der Bereich leer ist
 */
Excerpt makeExcerpt(const FramePtr& frame, int left, int top, int right, int bottom, int binning, ThreadPool& pool, std::vector<uint8_t> reuse = {});
