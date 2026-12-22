/**
 * @file synthetic.h
 * @brief Künstliche Bilder beliebiger Größe, um Anzeige und Speicher ohne Kamera zu messen.
 */
#pragma once

#include "frame.h"
#include "threadpool.h"

#include <algorithm>
#include <memory>
#include <thread>
#include <vector>

/**
 * @brief Schreibt einen Wert in gepackte Daten, Gegenstück zu unpackRow().
 * @param packing Lage der Bits
 * @param line    Daten, müssen vorher 0 sein
 * @param index   Nummer des Werts
 * @param value   Der Wert
 */
void packValue(Packing packing, uint8_t* line, uint64_t index, uint16_t value);

/**
 * @brief Bewegtes Testbild mit fester Bildrate.
 *
 * Jedes Bild wird vollständig in den Speicher geschrieben, am Cache vorbei. Das belastet den RAM ähnlich wie der
 * Empfang von einer Grabberkarte.
 */
class SyntheticSource : public FrameSource {
public:
    /**
     * @brief Fordert die Buffer an und zeichnet die Vorlage.
     * @param width   Breite
     * @param height  Höhe
     * @param format  Pixelformat
     * @param fps     Bildrate
     * @param buffers Zahl der Buffer
     */
    SyntheticSource(int width, int height, const PixelFormat& format, double fps, int buffers = 8);
    ~SyntheticSource() override;
    void start(FrameSink sink, ProblemSink problem) override;
    void stop() override;
    void setBufferMemory(uint64_t memory) override { wanted = memory ? static_cast<int>(std::clamp<uint64_t>(memory / bytes, 8, maxBuffers)) : normal; }
    int buffers() override { return wanted; }
    /// @brief Größe eines Bilds. @return Byte
    size_t frameBytes() const { return bytes; }

private:
    struct Shared;
    void work(std::stop_token token, const FrameSink& sink);
    void draw(uint8_t* out, uint64_t number);
    void allocate();

    int width;                            ///< Breite
    int height;                           ///< Höhe
    const PixelFormat& format;            ///< Pixelformat
    double fps;                           ///< Bildrate
    size_t stride;                        ///< Bytes je Zeile
    size_t bytes;                         ///< Bytes je Bild
    std::vector<uint8_t> pattern;         ///< Vorlage: die ersten Zeilen, danach wiederholt es sich
    std::shared_ptr<Shared> shared;       ///< Buffer, leben so lange wie das letzte Bild
    int normal;                           ///< Buffer ohne besonderen Wunsch
    int wanted;                           ///< Buffer ab dem nächsten Start
    ThreadPool pool{3};                   ///< Zum Schreiben der Bilder
    std::jthread thread;                  ///< Liefert die Bilder
};
