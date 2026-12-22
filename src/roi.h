/**
 * @file roi.h
 * @brief Bildausschnitt der Kamera: Grenzen, Schrittweiten und Ziehen mit der Maus.
 */
#pragma once

/// @brief Ausschnitt in Sensorpixeln.
struct Roi {
    int x = 0;       ///< Linker Rand
    int y = 0;       ///< Oberer Rand
    int width = 0;   ///< Breite
    int height = 0;  ///< Höhe

    bool operator==(const Roi&) const = default;
    /// @brief Ob es einen Ausschnitt gibt. @return false ohne Fläche
    bool valid() const { return width > 0 && height > 0; }
};

/// @brief Was die Kamera in einer Richtung erlaubt.
struct RoiAxis {
    int total = 0;     ///< Größe des Sensors
    int minSize = 1;   ///< Kleinste Größe
    int sizeStep = 1;  ///< Schrittweite der Größe
    int posStep = 1;   ///< Schrittweite der Lage

    bool operator==(const RoiAxis&) const = default;
};

/// @brief Was die Kamera erlaubt.
struct RoiLimits {
    RoiAxis horizontal;  ///< Breite und OffsetX
    RoiAxis vertical;    ///< Höhe und OffsetY

    bool operator==(const RoiLimits&) const = default;
    /// @brief Ob die Grenzen bekannt sind. @return false ohne Kamera
    bool valid() const { return horizontal.total > 0 && vertical.total > 0; }
    /// @brief Der größte Ausschnitt. @return Ganzer Sensor, auf die Schrittweite abgerundet
    Roi full() const;
};

/// @brief Seiten, die beim Ziehen mitgehen, als Bits. Alle vier verschieben den Ausschnitt.
enum RoiEdge {
    roiLeft = 1,                                   ///< Linker Rand
    roiRight = 2,                                  ///< Rechter Rand
    roiTop = 4,                                    ///< Oberer Rand
    roiBottom = 8,                                 ///< Unterer Rand
    roiMove = roiLeft | roiRight | roiTop | roiBottom  ///< Ganzer Ausschnitt
};

/// @brief Nächster zulässiger Ausschnitt. @param wanted Gewünscht @param limits Grenzen @return Immer zulässig, wenn limits gültig ist
Roi snapRoi(const Roi& wanted, const RoiLimits& limits);

/**
 * @brief Zieht einen Ausschnitt.
 * @param start  Zulässiger Ausschnitt zu Beginn des Ziehens
 * @param edges  Welche Seiten mitgehen, Werte aus RoiEdge
 * @param dx     Weg nach rechts in Sensorpixeln
 * @param dy     Weg nach unten in Sensorpixeln
 * @param limits Grenzen
 * @return Der neue Ausschnitt, immer zulässig. Festgehaltene Ränder bleiben stehen, soweit die Schrittweiten es erlauben
 */
Roi dragRoi(const Roi& start, int edges, int dx, int dy, const RoiLimits& limits);
