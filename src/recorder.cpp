/**
 * @file recorder.cpp
 * @brief Umsetzung der Aufzeichnung.
 */
#include "recorder.h"

#include "convert.h"

#include <QFileInfo>

namespace {

std::filesystem::path toPath(const QString& s) { return std::filesystem::path(s.toStdU16String()); }

class SequenceOutput : public FrameWriter {
public:
    SequenceOutput(const QString& path, const Frame& first, const QString& description) : writer(toPath(path), first, description.toStdString()) {}
    bool fits(const Frame& frame) const override { return writer.fits(frame); }
    void write(const FramePtr& frame, const SequenceEntry& entry) override { writer.write(*frame, entry); }
    void finish() override { writer.finish(); }
    uint64_t bytes() const override { return writer.bytes(); }

private:
    SequenceWriter writer;
};

class TiffOutput : public FrameWriter {
public:
    TiffOutput(const QString& path, const QString& d, bool c) : info(path), description(d.toStdString()), color(c) {}
    bool fits(const Frame&) const override { return true; }  // jede Datei steht für sich
    void write(const FramePtr& frame, const SequenceEntry&) override {
        if (!frame->drawable()) throw FileError("This pixel format cannot be saved as TIFF, record a sequence instead");
        const Raster r = color ? colorFrame(*frame, pool) : unpackFrame(*frame, pool);
        const QString name = QStringLiteral("%1/%2_%3.tif").arg(info.path(), info.completeBaseName()).arg(++number, 6, 10, QLatin1Char('0'));
        writeTiff(toPath(name), r.values.data(), r.width, r.height, r.channels, r.bits, description);
        total += r.values.size() * (r.bits > 8 ? 2 : 1);
    }
    void finish() override {}
    uint64_t bytes() const override { return total; }

private:
    QFileInfo info;
    std::string description;
    bool color;
    int number = 0;
    uint64_t total = 0;
    ThreadPool pool{4};
};

}

WriterFactory sequenceWriter(const QString& path, const QString& description) {
    return [=](const FramePtr& first) { return std::make_unique<SequenceOutput>(path, *first, description); };
}

WriterFactory tiffWriter(const QString& path, const QString& description, bool color) {
    return [=](const FramePtr&) { return std::make_unique<TiffOutput>(path, description, color); };
}

Recorder::Recorder(WriterFactory f, const RecordLimits& l) : factory(std::move(f)), limits(l) {
    thread = std::thread([this] { work(); });
}

Recorder::~Recorder() {
    finish();
    thread.join();
}

void Recorder::offer(const FramePtr& frame, bool wait) {
    if (!frame || frame->repeated) return;
    std::unique_lock lock(mutex);
    if (!state.accepting) return;
    const auto now = Clock::now();
    if (seen == 0) begin = now;
    // Was vor dem ersten Bild verloren ging, gehört nicht zur Aufzeichnung.
    if (seen > 0) {
        missing += frame->lost;
        state.lost += frame->lost;
    }
    if (limits.seconds > 0 && std::chrono::duration<double>(now - begin).count() >= limits.seconds) {
        state.accepting = false;
        lock.unlock();
        wake.notify_all();
        return;
    }
    end = now;
    if (seen++ % static_cast<uint64_t>(limits.every) != 0) return;
    if (wait) space.wait(lock, [this] { return queue.size() < limits.queue || !state.accepting; });
    if (!state.accepting) return;
    if (queue.size() >= limits.queue) {
        ++state.dropped;
        ++missing;
        return;
    }
    SequenceEntry entry;
    entry.id = frame->id;
    entry.timestamp = frame->timestamp;
    entry.hostTime = static_cast<uint64_t>(std::chrono::nanoseconds(now - begin).count());
    entry.missing = std::exchange(missing, 0);
    entry.flags = frame->incomplete ? 1 : 0;
    queue.push_back({frame, entry});
    ++state.accepted;
    if (limits.frames && state.accepted >= limits.frames) state.accepting = false;
    lock.unlock();
    wake.notify_all();
}

void Recorder::finish() {
    {
        const std::lock_guard lock(mutex);
        state.accepting = false;
    }
    wake.notify_all();
    space.notify_all();
}

RecordProgress Recorder::progress() const {
    const std::lock_guard lock(mutex);
    RecordProgress p = state;
    p.queued = queue.size();
    p.seconds = std::chrono::duration<double>(end - begin).count();
    return p;
}

void Recorder::work() {
    std::unique_ptr<FrameWriter> writer;
    QString error;
    std::unique_lock lock(mutex);
    try {
        for (;;) {
            wake.wait(lock, [this] { return !queue.empty() || !state.accepting; });
            if (queue.empty()) break;
            Item item = std::move(queue.front());
            queue.pop_front();
            lock.unlock();
            space.notify_all();
            if (!writer) writer = factory(item.frame);
            if (!writer->fits(*item.frame)) throw FileError("Image size or pixel format changed, recording stopped");
            writer->write(item.frame, item.entry);
            const uint64_t bytes = writer->bytes();
            item.frame.reset();  // Buffer zurück, bevor die Sperre wieder gehalten wird
            lock.lock();
            ++state.written;
            state.bytes = bytes;
        }
        lock.unlock();
        if (writer) writer->finish();
    } catch (const std::exception& e) {
        error = QString::fromUtf8(e.what());
        if (lock.owns_lock()) lock.unlock();
        // Was schon geschrieben ist, soll lesbar bleiben.
        try {
            if (writer) writer->finish();
        } catch (const std::exception&) {
        }
    }
    std::deque<Item> rest;  // außerhalb der Sperre freigeben
    {
        const std::lock_guard guard(mutex);
        state.accepting = false;
        rest.swap(queue);
        state.dropped += rest.size();
    }
    space.notify_all();
    rest.clear();
    writer.reset();
    emit finished(error);
}
