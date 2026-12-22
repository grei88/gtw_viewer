/**
 * @file analyzer.cpp
 * @brief Umsetzung von Analyzer.
 */
#include "analyzer.h"

#include <algorithm>

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto frameInterval = std::chrono::milliseconds(100);
constexpr auto requestInterval = std::chrono::milliseconds(25);
constexpr auto quietTime = std::chrono::milliseconds(400);
constexpr double livePixels = 20e6;

}

Analyzer::Analyzer(QObject* parent) : QObject(parent) {
    thread = std::thread([this] { work(); });
}

Analyzer::~Analyzer() {
    {
        const std::lock_guard lock(mutex);
        quit = true;
    }
    wake.notify_all();
    thread.join();
}

void Analyzer::setFrame(FramePtr frame) {
    if (frame && !frame->drawable()) return;
    FramePtr old;  // außerhalb der Sperre freigeben
    {
        const std::lock_guard lock(mutex);
        old = std::exchange(latest, std::move(frame));
        newFrame = latest != nullptr;
    }
    wake.notify_all();
}

void Analyzer::setRequest(const AnalysisRequest& r) {
    {
        const std::lock_guard lock(mutex);
        request = r;
        newRequest = true;
    }
    wake.notify_all();
}

void Analyzer::work() {
    auto last = Clock::now() - std::chrono::hours(1);
    bool partial = false;  // das letzte Histogramm war nicht vollständig
    std::unique_lock lock(mutex);
    while (!quit) {
        const bool wanted = latest && (request.histogram || request.profiles);
        if (!wanted) {
            newRequest = false;
            wake.wait(lock);
            continue;
        }
        const auto now = Clock::now();
        const auto due = newRequest ? last + requestInterval : newFrame ? last + frameInterval : partial ? last + quietTime : Clock::time_point::max();
        if (due == Clock::time_point::max()) {
            wake.wait(lock);
            continue;
        }
        if (now < due) {
            wake.wait_until(lock, due);
            continue;
        }
        const bool live = newFrame && !latest->repeated;
        const bool complete = !newFrame && !newRequest;
        FramePtr frame = latest;
        const AnalysisRequest r = request;
        newFrame = newRequest = false;
        last = now;
        lock.unlock();

        auto result = std::make_shared<AnalysisResult>();
        const PixelRect area = r.whole ? PixelRect{0, 0, frame->width, frame->height} : r.area;
        int rowStep = 1;
        if (r.histogram) {
            const double pixels = std::max(0.0, static_cast<double>(area.right - area.left)) * std::max(0, area.bottom - area.top);
            if ((live || partial) && !complete) rowStep = std::max(1, static_cast<int>(std::ceil(pixels / livePixels)));
            result->histogram = makeHistogram(*frame, area, rowStep, pool);
        }
        if (r.profiles) {
            result->cross = {std::clamp(r.cross.x() < 0 ? frame->width / 2 : r.cross.x(), 0, frame->width - 1), std::clamp(r.cross.y() < 0 ? frame->height / 2 : r.cross.y(), 0, frame->height - 1)};
            result->row = rowProfile(*frame, result->cross.y(), r.average);
            result->column = columnProfile(*frame, result->cross.x(), r.average, pool);
        }
        frame.reset();
        emit ready(result);
        lock.lock();
        partial = rowStep > 1;
    }
}
