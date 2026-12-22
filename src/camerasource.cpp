/**
 * @file camerasource.cpp
 * @brief Umsetzung von CameraSource.
 */
#include "camerasource.h"

#include "convert.h"

#include <algorithm>
#include <vector>

namespace {

constexpr uint32_t waitMs = 1000;  // danach wird geprüft, ob die Kamera noch da ist

constexpr uint64_t normalMemory = uint64_t{512} << 20;

// So viele Buffer, dass kurze Pausen des Programms kein Bild kosten. Mindestens 8, höchstens maxBuffers.
uint32_t bufferCount(gtw::Camera& camera, uint64_t memory) {
    int64_t size = 0;
    if (gtw_get_int(camera.get(), "PayloadSize", &size) != GTW_OK || size <= 0) return 8;
    const uint64_t count = (memory ? memory : normalMemory) / static_cast<uint64_t>(size);
    return static_cast<uint32_t>(std::clamp<uint64_t>(count, 8, maxBuffers));
}

}

CameraSource::CameraSource(const gtw::CameraInfo& info) : device(info) {}

CameraSource::~CameraSource() {
    try {
        CameraSource::stop();
    } catch (const std::exception&) {  // nach einem Verbindungsverlust normal, die Aufnahme ist trotzdem beendet
    }
    const std::lock_guard lock(borrowed->mutex);
    // Hält noch jemand ein Bild, darf dessen Speicher nicht verschwinden. Dann lieber die Kamera offen lassen.
    if (borrowed->count) static_cast<void>(new gtw::Camera(std::move(device)));
}

void CameraSource::start(FrameSink sink, ProblemSink problem) {
    if (thread.joinable()) return;
    const uint32_t count = bufferCount(device, memory);
    device.start(count);
    allocated = static_cast<int>(count);
    deliver = std::move(sink);
    report = std::move(problem);
    thread = std::jthread([this](std::stop_token token) { work(token); });
}

void CameraSource::stop() {
    if (thread.joinable()) {
        thread.request_stop();
        gtw_cancel_wait(device.get());
        thread.join();
        replaceLast();
    }
    if (!device || !device.isRunning()) return;
    {
        // Eine Aufzeichnung schreibt ihre wartenden Bilder noch, das kann dauern. Aufgeben erst, wenn sich nichts mehr tut.
        std::unique_lock lock(borrowed->mutex);
        for (int before = -1; borrowed->count != 0 && borrowed->count != before;) {
            before = borrowed->count;
            borrowed->empty.wait_for(lock, std::chrono::seconds(5), [this] { return borrowed->count == 0; });
        }
    }
    try {
        device.stop();
    } catch (const gtw::Error& e) {
        if (e.status() == GTW_ERR_BUSY) throw;
        // Alles andere heißt: gestoppt, aber mit Fehler. Kamera danach nicht mehr als laufend führen.
        device.stop();
        throw;
    }
}

int CameraSource::buffers() { return device.isRunning() ? allocated : static_cast<int>(bufferCount(device, memory)); }

bool CameraSource::reachable() {
    int64_t value = 0;
    const gtw_status s = gtw_get_int(device.get(), "Width", &value);
    return s != GTW_ERR_IO && s != GTW_ERR_TIMEOUT && s != GTW_ERR_PRODUCER;
}

// Das letzte Bild soll nach dem Stop sichtbar bleiben, sein Buffer muss aber zurück.
void CameraSource::replaceLast() {
    const FramePtr old = last.lock();
    if (!old) return;
    Frame marked = *old;
    marked.repeated = true;
    deliver(copyFrame(marked));
}

void CameraSource::work(std::stop_token token) {
    while (!token.stop_requested()) {
        gtw::Image image;
        try {
            image = device.grab(waitMs);
        } catch (const gtw::Error& e) {
            if (token.stop_requested() || e.status() == GTW_ERR_ABORTED) continue;
            // Ohne Trigger kommen zu Recht keine Bilder. Erst ein Registerzugriff zeigt, ob die Kamera noch da ist.
            int64_t value = 0;
            const gtw_status s = e.status() == GTW_ERR_TIMEOUT ? gtw_get_int(device.get(), "Width", &value) : e.status();
            if (s == GTW_OK || s == GTW_ERR_TIMEOUT) continue;
            report(e.status() == GTW_ERR_TIMEOUT ? gtw_last_error() : e.what());
            return;
        }
        auto held = std::make_shared<gtw::Image>(std::move(image));
        auto* frame = new Frame;
        const gtw_frame_info& info = held->raw();
        frame->data = held->data();
        frame->size = held->size();
        frame->width = static_cast<int>(info.width);
        frame->height = static_cast<int>(info.height);
        frame->stride = info.stride;
        frame->code = info.pixel_format;
        frame->format = findPixelFormat(info.pixel_format);
        frame->id = info.frame_id;
        frame->timestamp = info.timestamp;
        frame->lost = info.lost_frames;
        frame->incomplete = info.is_incomplete != 0;
        {
            const std::lock_guard lock(borrowed->mutex);
            ++borrowed->count;
        }
        FramePtr shared(frame, [counter = borrowed, held = std::move(held)](const Frame* f) mutable {
            delete f;
            held.reset();  // gibt den Buffer zurück
            const std::lock_guard lock(counter->mutex);
            if (--counter->count == 0) counter->empty.notify_all();
        });
        last = shared;
        deliver(std::move(shared));
    }
}
