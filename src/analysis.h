/**
 * @file analysis.h
 * @brief Histogramm und Profile aus Rohbildern.
 */
#pragma once

#include "frame.h"
#include "threadpool.h"

#include <array>
#include <cstdint>
#include <vector>

/// @brief Kennzahlen eines Kanals.
struct ChannelStats {
    uint64_t count = 0;    ///< Gezählte Pixel
    double mean = 0;       ///< Mittelwert
    double deviation = 0;  ///< Standardabweichung
    int minimum = 0;       ///< Kleinster Wert
    int maximum = 0;       ///< Größter Wert
    double saturated = 0;  ///< Anteil der Pixel mit dem größtmöglichen Wert, 0 bis 1
};

/// @brief Häufigkeit jedes Pixelwerts. Bei Bayer und RGB je Farbe.
struct Histogram {
    int channels = 0;                             ///< 1 bei Graustufen, 3 bei Farbe (R, G, B), 0 ohne Bild
    int maxValue = 0;                             ///< Größter möglicher Wert
    int rowStep = 1;                              ///< Nur jedes so vielte Zeilenpaar wurde gezählt
    std::array<std::vector<uint64_t>, 3> counts;  ///< Je Kanal maxValue + 1 Werte
    std::array<ChannelStats, 3> stats;            ///< Kennzahlen je Kanal

    /**
     * @brief Wert, unter dem ein Anteil aller Pixel liegt, über alle Kanäle zusammen.
     * @param fraction Anteil, 0 bis 1
     * @return Der Pixelwert
     */
    int percentile(double fraction) const;
};

/// @brief Rechteck in Bildpixeln, rechts und unten ausschließlich.
struct PixelRect {
    int left = 0;    ///< Linker Rand
    int top = 0;     ///< Oberer Rand
    int right = 0;   ///< Rechter Rand
    int bottom = 0;  ///< Unterer Rand
};

/**
 * @brief Zählt die Pixelwerte.
 * @param frame   Das Bild, Frame::drawable() muss gelten
 * @param area    Bereich, wird auf das Bild und bei Bayer auf ganze 2x2-Blöcke begrenzt
 * @param rowStep Nur jedes so vielte Zeilenpaar zählen, 1 zählt alles
 * @param pool    Threads zum Rechnen
 * @return Das Histogramm, bei leerem Bereich mit 0 Kanälen
 */
Histogram makeHistogram(const Frame& frame, const PixelRect& area, int rowStep, ThreadPool& pool);

/// @brief Werte entlang einer Zeile oder Spalte. Bei Bayer steht jeder Wert für einen 2x2-Block.
struct Profile {
    int channels = 0;                          ///< Wie bei Histogram
    int maxValue = 0;                          ///< Größter möglicher Wert
    int step = 1;                              ///< Bildpixel je Wert, bei Bayer 2
    std::array<std::vector<float>, 3> values;  ///< Je Kanal die Werte vom Bildrand an
};

/**
 * @brief Waagrechtes Profil.
 * @param frame   Das Bild, Frame::drawable() muss gelten
 * @param y       Zeile
 * @param average Über so viele Zeilen rund um y mitteln
 * @return Das Profil über die ganze Bildbreite
 */
Profile rowProfile(const Frame& frame, int y, int average);
/**
 * @brief Senkrechtes Profil.
 * @param frame   Das Bild, Frame::drawable() muss gelten
 * @param x       Spalte
 * @param average Über so viele Spalten rund um x mitteln
 * @param pool    Threads zum Rechnen
 * @return Das Profil über die ganze Bildhöhe
 */
Profile columnProfile(const Frame& frame, int x, int average, ThreadPool& pool);
