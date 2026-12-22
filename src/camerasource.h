/**
 * @file camerasource.h
 * @brief Bilder einer Kamera.
 */
#pragma once

#include "frame.h"

#include <gtw.hpp>

#include <condition_variable>
#include <mutex>
#include <thread>

/// @brief Eine offene Kamera als Bildquelle. Fehler sind Ausnahmen vom Typ gtw::Error.
class CameraSource : public FrameSource {
public:
    /// @brief Öffnet die Kamera. @param info Die Kamera
    explicit CameraSource(const gtw::CameraInfo& info);
    ~CameraSource() override;
    void start(FrameSink sink, ProblemSink problem) override;
    void stop() override;
    void setBufferMemory(uint64_t bytes) override { memory = bytes; }
    int buffers() override;
    bool reachable() override;
    /// @brief Die Kamera, für Features. @return Die Kamera
    gtw::Camera& camera() { return device; }

private:
    /// @brief Zählt die ausgeliehenen Bilder. gtw_stop verlangt alle zurück.
    struct Borrowed {
        std::mutex mutex;               ///< Schützt count
        std::condition_variable empty;  ///< count ist 0
        int count = 0;                  ///< Ausgeliehene Bilder
    };
    void work(std::stop_token token);
    void replaceLast();

    gtw::Camera device;                                              ///< Die Kamera
    std::shared_ptr<Borrowed> borrowed = std::make_shared<Borrowed>();///< Ausgeliehene Bilder
    std::weak_ptr<const Frame> last;                                 ///< Letztes Bild, solange es noch jemand hat
    FrameSink deliver;                                               ///< Empfänger
    ProblemSink report;                                              ///< Meldet eine verlorene Verbindung
    uint64_t memory = 0;                                             ///< Siehe setBufferMemory()
    int allocated = 0;                                               ///< Buffer der laufenden Aufnahme
    std::jthread thread;                                             ///< Aufnahme
};
