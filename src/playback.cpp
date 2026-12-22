/**
 * @file playback.cpp
 * @brief Umsetzung der Wiedergabe.
 */
#include "playback.h"

#include <algorithm>
#include <chrono>

PlaybackControl::State PlaybackControl::state() const {
    const std::lock_guard lock(mutex);
    return current;
}

void PlaybackControl::setPlaying(bool on) {
    {
        const std::lock_guard lock(mutex);
        if (on && !current.playing && current.position + 1 >= current.count) {
            current.position = 0;
            jump = true;
        }
        current.playing = on;
    }
    wake.notify_all();
}

void PlaybackControl::seek(long long index) {
    {
        const std::lock_guard lock(mutex);
        if (!current.count) return;
        current.position = static_cast<size_t>(std::clamp<long long>(index, 0, static_cast<long long>(current.count) - 1));
        jump = true;
    }
    wake.notify_all();
}

void PlaybackControl::step(int delta) {
    setPlaying(false);
    seek(static_cast<long long>(state().position) + delta);
}

void PlaybackControl::setRate(double fps) {
    {
        const std::lock_guard lock(mutex);
        current.fps = std::clamp(fps, 0.1, 1000.0);
    }
    wake.notify_all();
}

void PlaybackControl::setLoop(bool on) {
    const std::lock_guard lock(mutex);
    current.loop = on;
}

double recordedRate(const SequenceReader& reader) {
    if (reader.size() < 2) return 25;
    const double seconds = static_cast<double>(reader.entry(reader.size() - 1).hostTime - reader.entry(0).hostTime) / 1e9;
    const double fps = static_cast<double>(reader.size() - 1) / seconds;
    return fps >= 0.1 && fps <= 1000 ? fps : 25;
}

PlaybackSource::PlaybackSource(const std::filesystem::path& path, std::shared_ptr<PlaybackControl> c) : reader(path), control(std::move(c)) {
    if (!reader.size()) throw FileError("The sequence contains no images");
    const std::lock_guard lock(control->mutex);
    control->current.count = reader.size();
    control->current.position = 0;
    control->current.fps = recordedRate(reader);
}

PlaybackSource::~PlaybackSource() { PlaybackSource::stop(); }

void PlaybackSource::start(FrameSink sink, ProblemSink problem) {
    if (thread.joinable()) return;
    {
        const std::lock_guard lock(control->mutex);
        control->jump = true;
    }
    thread = std::jthread([this, sink = std::move(sink), problem = std::move(problem)](std::stop_token token) { work(token, sink, problem); });
}

void PlaybackSource::stop() {
    if (!thread.joinable()) return;
    thread.request_stop();
    {
        const std::lock_guard lock(control->mutex);  // sonst könnte die Meldung vor dem Warten kommen
    }
    control->wake.notify_all();
    thread.join();
}

void PlaybackSource::work(std::stop_token token, const FrameSink& sink, const ProblemSink& problem) {
    using Clock = std::chrono::steady_clock;
    PlaybackControl& c = *control;
    auto shown = Clock::now();
    std::unique_lock lock(c.mutex);
    while (!token.stop_requested()) {
        if (!c.jump) {
            if (!c.current.playing) {
                c.wake.wait(lock);
                continue;
            }
            const auto due = shown + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1 / c.current.fps));
            if (Clock::now() < due) {
                c.wake.wait_until(lock, due);
                continue;
            }
            if (c.current.position + 1 < c.current.count) {
                ++c.current.position;
            } else if (c.current.loop && c.current.count > 1) {
                c.current.position = 0;
            } else {
                c.current.playing = false;
                continue;
            }
            // Den Takt halten, aber nach einer Pause nicht aufholen.
            shown = std::max(due, Clock::now() - std::chrono::milliseconds(100));
        } else {
            shown = Clock::now();
        }
        c.jump = false;
        const size_t position = c.current.position;
        lock.unlock();
        try {
            sink(reader.read(position));
        } catch (const std::exception& e) {
            problem(e.what());
            return;
        }
        lock.lock();
    }
}
