/**
 * @file test_recorder.cpp
 * @brief Aufzeichnen als Sequenz, TIFF und Video, auch bei zu langsamem Schreiben und Fehlern.
 *
 * Aufruf: test_recorder [Ordner]. Mit Ordner bleiben die Dateien liegen, dazu läuft ein Dauertest mit 151 MP.
 */
#include "check.h"
#include "convert.h"
#include "recorder.h"
#include "synthetic.h"
#include "videowriter.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QTemporaryDir>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>

namespace {

const PixelFormat& format(const char* name) { return *findPixelFormat(std::string_view(name)); }

struct Ended {
    bool done = false;
    QString error;
    explicit Ended(Recorder& r) {
        QObject::connect(&r, &Recorder::finished, qApp, [this](const QString& e) {
            done = true;
            error = e;
        });
    }
};

FramePtr numbered(const char* name, int width, int height, uint64_t id, uint64_t lost = 0) {
    SyntheticSource source(width, height, format(name), 1000, 1);
    FramePtr got;
    std::atomic<bool> ready{false};
    source.start([&](FramePtr f) {
        if (!ready) got = std::move(f);
        ready = true;
    }, {});
    CHECK(waitFor([&] { return ready.load(); }));
    source.stop();
    Frame copy = *got;
    copy.id = id;
    copy.lost = lost;
    return copyFrame(copy);
}

void testLimits(const QString& folder) {
    const QString path = folder + "/limits.gtwseq";
    {
        RecordLimits limits;
        limits.frames = 4;
        limits.every = 2;
        Recorder r(sequenceWriter(path, "{\"a\":1}"), limits);
        Ended end(r);
        for (uint64_t i = 0; i < 20; ++i) r.offer(numbered("Mono8", 64, 32, i, i == 3 ? 5 : 0), true);
        CHECK(waitFor([&] { return end.done; }) && end.error.isEmpty());
        const RecordProgress p = r.progress();
        CHECK(p.accepted == 4 && p.written == 4 && p.dropped == 0 && p.lost == 5 && !p.accepting);
    }
    SequenceReader s(path.toStdU16String());
    CHECK(s.size() == 4 && s.entry(0).id == 0 && s.entry(1).id == 2 && s.entry(2).id == 4 && s.entry(3).id == 6);
    CHECK(s.entry(2).missing == 5 && s.entry(3).missing == 0 && s.description() == "{\"a\":1}");

    // Dauer
    RecordLimits limits;
    limits.seconds = 0.3;
    Recorder r(sequenceWriter(folder + "/time.gtwseq", {}), limits);
    Ended end(r);
    SyntheticSource source(320, 200, format("Mono8"), 100);
    source.start([&](FramePtr f) { r.offer(f); }, {});
    CHECK(waitFor([&] { return end.done; }));
    source.stop();
    CHECK(r.progress().written >= 25 && r.progress().written <= 32);
}

/// @brief Schreiber, der auf Wunsch bremst oder scheitert.
class Slow : public FrameWriter {
public:
    explicit Slow(int n) : failAt(n) {}
    bool fits(const Frame& f) const override { return f.width == 64; }
    void write(const FramePtr&, const SequenceEntry&) override {
        if (++count == failAt) throw FileError("disk full");
        QThread::msleep(20);
    }
    void finish() override {}
    uint64_t bytes() const override { return static_cast<uint64_t>(count); }

private:
    int failAt;
    int count = 0;
};

void testTrouble() {
    RecordLimits limits;
    limits.queue = 3;
    {
        // Zu langsam: auslassen statt aufhalten, und jedes ausgelassene zählen
        Recorder r([](const FramePtr&) { return std::make_unique<Slow>(-1); }, limits);
        Ended end(r);
        const FramePtr frame = numbered("Mono8", 64, 32, 1);
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 50; ++i) r.offer(frame);
        CHECK(timer.elapsed() < 200);
        r.finish();
        CHECK(waitFor([&] { return end.done; }) && end.error.isEmpty());
        const RecordProgress p = r.progress();
        CHECK(p.dropped > 0 && p.written + p.dropped == 50 && p.written == p.accepted);
        CHECK(frame.use_count() == 1);
    }
    {
        Recorder r([](const FramePtr&) { return std::make_unique<Slow>(3); }, limits);
        Ended end(r);
        const FramePtr frame = numbered("Mono8", 64, 32, 1);
        for (int i = 0; i < 10; ++i) r.offer(frame, true);  // darf nach dem Fehler nicht hängen
        CHECK(waitFor([&] { return end.done; }) && end.error == "disk full" && r.progress().written == 2);
        CHECK(frame.use_count() == 1);
    }
    {
        Recorder r([](const FramePtr&) { return std::make_unique<Slow>(-1); }, limits);
        Ended end(r);
        r.offer(numbered("Mono8", 64, 32, 1), true);
        r.offer(numbered("Mono8", 72, 32, 2), true);
        CHECK(waitFor([&] { return end.done; }) && end.error.contains("changed") && r.progress().written == 1);
    }
    {
        const WriterFactory factories[] = {sequenceWriter("Q:/gibt/es/nicht.gtwseq", {}), tiffWriter("Q:/gibt/es/nicht.tif", {}, false), videoWriter("Q:/gibt/es/nicht.mp4", {})};
        for (const WriterFactory& f : factories) {
            Recorder r(f, limits);
            Ended end(r);
            r.offer(numbered("Mono8", 64, 64, 1));
            CHECK(waitFor([&] { return end.done; }) && !end.error.isEmpty());
        }
    }
}

