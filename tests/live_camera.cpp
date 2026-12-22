/**
 * @file live_camera.cpp
 * @brief Von Hand zu starten: viele Starts und Stops an einer echten Kamera.
 *
 * Aufruf: live_camera Producer.cti [Durchgänge]. Nimmt die erste freie Kamera und hält dabei Bilder fest wie die Anzeige.
 */
#include "camerasource.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <stdexcept>

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const int rounds = argc > 2 ? std::atoi(argv[2]) : 20;
    try {
        gtw::CameraInfo info;
        {
            gtw::detail::System system(argv[1]);
            for (const auto& c : system.cameras(argv[1], 1000))
                if (c.status == GTW_STATUS_READ_WRITE && info.id.empty()) info = c;
        }
        if (info.id.empty()) throw std::runtime_error("keine freie Kamera");
        std::mutex mutex;
        FramePtr held;
        std::atomic<uint64_t> frames{0};
        std::atomic<uint64_t> lost{0};
        std::atomic<uint64_t> copies{0};
        std::atomic<uint64_t> problems{0};
        CameraSource source(info);
        const FrameSink sink = [&](FramePtr f) {
            if (f->repeated) {
                ++copies;
            } else {
                ++frames;
                lost += f->lost;
            }
            const std::lock_guard lock(mutex);
            held = std::move(f);
        };
        const ProblemSink problem = [&](const std::string& text) {
            std::printf("Verbindung: %s\n", text.c_str());
            ++problems;
        };
        for (int i = 0; i < rounds; ++i) {
            const uint64_t before = frames;
            source.start(sink, problem);
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (frames < before + 3 && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            source.stop();
            if (frames < before + 3 || !held->repeated) throw std::runtime_error("Durchgang " + std::to_string(i) + ": zu wenige Bilder");
        }
        std::printf("%s %s: %d Durchgaenge, %llu Bilder, %llu verloren, %llu Kopien\n", info.model.c_str(), info.serial.c_str(), rounds,
                    static_cast<unsigned long long>(frames), static_cast<unsigned long long>(lost), static_cast<unsigned long long>(copies));
        return problems || copies != static_cast<uint64_t>(rounds) ? 1 : 0;
    } catch (const std::exception& e) {
        std::printf("FEHLER %s\n", e.what());
        return 1;
    }
}
