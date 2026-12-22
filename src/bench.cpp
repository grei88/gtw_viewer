/**
 * @file bench.cpp
 * @brief Umsetzung von runBench().
 */
#include "bench.h"

#include "imageview.h"
#include "mainwindow.h"

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

using Clock = std::chrono::steady_clock;

QJsonObject summary(std::vector<double> values) {
    if (values.empty()) return {};
    std::sort(values.begin(), values.end());
    double sum = 0;
    for (double v : values) sum += v;
    const auto rounded = [](double v) { return std::round(v * 100) / 100; };
    return {{"mean", rounded(sum / static_cast<double>(values.size()))}, {"p99", rounded(values[values.size() * 99 / 100])}, {"max", rounded(values.back())}};
}

/// @brief Schickt laufend Ereignisse an die Oberfläche und misst, wie lange sie dort warten.
class LatencyProbe {
public:
    explicit LatencyProbe(QObject* t) : target(t), thread([this](std::stop_token stop) { work(stop); }) {}
    /// @brief Beendet den Thread. Muss vor dem Ende des Fensters kommen.
    void stop() {
        thread.request_stop();
        if (thread.joinable()) thread.join();
    }
    std::vector<double> take() { return std::exchange(delays, {}); }

private:
    void work(std::stop_token stop) {
        while (!stop.stop_requested()) {
            if (!pending.exchange(true)) {
                QMetaObject::invokeMethod(target, [this, sent = Clock::now()] {
                    delays.push_back(std::chrono::duration<double, std::milli>(Clock::now() - sent).count());
                    pending = false;
                }, Qt::QueuedConnection);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    QObject* target;                   ///< Objekt im Thread der Oberfläche
    std::vector<double> delays;        ///< Nur im Thread der Oberfläche verwendet
    std::atomic<bool> pending{false};  ///< Ein Ereignis ist unterwegs
    std::jthread thread;               ///< Führt work() aus
};

struct Step {
    const char* name;
    std::function<void(ImageView&)> begin;
    std::function<void(ImageView&, int)> tick;  // alle 10 ms
};

struct Bench {
    MainWindow& window;
    QString path;
    double seconds;
    LatencyProbe probe{&window};
    std::vector<Step> steps;
    size_t current = 0;
    int ticks = 0;
    uint64_t received = 0, shown = 0, lost = 0;
    Clock::time_point begin;
    QJsonArray results;
    QTimer timer{};

    void next() {
        ImageView& view = *window.imageView();
        if (current == steps.size()) {
            QFile file(path);
            if (file.open(QIODevice::WriteOnly)) file.write(QJsonDocument(results).toJson());
            timer.stop();
            probe.stop();
            QApplication::quit();
            return;
        }
        if (steps[current].begin) steps[current].begin(view);
        ticks = 0;
        // Die ersten 500 ms nach dem Umschalten zählen nicht.
        QTimer::singleShot(500, &window, [this, &view] {
            view.takeTimings();
            probe.take();
            received = window.receivedFrames();
            shown = view.shownFrames();
            lost = window.lostFrames();
            begin = Clock::now();
            QTimer::singleShot(static_cast<int>(seconds * 1000), &window, [this] { finish(); });
        });
    }

    void finish() {
        ImageView& view = *window.imageView();
        const double time = std::chrono::duration<double>(Clock::now() - begin).count();
        std::vector<double> excerpt, upload;
        for (const ImageView::Timing& t : view.takeTimings()) {
            excerpt.push_back(t.excerpt);
            upload.push_back(t.upload);
        }
        const auto rate = [&](uint64_t count) { return std::round(static_cast<double>(count) / time * 10) / 10; };
        const auto frame = view.frame();
        results.append(QJsonObject{{"view", steps[current].name},
                                   {"widget", QStringLiteral("%1x%2").arg(qRound(view.width() * view.devicePixelRatioF())).arg(qRound(view.height() * view.devicePixelRatioF()))},
                                   {"zoom", view.zoom()},
                                   {"source_fps", rate(window.receivedFrames() - received)},
                                   {"source_GBps", rate(window.receivedFrames() - received) * static_cast<double>(frame ? frame->size : 0) / 1e9},
                                   {"shown_fps", rate(view.shownFrames() - shown)},
                                   {"lost", static_cast<qint64>(window.lostFrames() - lost)},
                                   {"excerpt_ms", summary(excerpt)},
                                   {"render_ms", summary(upload)},
                                   {"gui_delay_ms", summary(probe.take())}});
        const QFileInfo info(path);
        view.grabFramebuffer().save(info.path() + "/" + info.completeBaseName() + QStringLiteral("_%1.png").arg(current));
        ++current;
        next();
    }
};

}

void runBench(MainWindow& window, const QString& path, double seconds) {
    static Bench bench{window, path, seconds};
    const auto center = [](ImageView& v) { return QPointF(v.width() / 2.0, v.height() / 2.0); };
    bench.steps = {
        {"fit", [](ImageView& v) { v.fit(); }, {}},
        {"half", [=](ImageView& v) { v.setZoom(0.51, center(v)); }, {}},
        {"1:1", [=](ImageView& v) { v.setZoom(1, center(v)); }, {}},
        {"1:1 pan", {}, [](ImageView& v, int i) { v.pan(QPointF(i % 200 < 100 ? 8 : -8, 3 * std::sin(i / 20.0))); }},
        {"zooming", {}, [=](ImageView& v, int i) { v.setZoom(0.4 + 0.33 * std::sin(i / 30.0), center(v)); }},
        {"pixels", [=](ImageView& v) { v.setZoom(16, center(v)); }, {}},
    };
    QObject::connect(&bench.timer, &QTimer::timeout, &window, [] {
        if (bench.current < bench.steps.size() && bench.steps[bench.current].tick) bench.steps[bench.current].tick(*bench.window.imageView(), bench.ticks++);
    });
    bench.timer.setTimerType(Qt::PreciseTimer);
    bench.timer.start(10);
    // Eine Kamera braucht zum Öffnen etwas Zeit, deshalb auf das erste Bild warten.
    static QTimer first;
    QObject::connect(&first, &QTimer::timeout, &window, [] {
        if (!bench.window.receivedFrames()) return;
        first.stop();
        bench.next();
    });
    first.start(500);
}
