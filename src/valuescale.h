/**
 * @file valuescale.h
 * @brief Umrechnung zwischen Reglerstellung und Wert.
 */
#pragma once

#include <gtw.hpp>

#include <algorithm>
#include <cmath>

/// @brief Skala eines Reglers, bei sehr großen Bereichen logarithmisch.
struct ValueScale {
    double low = 0;            ///< Kleinster Wert
    double high = 1;           ///< Größter Wert
    double step = 0;           ///< Schrittweite ab low, 0 ohne
    bool logarithmic = false;  ///< Logarithmische Teilung

    /// @brief Skala mit passender Teilung. @param low Kleinster Wert @param high Größter Wert @param step Schrittweite oder 0
    static ValueScale between(double low, double high, double step = 0) { return {low, high, step, low > 0 && high / low >= 1000}; }
    /// @brief Skala eines Features. @param info Beschreibung vom Typ INT oder FLOAT mit Grenzen
    static ValueScale of(const gtw::FeatureInfo& info) {
        if (info.type == GTW_TYPE_FLOAT) return between(info.floatMin, info.floatMax);
        return between(static_cast<double>(info.intMin), static_cast<double>(info.intMax), static_cast<double>(std::max<int64_t>(1, info.intInc)));
    }
    /**
     * @brief Ob ein Regler für das Feature sinnvoll ist.
     * @param info Beschreibung
     * @return false ohne Grenzen, bei Adressen und Bitmustern und bei Bereichen, die nur durch das Register begrenzt sind
     */
    static bool suits(const gtw::FeatureInfo& info) {
        if (!info.hasRange || (info.type != GTW_TYPE_INT && info.type != GTW_TYPE_FLOAT)) return false;
        const bool meant = info.representation == GTW_REPRESENTATION_LINEAR || info.representation == GTW_REPRESENTATION_LOGARITHMIC;
        if (!meant && info.representation != GTW_REPRESENTATION_PURE_NUMBER) return false;
        const ValueScale s = of(info);
        return std::isfinite(s.low) && std::isfinite(s.high) && s.high > s.low && (meant || s.high - s.low < 2147483647.0);
    }

    /// @brief Wert zu einer Stellung. @param t Stellung, 0 bis 1 @return Zulässiger Wert
    double value(double t) const {
        t = std::clamp(t, 0.0, 1.0);
        double v = logarithmic ? low * std::pow(high / low, t) : low + (high - low) * t;
        if (step > 0) {
            v = low + std::round((v - low) / step) * step;
            if (v > high) v -= step;
        } else if (v != 0 && t > 0 && t < 1) {
            // Vier gültige Stellen genügen für einen Regler, sonst stehen dort Zahlen wie 12345,678901.
            const double unit = std::pow(10, std::floor(std::log10(std::abs(v))) - 3);
            v = std::round(v / unit) * unit;
        }
        return std::clamp(v, low, high);
    }
    /// @brief Stellung zu einem Wert. @param v Der Wert @return 0 bis 1
    double position(double v) const {
        if (high <= low) return 0;
        const double c = std::clamp(v, low, high);
        return logarithmic ? std::log(c / low) / std::log(high / low) : (c - low) / (high - low);
    }
};
