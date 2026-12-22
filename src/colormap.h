/**
 * @file colormap.h
 * @brief Kontrast und Falschfarben der Anzeige. Dieselbe Rechnung steht in shaders/view.frag.
 */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

/// @brief Wie Pixelwerte auf dem Bildschirm erscheinen. Die Daten selbst bleiben unverändert.
struct Tone {
    float black = 0;        ///< Dieser Wert (0 bis 1) wird schwarz
    float white = 1;        ///< Dieser Wert (0 bis 1) wird weiß
    float gamma = 1;        ///< Größer als 1 hellt mittlere Werte auf
    int map = 0;            ///< 0: Grau oder Farbe, 1: Viridis, 2: Inferno
    bool clipping = false;  ///< Über- und Unterbelichtung markieren

    /// @brief Rechnet einen Wert um. @param v Pixelwert, 0 bis 1 @return Helligkeit, 0 bis 1
    float apply(float v) const { return std::pow(std::clamp((v - black) / (white - black), 0.0f, 1.0f), 1 / gamma); }
};

/**
 * @brief Farbe zu einer Helligkeit.
 *
 * Viridis und Inferno steigen gleichmäßig in der Helligkeit. Ein Regenbogen täuscht dagegen Kanten vor, wo keine sind.
 * Näherung mit Polynomen von Matt Zucker (CC0).
 *
 * @param map Wie Tone::map
 * @param t   Helligkeit, 0 bis 1
 * @return Rot, Grün, Blau, 0 bis 1
 */
inline std::array<float, 3> colormap(int map, float t) {
    if (map == 0) return {t, t, t};
    static constexpr float viridis[7][3] = {{0.2777273f, 0.0054073f, 0.3340998f},    {0.1050930f, 1.4046135f, 1.3845902f},   {-0.3308618f, 0.2148476f, 0.0950952f},
                                            {-4.6342305f, -5.7991010f, -19.3324410f}, {6.2282699f, 14.1799334f, 56.6905526f}, {4.7763850f, -13.7451454f, -65.3530326f},
                                            {-5.4354559f, 4.6458526f, 26.3124352f}};
    static constexpr float inferno[7][3] = {{0.0002189f, 0.0016510f, -0.0194809f},     {0.1065134f, 0.5639564f, 3.9327124f},     {11.6024931f, -3.9728540f, -15.9423941f},
                                            {-41.7039961f, 17.4363989f, 44.3541452f}, {77.1629357f, -33.4023589f, -81.8073093f}, {-71.3194282f, 32.6260643f, 73.2095199f},
                                            {25.1311262f, -12.2426690f, -23.0703250f}};
    const auto& c = map == 1 ? viridis : inferno;
    std::array<float, 3> rgb{};
    for (int k = 0; k < 3; ++k) {
        float v = c[6][k];
        for (int i = 5; i >= 0; --i) v = v * t + c[i][k];
        rgb[k] = std::clamp(v, 0.0f, 1.0f);
    }
    return rgb;
}