void testVideo(const QString& folder, const char* name, int width, int height, int limit, QSize want) {
    const QString path = QStringLiteral("%1/video_%2.mp4").arg(folder, name);
    constexpr int frames = 40;
    {
        VideoOptions options;
        options.fps = 20;
        options.maxWidth = limit;
        options.quality = 4;
        RecordLimits limits;
        limits.frames = frames;
        Recorder r(videoWriter(path, options), limits);
        Ended end(r);
        QElapsedTimer timer;
        timer.start();
        SyntheticSource source(width, height, format(name), 60);
        source.start([&](FramePtr f) { r.offer(f, true); }, {});
        CHECK(waitFor([&] { return end.done; }, 60000));
        source.stop();
        std::printf("%s: %d Bilder in %.1f s, %.1f MB %s\n", qPrintable(QFileInfo(path).fileName()), static_cast<int>(r.progress().written), static_cast<double>(timer.elapsed()) / 1000,
                    static_cast<double>(QFileInfo(path).size()) / 1e6, qPrintable(end.error));
        CHECK(end.error.isEmpty() && r.progress().written == frames);
    }
    // Wieder abspielen: Größe, Dauer und Farbe
    QMediaPlayer player;
    QVideoSink sink;
    QImage image;
    int shown = 0;
    QObject::connect(&sink, &QVideoSink::videoFrameChanged, qApp, [&](const QVideoFrame& f) {
        if (!f.isValid()) return;
        ++shown;
        if (image.isNull()) image = f.toImage();
    });
    player.setVideoSink(&sink);
    player.setSource(QUrl::fromLocalFile(path));
    player.setPlaybackRate(4);
    player.play();
    CHECK(waitFor([&] { return player.mediaStatus() == QMediaPlayer::EndOfMedia || player.error() != QMediaPlayer::NoError; }, 15000));
    CHECK(player.error() == QMediaPlayer::NoError && image.size() == want);
    CHECK(std::abs(player.duration() - frames * 50) <= 60);
    CHECK(shown > 5);
    if (image.isNull()) return;
    // Mitte des ersten Kreises im Testbild ist hell, die Ecke dunkel
    const double scale = static_cast<double>(image.width()) / width;
    const QColor middle = image.pixelColor(static_cast<int>(256 * scale), static_cast<int>(256 * scale));
    const QColor corner = image.pixelColor(2, 2);
    CHECK(middle.lightness() > corner.lightness() + 40);
}

void enduranceTest(const QString& folder) {
    // 8 GB Buffer, 40 GBit/s: Wie lange reicht das?
    const int buffers = 36;
    SyntheticSource source(14192, 10640, format("BayerRG12p"), 22, buffers);
    RecordLimits limits;
    limits.queue = buffers - 6;
    limits.seconds = 6;
    const QString path = folder + "/endurance.gtwseq";
    Recorder r(sequenceWriter(path, {}), limits);
    Ended end(r);
    source.start([&](FramePtr f) { r.offer(f); }, {});
    size_t deepest = 0;
    CHECK(waitFor([&] {
        deepest = std::max(deepest, r.progress().queued);
        return end.done;
    }, 60000));
    source.stop();
    const RecordProgress p = r.progress();
    std::printf("6 s mit 151 MP und 5 GB/s: %llu Bilder, %llu ausgelassen, %llu verloren, Warteschlange bis %d von %d, %.1f GB\n", static_cast<unsigned long long>(p.written),
                static_cast<unsigned long long>(p.dropped), static_cast<unsigned long long>(p.lost), static_cast<int>(deepest), static_cast<int>(limits.queue), static_cast<double>(p.bytes) / 1e9);
    QFile::remove(path);
}

}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const QTemporaryDir temporary;
    const QString folder = argc > 1 ? QString::fromLocal8Bit(argv[1]) : temporary.path();
    testLimits(folder);
    testTrouble();
    {
        RecordLimits limits;
        limits.frames = 3;
        Recorder r(tiffWriter(folder + "/series.tif", "x", true), limits);
        Ended end(r);
        for (uint64_t i = 0; i < 3; ++i) r.offer(numbered("BayerRG12p", 64, 48, i), true);
        CHECK(waitFor([&] { return end.done; }) && end.error.isEmpty());
        CHECK(QDir(folder).entryList({"series_00000?.tif"}).size() == 3 && QFileInfo(folder + "/series_000003.tif").size() > 64 * 48 * 6);
    }
    testVideo(folder, "BayerRG12p", 1280, 1024, 1920, {1280, 1024});
    testVideo(folder, "Mono8", 2448, 2048, 1300, {1224, 1024});
    if (argc > 1) enduranceTest(folder);
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
