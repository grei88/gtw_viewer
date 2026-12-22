/**
 * @file live_preview.cpp
 * @brief Von Hand zu starten: nimmt die Miniatur des Sensors mit dem Knopf im Schnellzugriff neu auf.
 *
 * Aufruf: live_preview Producer.cti [Seriennummer [Miniatur.png]]. Stellt am Ende den Ausschnitt vom Anfang wieder her.
 */
#include "appstyle.h"
#include "cameracontrol.h"
#include "camerasource.h"
#include "check.h"
#include "imageview.h"
#include "quickpanel.h"
#include "roieditor.h"

#include <QApplication>
#include <QPushButton>

#include <atomic>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    applyAppStyle();
    if (argc < 2) return 2;
    gtw::CameraInfo info;
    {
        gtw::detail::System system(argv[1]);
        for (const auto& c : system.cameras(argv[1], 1000))
            if (info.id.empty() && (argc < 3 || !*argv[2] || c.serial == argv[2])) info = c;
    }
    std::printf("%s %s\n", info.model.c_str(), info.serial.c_str());

    ImageView view;
    view.resize(800, 600);
    QuickPanel panel(view);
    Session session([info] { return std::make_unique<CameraSource>(info); }, [&](FramePtr f) { view.setFrame(std::move(f)); });
    auto* control = new CameraControl(session, &session);
    std::shared_ptr<const CameraState> state;
    QObject::connect(control, &CameraControl::changed, &app, [&](const std::shared_ptr<const CameraState>& s) { state = s; });
    QObject::connect(&session, &Session::runningChanged, &panel, &QuickPanel::setRunning);
    bool recording = false;
    panel.setRecordingCheck([&] { return recording; });
    view.show();
    static_cast<QWidget&>(panel).show();  // QuickPanel::show zeigt einen Zustand

    QPushButton* refresh = nullptr;
    for (QPushButton* b : panel.findChildren<QPushButton*>())
        if (b->text() == "Refresh preview") refresh = b;
    CHECK(refresh != nullptr);
    if (!refresh) return 1;

    session.open();
    control->refresh();
    CHECK(waitFor([&] { return state && state->limits.valid(); }, 15000));
    if (!state || !state->limits.valid()) return 1;
    const Roi original = state->roi;
    const RoiLimits limits = state->limits;
    // Ein Viertel des Sensors in der Mitte
    const Roi small = snapRoi({limits.horizontal.total / 4, limits.vertical.total / 4, limits.horizontal.total / 2, limits.vertical.total / 2}, limits);
    control->setRoi(small);
    CHECK(waitFor([&] { return state->roi == small && view.frame() && view.frame()->width == small.width; }, 10000));
    // Erst jetzt verbinden: so hat die Miniatur noch nie den ganzen Sensor gesehen.
    panel.setControl(control);
    CHECK(waitFor([&] { return refresh->isEnabled(); }, 5000));

    // Ohne Bild des ganzen Sensors gibt es keine Miniatur, der Knopf holt eins und kehrt zurück.
    auto* map = panel.findChild<SensorMap*>();
    CHECK(map != nullptr);
    if (!map) return 1;
    const QImage before = map->grab().toImage();
    recording = true;
    refresh->click();
    CHECK(refresh->isEnabled() && state->roi == small);  // beim Aufzeichnen nichts ändern
    recording = false;

    QElapsedTimer timer;
    timer.start();
    refresh->click();
    CHECK(!refresh->isEnabled());
    CHECK(waitFor([&] { return refresh->isEnabled(); }, 15000));
    std::printf("Neuaufnahme der Miniatur: %lld ms\n", static_cast<long long>(timer.elapsed()));
    CHECK(state->roi == small);
    CHECK(waitFor([&] { return view.frame() && view.frame()->width == small.width && view.frame()->height == small.height; }, 5000));

    // Vorher war der Sensor einfarbig, jetzt zeigt die Miniatur auch außerhalb des Ausschnitts ein Bild.
    const QImage after = map->grab().toImage();
    CHECK(after.size() == before.size());
    int changed = 0;
    for (int y = 0; y < after.height(); ++y)
        for (int x = 0; x < after.width(); ++x) changed += after.pixel(x, y) != before.pixel(x, y);
    std::printf("Geänderte Pixel der Miniatur: %d von %d\n", changed, after.width() * after.height());
    CHECK(changed > after.width() * after.height() / 4);
    if (argc > 3) after.save(argv[3]);

    control->setRoi(original);
    CHECK(waitFor([&] { return state->roi == original; }, 10000));
    session.close();
    waitFor([] { return false; }, 500);
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
