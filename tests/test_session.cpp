/**
 * @file test_session.cpp
 * @brief Sitzung mit einer Quelle, die auf Wunsch versagt.
 */
#include "check.h"
#include "session.h"

#include <mutex>
#include <stdexcept>

namespace {

struct World {
    std::atomic<int> opened{0};
    std::atomic<int> closed{0};
    std::atomic<int> started{0};
    std::atomic<int> refuse{0};  // so oft schlägt das Öffnen noch fehl
    std::atomic<bool> refuseStart{false};
    std::atomic<bool> dead{false};
    std::atomic<int> stopped{0};
    std::mutex mutex;
    ProblemSink problem;
} world;

class Fake : public FrameSource {
public:
    Fake() {
        if (world.refuse > 0) {
            --world.refuse;
            throw std::runtime_error("belegt");
        }
        world.dead = false;
        ++world.opened;
    }
    ~Fake() override { ++world.closed; }
    void start(FrameSink sink, ProblemSink problem) override {
        if (world.refuseStart || world.dead) throw std::runtime_error("Start geht nicht");
        const std::lock_guard lock(world.mutex);
        world.problem = std::move(problem);
        sink(std::make_shared<Frame>());
        ++world.started;
    }
    void stop() override { ++world.stopped; }
    bool reachable() override { return !world.dead; }
};

void lose() {
    const std::lock_guard lock(world.mutex);
    world.problem("Kabel ab");
}

}

int main(int argc, char** argv) {
    const QCoreApplication app(argc, argv);
    std::atomic<int> frames{0};
    const auto factory = [] { return std::make_unique<Fake>(); };
    const FrameSink sink = [&](FramePtr) { ++frames; };

    world.refuse = 1;
    {
        Session s(factory, sink);
        QString error;
        QObject::connect(&s, &Session::openFailed, &s, [&](const QString& t) { error = t; });
        s.open();
        CHECK(waitFor([&] { return !error.isEmpty(); }) && error == "belegt" && world.opened == 0);
    }
    {
        Session s(factory, sink);
        s.setRetryInterval(20);
        bool running = false;
        int opened = 0;
        int lost = 0;
        int back = 0;
        int closed = 0;
        QString error;
        QObject::connect(&s, &Session::opened, &s, [&] { ++opened; });
        QObject::connect(&s, &Session::runningChanged, &s, [&](bool on) { running = on; });
        QObject::connect(&s, &Session::failed, &s, [&](const QString& t) { error = t; });
        QObject::connect(&s, &Session::connectionLost, &s, [&](const QString& t) { lost += t == "Kabel ab"; });
        QObject::connect(&s, &Session::reconnected, &s, [&] { ++back; });
        QObject::connect(&s, &Session::closed, &s, [&] { ++closed; });
        s.open();
        CHECK(waitFor([&] { return running; }) && opened == 1 && frames == 1);

        // Verloren, zwei Versuche scheitern, danach läuft es von selbst weiter. Doppelte Meldungen schaden nicht.
        world.refuse = 2;
        lose();
        lose();
        CHECK(waitFor([&] { return back == 1 && world.started == 2; }) && lost == 1 && frames == 2 && world.closed == 1);

        s.stop();
        CHECK(waitFor([&] { return !running; }));
        // Während einer Pause verloren: neu verbinden, aber nicht starten.
        lose();
        CHECK(waitFor([&] { return back == 2; }) && !waitFor([&] { return world.started > 2; }, 100));

        world.refuseStart = true;
        s.start();
        CHECK(waitFor([&] { return !error.isEmpty(); }) && error == "Start geht nicht" && !running);
        world.refuseStart = false;
        s.start();
        CHECK(waitFor([&] { return running; }));

        // Kurz anhalten, auch mit einem Fehler dazwischen
        std::atomic<int> paused{0};
        const int stops = world.stopped;
        const int starts = world.started;
        s.run([&](FrameSource*) {
            s.whilePaused([&] { paused = world.stopped - stops; });
            try {
                s.whilePaused([] { throw std::runtime_error("x"); });
            } catch (const std::exception&) {
                ++paused;
            }
        });
        CHECK(waitFor([&] { return paused == 2 && world.started == starts + 2; }));

        // Verbindung reißt ab, während die Aufnahme angehalten ist: trotzdem neu verbinden und weiter aufnehmen.
        s.run([&](FrameSource*) { s.whilePaused([] { world.dead = true; }); });
        CHECK(waitFor([&] { return back == 3 && world.started == starts + 3; }));
        s.run([&](FrameSource*) {
            world.dead = true;
            s.checkConnection();
        });
        CHECK(waitFor([&] { return back == 4 && world.started == starts + 4; }));
        error.clear();
        s.run([](FrameSource*) { throw std::runtime_error("aus einem Auftrag"); });
        CHECK(waitFor([&] { return error == "aus einem Auftrag"; }));
        s.close();
        CHECK(waitFor([&] { return closed == 1; }) && world.opened == world.closed);
        const int before = world.started;
        s.start();  // danach wirkungslos
        CHECK(!waitFor([&] { return world.started > before; }, 100));
    }
    {
        // Schließen, während neu verbunden wird
        Session s(factory, sink);
        bool lost = false;
        QObject::connect(&s, &Session::connectionLost, &s, [&] { lost = true; });
        const int before = world.started;
        s.open();
        CHECK(waitFor([&] { return world.started > before; }));
        world.refuse = 1000000;
        lose();
        CHECK(waitFor([&] { return lost; }));
    }
    CHECK(world.opened == world.closed);
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
