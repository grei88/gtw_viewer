/**
 * @file playback.h
 * @brief Gespeicherte Sequenz als Bildquelle.
 */
#pragma once

#include "sequencefile.h"

#include <condition_variable>
#include <mutex>
#include <thread>

/// @brief Steuerung der Wiedergabe, aus jedem Thread bedienbar.
class PlaybackControl {
public:
    /// @brief Aktueller Stand.
    struct State {
        size_t position = 0;  ///< Gezeigtes Bild
        size_t count = 0;     ///< Zahl der Bilder
        bool playing = true;  ///< Läuft
        bool loop = true;     ///< Am Ende von vorn beginnen
        double fps = 25;      ///< Bilder je Sekunde
    };
    /// @brief Der Stand. @return Kopie
    State state() const;
    /// @brief Wiedergabe oder Pause. Am Ende beginnt die Wiedergabe von vorn. @param on Wiedergabe
    void setPlaying(bool on);
    /// @brief Zeigt ein Bild. @param index Nummer, wird begrenzt
    void seek(long long index);
    /// @brief Zeigt ein Bild weiter vorn oder hinten und hält an. @param delta Abstand
    void step(int delta);
    /// @brief Geschwindigkeit. @param fps Bilder je Sekunde
    void setRate(double fps);
    /// @brief Endlos. @param on Ein oder aus
    void setLoop(bool on);

private:
    friend class PlaybackSource;
    mutable std::mutex mutex;      ///< Schützt alles
    std::condition_variable wake;  ///< Etwas hat sich geändert
    State current;                 ///< Stand
    bool jump = true;              ///< position ist noch nicht gezeigt
};

/// @brief Spielt eine Sequenz ab.
class PlaybackSource : public FrameSource {
public:
    /// @brief Öffnet die Datei. @param path Name @param control Steuerung, bekommt Zahl der Bilder und ursprüngliche Bildrate @throws FileError
    PlaybackSource(const std::filesystem::path& path, std::shared_ptr<PlaybackControl> control);
    ~PlaybackSource() override;
    void start(FrameSink sink, ProblemSink problem) override;
    void stop() override;

private:
    void work(std::stop_token token, const FrameSink& sink, const ProblemSink& problem);

    SequenceReader reader;                     ///< Die Datei
    std::shared_ptr<PlaybackControl> control;  ///< Steuerung
    std::jthread thread;                       ///< Liest und liefert
};

/// @brief Bildrate der Aufzeichnung laut Empfangszeiten. @param reader Die Sequenz @return Bilder je Sekunde, 25 wenn unbekannt
double recordedRate(const SequenceReader& reader);
