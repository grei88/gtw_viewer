/**
 * @file videowriter.cpp
 * @brief Umsetzung der Videoausgabe.
 */
#include "videowriter.h"

#include "convert.h"

#include <QFile>
#include <QFileInfo>
#include <QMediaCaptureSession>
#include <QMediaFormat>
#include <QMediaRecorder>
#include <QSemaphore>
#include <QThread>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoFrameInput>

#include <cstring>
#include <deque>

namespace {

constexpr int maxWaiting = 4;         // Bilder zwischen Schreib-Thread und Kodierer
constexpr int patienceMs = 20000;     // so lange darf der Kodierer für ein Bild brauchen

/// @brief Kodierer in einem eigenen Thread mit Ereignisschleife, denn Qt Multimedia arbeitet mit Signalen.
class Encoder {
public:
    Encoder(const QString& path, QSize size, const VideoOptions& options) : format(size, QVideoFrameFormat::Format_BGRA8888) {
        format.setStreamFrameRate(options.fps);
        thread.setObjectName("Video");
        worker.moveToThread(&thread);
        thread.start();
        call([&] {
            recorder = std::make_unique<QMediaRecorder>();
            session = std::make_unique<QMediaCaptureSession>();
            input = std::make_unique<QVideoFrameInput>(format);
            QMediaFormat file(QMediaFormat::MPEG4);
            file.setVideoCodec(QMediaFormat::VideoCodec::H264);  // H.265 fehlt im FFmpeg von Qt, es nähme stillschweigend H.264
            recorder->setMediaFormat(file);
            recorder->setOutputLocation(QUrl::fromLocalFile(path));
            recorder->setVideoResolution(size);
            recorder->setVideoFrameRate(options.fps);
            recorder->setQuality(static_cast<QMediaRecorder::Quality>(options.quality));
            recorder->setAutoStop(true);
            session->setVideoFrameInput(input.get());
            session->setRecorder(recorder.get());
            QObject::connect(input.get(), &QVideoFrameInput::readyToSendVideoFrame, &worker, [this] { pump(); });
            QObject::connect(recorder.get(), &QMediaRecorder::errorOccurred, &worker, [this](QMediaRecorder::Error, const QString& text) { fail(text); });
            QObject::connect(recorder.get(), &QMediaRecorder::recorderStateChanged, &worker, [this](QMediaRecorder::RecorderState s) {
                if (s == QMediaRecorder::StoppedState) stopped.release();
            });
            recorder->record();
        });
        try {
            check();
        } catch (const FileError&) {
            shutDown();  // der Destruktor läuft nach einer Ausnahme hier nicht
            throw;
        }
    }

    ~Encoder() { shutDown(); }

    void shutDown() {
        call([this] {
            session.reset();
            recorder.reset();
            input.reset();
        });
        thread.quit();
        thread.wait();
    }

    void send(QVideoFrame frame) {
        if (!room.tryAcquire(1, patienceMs)) throw FileError("The video encoder does not respond");
        call([&] {
            waiting.push_back(std::move(frame));
            pump();
        });
        check();
    }

    void finish() {
        call([this] {
            ending = true;
            pump();
        });
        check();
        if (!stopped.tryAcquire(1, 6 * patienceMs)) throw FileError("The video encoder does not finish");
        check();
    }

private:
    template <class F>
    void call(F&& f) {
        QMetaObject::invokeMethod(&worker, std::forward<F>(f), Qt::BlockingQueuedConnection);
    }
    // Ab hier im Thread des Kodierers
    void pump() {
        while (!waiting.empty() && input->sendVideoFrame(waiting.front())) {
            waiting.pop_front();
            room.release();
        }
        // Ein leeres Bild meldet das Ende.
        if (ending && waiting.empty() && !ended) ended = input->sendVideoFrame(QVideoFrame());
    }
    void fail(const QString& text) {
        {
            const std::lock_guard lock(mutex);
            if (error.isEmpty()) error = text.isEmpty() ? QStringLiteral("Unknown video encoder error") : text;
        }
        room.release(maxWaiting);  // niemand soll mehr warten
        stopped.release();
    }
    void check() {
        const std::lock_guard lock(mutex);
        if (!error.isEmpty()) throw FileError("Video: " + error.toStdString());
    }

    QVideoFrameFormat format;
    QThread thread;
    QObject worker;
    std::unique_ptr<QMediaRecorder> recorder;
    std::unique_ptr<QMediaCaptureSession> session;
    std::unique_ptr<QVideoFrameInput> input;
    std::deque<QVideoFrame> waiting;
    bool ending = false;
    bool ended = false;
    QSemaphore room{maxWaiting};
    QSemaphore stopped;
    std::mutex mutex;
    QString error;
};

class VideoOutput : public FrameWriter {
public:
    VideoOutput(const QString& p, const VideoOptions& o) : path(QFileInfo(p).absoluteFilePath()), options(o) {}  // relative Pfade nimmt Qt an, schreibt dann aber nicht

    bool fits(const Frame& f) const override { return !encoder || (f.width == width && f.height == height); }

    void write(const FramePtr& frame, const SequenceEntry&) override {
        if (!frame->drawable()) throw FileError("This pixel format cannot be saved as video, record a sequence instead");
        const PixelRect area = options.whole ? PixelRect{0, 0, frame->width, frame->height} : options.area;
        const int limit = std::max(64, options.maxWidth);
        const Picture p = renderFrame(frame, area, limit, limit, options.tone, pool);
        if (p.bgra.empty()) throw FileError("The image area is too small for a video");
        const QSize size(p.width, p.height);
        if (!encoder) {
            // Qt meldet einen unbrauchbaren Pfad erst spät oder gar nicht.
            if (QFile test(path); !test.open(QIODevice::WriteOnly)) throw FileError(path.toStdString() + ": " + test.errorString().toStdString());
            width = frame->width;
            height = frame->height;
            encoder = std::make_unique<Encoder>(path, size, options);
        }
        QVideoFrame out(QVideoFrameFormat(size, QVideoFrameFormat::Format_BGRA8888));
        if (!out.map(QVideoFrame::WriteOnly)) throw FileError("Video: out of memory");
        const size_t line = static_cast<size_t>(p.width) * 4;
        for (int y = 0; y < p.height; ++y) std::memcpy(out.bits(0) + static_cast<size_t>(out.bytesPerLine(0)) * y, p.bgra.data() + line * y, line);
        out.unmap();
        const double period = 1e6 / options.fps;
        out.setStartTime(static_cast<qint64>(period * number));
        out.setEndTime(static_cast<qint64>(period * (number + 1)));
        ++number;
        encoder->send(std::move(out));
    }

    void finish() override {
        if (encoder) encoder->finish();
        encoder.reset();
    }

    uint64_t bytes() const override { return static_cast<uint64_t>(QFileInfo(path).size()); }

private:
    QString path;
    VideoOptions options;
    std::unique_ptr<Encoder> encoder;
    int width = 0;
    int height = 0;
    qint64 number = 0;
    ThreadPool pool{4};
};

}

WriterFactory videoWriter(const QString& path, const VideoOptions& options) {
    return [=](const FramePtr&) { return std::make_unique<VideoOutput>(path, options); };
}
