/**
 * @file live_control.cpp
 * @brief Von Hand zu starten: alle Einstellungen des Schnellzugriffs an einer echten Kamera.
 *
 * Aufruf: live_control Producer.cti [Seriennummer]. Stellt am Ende den Zustand vom Anfang wieder her.
 */
#include "cameracontrol.h"
#include "camerasource.h"
#include "check.h"

#include <QPoint>

#include <atomic>
#include <cmath>

int main(int argc, char** argv) {
    const QCoreApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // auch bei einem Absturz alles sehen
    if (argc < 2) return 2;
    gtw::CameraInfo info;
    {
        gtw::detail::System system(argv[1]);
        for (const auto& c : system.cameras(argv[1], 1000))
            if (info.id.empty() && (argc < 3 || c.serial == argv[2])) info = c;
    }
    std::printf("%s %s\n", info.model.c_str(), info.serial.c_str());

    std::mutex mutex;
    FramePtr last;
    std::atomic<uint64_t> frames{0};
    Session session([info] { return std::make_unique<CameraSource>(info); }, [&](FramePtr f) {
        if (!f->repeated) ++frames;
        const std::lock_guard lock(mutex);
        last = std::move(f);
    });
    auto* control = new CameraControl(session, &session);
    std::shared_ptr<const CameraState> state;
    int updates = 0;
    QString error;
    bool running = false;
    QObject::connect(control, &CameraControl::changed, &app, [&](const std::shared_ptr<const CameraState>& s) {
        state = s;
        ++updates;
    });
    QObject::connect(control, &CameraControl::failed, &app, [&](const QString& t) { error = t; });
    QObject::connect(&session, &Session::runningChanged, &app, [&](bool on) { running = on; });
    QObject::connect(&session, &Session::failed, &app, [&](const QString& t) { error = t; });
    const auto settled = [&](auto&& action) {
        const int before = updates;
        action();
        return waitFor([&] { return updates > before; }, 10000);
    };
    const auto fresh = [&](int count = 2) {  // neue Bilder abwarten, das erste kann noch mit alten Einstellungen entstanden sein
        const uint64_t before = frames;
        return waitFor([&] { return frames >= before + count; }, 8000);
    };
    const auto size = [&] {
        const std::lock_guard lock(mutex);
        return last ? QPoint(last->width, last->height) : QPoint();
    };

    session.open();
    CHECK(waitFor([&] { return running; }, 10000) && fresh());
    QElapsedTimer timer;
    timer.start();
    CHECK(settled([&] { control->refresh(); }));
    std::printf("Zustand lesen: %lld ms, %d Einstellungen\n", static_cast<long long>(timer.elapsed()), static_cast<int>(state->features.size()));
    const CameraState original = *state;

    // Belichtung: auch eine schnelle Folge muss beim letzten Wert ankommen.
    CHECK(settled([&] {
        for (int i = 1; i <= 50; ++i) control->set(Role::exposure, 1000.0 + i * 100);
    }));
    waitFor([&] { return std::abs(state->get(Role::exposure)->number - 6000) < 60; }, 3000);
    CHECK(std::abs(state->get(Role::exposure)->number - 6000) < 60);
    if (state->get(Role::gain)) {
        CHECK(settled([&] { control->set(Role::gain, 3.0); }) && std::abs(state->get(Role::gain)->number - 3) < 0.2);
        CHECK(settled([&] { control->set(Role::gain, 1e9); }) && state->get(Role::gain)->number == state->get(Role::gain)->info.floatMax);  // wird begrenzt
    }
    if (state->get(Role::frameRateEnable)) CHECK(settled([&] { control->set(Role::frameRateEnable, true); }) && state->get(Role::frameRateEnable)->flag);
    CHECK(settled([&] { control->set(Role::frameRate, 5.0); }) && std::abs(state->get(Role::frameRate)->number - 5) < 0.1);
    CHECK(error.isEmpty() && fresh());

    // Bildausschnitt bei laufender Aufnahme
    const RoiLimits limits = state->limits;
    const Roi wanted = snapRoi({200, 101, 640, 480}, limits);
    CHECK(settled([&] { control->setRoi(wanted); }) && state->roi == wanted && fresh() && size() == QPoint(wanted.width, wanted.height));
    const Roi moved = snapRoi({330, 40, 640, 480}, limits);
    CHECK(settled([&] { control->setRoi(moved); }) && state->roi == moved && fresh());

    // Pixelformate: der Ausschnitt muss erhalten bleiben
    for (const gtw::EnumEntry& e : original.get(Role::pixelFormat)->entries) {
        if (!e.available) continue;
        CHECK(settled([&] { control->set(Role::pixelFormat, QString::fromStdString(e.name)); }) && state->get(Role::pixelFormat)->text == e.name);
        CHECK(std::abs(state->roi.x - moved.x) <= 32 && std::abs(state->roi.width - moved.width) <= 32 && state->roi.height == moved.height && fresh());
        const std::lock_guard lock(mutex);
        std::printf("  %s: %dx%d, %s\n", e.name.c_str(), last->width, last->height, last->drawable() ? "darstellbar" : "ohne Anzeige");
    }

    // Manche Kameras sperren den Trigger, solange die Bildrate vorgegeben ist. Er muss trotzdem im Zustand stehen.
    CHECK(state->get(Role::triggerMode) != nullptr);
    if (state->get(Role::frameRateEnable)) {
        std::printf("Trigger bei vorgegebener Bildrate: %s\n", state->get(Role::triggerMode)->info.available() ? "frei" : "gesperrt");
        CHECK(settled([&] { control->set(Role::frameRateEnable, false); }) && state->get(Role::triggerMode)->info.available());
    }

    // Softwaretrigger: genau ein Bild je Auslösung
    if (state->get(Role::triggerSelector))
        for (const gtw::EnumEntry& e : state->get(Role::triggerSelector)->entries)
            if (e.name == "FrameStart") CHECK(settled([&] { control->set(Role::triggerSelector, "FrameStart"); }));
    CHECK(settled([&] { control->set(Role::triggerSource, "Software"); }));
    CHECK(settled([&] { control->set(Role::triggerMode, "On"); }) && state->get(Role::triggerMode)->text == "On");
    waitFor([] { return false; }, 700);
    uint64_t before = frames;
    CHECK(!waitFor([&] { return frames != before; }, 1000));
    for (int i = 0; i < 5; ++i) {
        before = frames;
        control->trigger();
        CHECK(waitFor([&] { return frames == before + 1; }, 3000));
        waitFor([] { return false; }, 250);
        CHECK(frames == before + 1);
    }
    CHECK(settled([&] { control->set(Role::triggerMode, "Off"); }) && fresh());
    CHECK(error.isEmpty());
    if (!error.isEmpty()) std::printf("Meldung: %s\n", qPrintable(error));

    // Unzulässiges muss gemeldet werden, die Aufnahme läuft weiter.
    CHECK(settled([&] { control->set(Role::pixelFormat, "GibtEsNicht"); }) && !error.isEmpty() && fresh());

    // Alles zurück
    for (const Role role : {Role::triggerMode, Role::triggerSource, Role::triggerSelector, Role::pixelFormat})
        if (original.get(role)) CHECK(settled([&] { control->set(role, QString::fromStdString(original.get(role)->text)); }));
    CHECK(settled([&] { control->setRoi(original.roi); }) && state->roi == original.roi);
    for (const Role role : {Role::exposure, Role::frameRate, Role::gain})
        if (original.get(role) && original.get(role)->info.writable()) CHECK(settled([&] { control->set(role, original.get(role)->number); }));
    if (original.get(Role::frameRateEnable)) CHECK(settled([&] { control->set(Role::frameRateEnable, original.get(Role::frameRateEnable)->flag); }));
    {
        const std::lock_guard lock(mutex);
        last.reset();
    }
    std::printf(failures ? "%d Fehler\n" : "alles in Ordnung\n", failures);
    return failures ? 1 : 0;
}
