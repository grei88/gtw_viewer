/**
 * @file videowriter.h
 * @brief Videos über Qt Multimedia.
 */
#pragma once

#include "analysis.h"
#include "recorder.h"

/// @brief Einstellungen für ein Video.
struct VideoOptions {
    double fps = 25;         ///< Bildrate beim Abspielen
    int maxWidth = 1920;     ///< Größere Bilder werden verkleinert
    int quality = 3;         ///< 0 (sehr niedrig) bis 4 (sehr hoch), siehe QMediaRecorder::Quality
    Tone tone;               ///< Kontrast und Farben wie in der Anzeige
    bool whole = true;       ///< Ganzes Bild statt area
    PixelRect area;          ///< Bereich
};

/// @brief Schreiber für ein Video (MP4, H.264). Gezeigt wird das Bild wie in der Anzeige, mit 8 Bit.
/// Kodiert wird auf der CPU, bei 1920 Pixeln Breite sind etwa 30 Bilder je Sekunde möglich.
/// @param path Datei @param options Einstellungen @return Der Schreiber
WriterFactory videoWriter(const QString& path, const VideoOptions& options);
