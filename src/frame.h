/**
 * @file frame.h
 * @brief Ein Bild im Speicher und die Schnittstelle der Bildquellen.
 */
#pragma once

#include "pixelformat.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

/// @brief Höchstzahl der Buffer. Mit sehr vielen kleinen Buffern meldete ein Producer Fehler, und Windows stürzte in einem Treiber ab.
constexpr int maxBuffers = 64;

/// @brief Ein Bild. Die Daten gehören der Quelle und bleiben gültig, solange es einen Verweis auf das Bild gibt.
struct Frame {
    const uint8_t* data = nullptr;        ///< Erstes Pixel
    size_t size = 0;                      ///< Bytes ab data
    int width = 0;                        ///< Breite in Pixeln
    int height = 0;                       ///< Höhe in Pixeln
    size_t stride = 0;                    ///< Bytes von Zeile zu Zeile, 0 wenn Zeilen nicht an Bytegrenzen beginnen
    uint32_t code = 0;                    ///< Pixelformat nach PFNC
    const PixelFormat* format = nullptr;  ///< Beschreibung dazu, nullptr wenn es nicht darstellbar ist
    uint64_t id = 0;                      ///< Bildnummer
    uint64_t timestamp = 0;               ///< Zeitstempel der Quelle
    uint64_t lost = 0;                    ///< Verlorene Bilder seit dem vorigen
    bool incomplete = false;              ///< Teile fehlen
    bool repeated = false;                ///< Nur eine Kopie des vorigen Bilds, nicht mitzählen

    /// @brief Ob data für alle Pixel reicht. @return false bei unbekanntem Format oder zu wenig Daten
    bool drawable() const {
        if (!data || !format || width < 1 || height < 1) return false;
        const uint64_t line = static_cast<uint64_t>(width) * format->storedBits();
        const uint64_t bits = stride ? (static_cast<uint64_t>(height) - 1) * stride * 8 + line : line * height;
        return (!stride || stride * 8 >= line) && size >= (bits + 7) / 8;
    }
};

/// @brief Geteilter Verweis. Mit dem letzten geht der Buffer an die Quelle zurück.
using FramePtr = std::shared_ptr<const Frame>;

/// @brief Empfänger für Bilder, wird im Thread der Quelle aufgerufen und darf nicht blockieren.
using FrameSink = std::function<void(FramePtr)>;

/// @brief Meldet aus dem Thread der Quelle, dass keine Bilder mehr kommen, mit dem Grund.
using ProblemSink = std::function<void(const std::string&)>;

/// @brief Liefert Bilder: Kamera oder künstlich, später auch gespeicherte Sequenzen.
class FrameSource {
public:
    virtual ~FrameSource() = default;
    /// @brief Startet einen eigenen Thread. @param sink Empfänger der Bilder @param problem Empfänger für eine verlorene Verbindung
    virtual void start(FrameSink sink, ProblemSink problem) = 0;
    /**
     * @brief Stoppt und wartet auf den Thread.
     *
     * Braucht die Quelle ihre Buffer zurück, schickt sie vorher eine Kopie des letzten Bilds (Frame::repeated). Die Empfänger
     * müssen ihre älteren Bilder dann freigeben.
     */
    virtual void stop() = 0;
    /// @brief Speicher für Buffer, wirkt ab dem nächsten Start, höchstens maxBuffers Stück. @param bytes Größe, 0 für die Voreinstellung
    virtual void setBufferMemory(uint64_t bytes) { static_cast<void>(bytes); }
    /// @brief Zahl der Buffer. @return Anzahl beim laufenden oder nächsten Start
    virtual int buffers() { return 8; }
    /// @brief Ob die Quelle noch antwortet. @return false nach einem Verbindungsverlust
    virtual bool reachable() { return true; }
};
