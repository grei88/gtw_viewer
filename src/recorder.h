/**
 * @file recorder.h
 * @brief Zeichnet Bilder auf: als Sequenz, einzelne TIFF-Dateien oder Video.
 */
#pragma once

#include "colormap.h"
#include "sequencefile.h"
#include "threadpool.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

/// @brief Schreibt Bilder in ein bestimmtes Format. Alle Aufrufe kommen aus einem Thread, Fehler sind Ausnahmen.
class FrameWriter {
public:
    virtual ~FrameWriter() = default;
    /// @brief Ob ein Bild zu den vorigen passt. @param frame Das Bild @return false bei anderer Größe oder anderem Format
    virtual bool fits(const Frame& frame) const = 0;
    /// @brief Schreibt ein Bild. @param frame Das Bild @param entry Angaben dazu
    virtual void write(const FramePtr& frame, const SequenceEntry& entry) = 0;
    /// @brief Schließt ab.
    virtual void finish() = 0;
    /// @brief Bisher geschrieben. @return Byte
    virtual uint64_t bytes() const = 0;
};

/// @brief Legt den Schreiber an, sobald das erste Bild da ist.
using WriterFactory = std::function<std::unique_ptr<FrameWriter>(const FramePtr& first)>;

/// @brief Schreiber für eine Sequenz. @param path Datei @param description Beschreibung als JSON @return Der Schreiber
WriterFactory sequenceWriter(const QString& path, const QString& description);
/// @brief Schreiber für einzelne TIFF-Dateien. @param path Name der Dateien, vor der Endung kommt eine laufende Nummer
/// @param description Text für jede Datei @param color Bayer in Farbe umrechnen @return Der Schreiber
WriterFactory tiffWriter(const QString& path, const QString& description, bool color);

/// @brief Wann eine Aufzeichnung endet und welche Bilder sie enthält.
struct RecordLimits {
    uint64_t frames = 0;    ///< Höchstzahl, 0 ohne Grenze
    double seconds = 0;     ///< Höchstdauer, 0 ohne Grenze
    int every = 1;          ///< Nur jedes so vielte Bild
    size_t queue = 8;       ///< So viele Bilder dürfen auf das Schreiben warten, jedes hält einen Buffer der Kamera fest
};

/// @brief Zwischenstand einer Aufzeichnung.
struct RecordProgress {
    uint64_t accepted = 0;  ///< Angenommene Bilder
    uint64_t written = 0;   ///< Geschriebene Bilder
    uint64_t dropped = 0;   ///< Nicht aufgezeichnet, weil das Schreiben nicht nachkam
    uint64_t lost = 0;      ///< Von der Kamera nicht angekommen
    size_t queued = 0;      ///< Wartende Bilder
    uint64_t bytes = 0;     ///< Geschriebene Byte
    double seconds = 0;     ///< Dauer der Aufnahme
    bool accepting = true;  ///< Es werden noch Bilder angenommen
};

/**
 * @brief Nimmt Bilder an und schreibt sie in einem eigenen Thread.
 *
 * Die Bilder werden nicht kopiert, die Warteschlange hält die Buffer der Kamera fest. Ist sie voll, wird ein Bild ausgelassen und
 * gezählt, die Aufnahme selbst läuft ungestört weiter.
 */
class Recorder : public QObject {
    Q_OBJECT

public:
    /// @brief Startet den Thread. @param factory Schreiber @param limits Grenzen
    Recorder(WriterFactory factory, const RecordLimits& limits);
    /// @brief Schreibt alles Wartende zu Ende und wartet darauf.
    ~Recorder() override;

    /// @brief Nimmt ein Bild an, aus jedem Thread. @param frame Das Bild @param wait Bei voller Warteschlange warten statt auslassen
    void offer(const FramePtr& frame, bool wait = false);
    /// @brief Nimmt keine Bilder mehr an. Wartende werden noch geschrieben, danach kommt finished().
    void finish();
    /// @brief Zwischenstand. @return Der Stand
    RecordProgress progress() const;

signals:
    /// @brief Alles geschrieben oder abgebrochen. @param error Fehlertext oder leer
    void finished(QString error);

private:
    struct Item {
        FramePtr frame;
        SequenceEntry entry;
    };
    using Clock = std::chrono::steady_clock;
    void work();

    WriterFactory factory;            ///< Legt den Schreiber an
    const RecordLimits limits;        ///< Grenzen
    mutable std::mutex mutex;         ///< Schützt alles bis state
    std::condition_variable wake;     ///< Neues Bild oder Ende
    std::condition_variable space;    ///< Platz in der Warteschlange
    std::deque<Item> queue;           ///< Wartende Bilder
    uint64_t seen = 0;                ///< Angebotene Bilder
    uint64_t missing = 0;             ///< Fehlende seit dem letzten angenommenen
    Clock::time_point begin{};        ///< Erstes Bild
    Clock::time_point end{};          ///< Letztes Bild
    RecordProgress state;             ///< Stand
    std::thread thread;               ///< Führt work() aus
};
