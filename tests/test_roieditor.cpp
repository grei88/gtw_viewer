/**
 * @file test_roieditor.cpp
 * @brief Zieht den Bildausschnitt mit Mausereignissen, auf der Miniatur und im Bild.
 */
#include "appstyle.h"
#include "check.h"
#include "imageview.h"
#include "roieditor.h"
#include "synthetic.h"

#include <QMouseEvent>

#include <vector>

namespace {

void send(QWidget* target, QEvent::Type type, QPointF pos, Qt::MouseButtons buttons) {
    QMouseEvent e(type, pos, target->mapToGlobal(pos), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &e);
}

void drag(QWidget* target, QPointF from, QPointF to) {
    send(target, QEvent::MouseMove, from, Qt::NoButton);
    send(target, QEvent::MouseButtonPress, from, Qt::LeftButton);
    send(target, QEvent::MouseMove, (from + to) / 2, Qt::LeftButton);
    send(target, QEvent::MouseMove, to, Qt::LeftButton);
    send(target, QEvent::MouseButtonRelease, to, Qt::NoButton);
}

// Einfarbiges Mono8-Bild, die Daten hängen am Bild.
FramePtr flat(int width, int height, uint8_t value) {
    struct Owned : Frame {
        std::vector<uint8_t> pixels;
    };
    auto f = std::make_shared<Owned>();
    f->pixels.assign(static_cast<size_t>(width) * height, value);
    f->data = f->pixels.data();
    f->size = f->pixels.size();
    f->width = width;
    f->height = height;
    f->stride = width;
    f->format = findPixelFormat(std::string_view("Mono8"));
    return f;
}

bool close(const Roi& a, const Roi& b, int tolerance) {
    return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance && std::abs(a.width - b.width) <= tolerance && std::abs(a.height - b.height) <= tolerance;
}

}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    applyAppStyle();
    const RoiLimits limits{{1392, 16, 4, 1}, {1040, 2, 1, 1}};
    RoiModel model;
    int changes = 0;
    QObject::connect(&model, &RoiModel::changed, &app, [&] { ++changes; });

    // Miniatur: 1392 x 1040 auf 696 x 520 und Rand, also genau 2 Sensorpixel je Bildpunkt
    SensorMap map(model);
    map.resize(696 + 18, 520 + 18);
    const auto onMap = [](double x, double y) { return QPointF(9 + x / 2, 9 + y / 2); };
    drag(&map, onMap(100, 100), onMap(300, 300));  // ohne Kamera wirkungslos
    CHECK(!model.isEditing() && !model.isModified());
    model.setCamera(limits, limits.full());
    CHECK(changes == 1 && !model.isModified());
    drag(&map, onMap(1392, 1040), onMap(992, 740));
    CHECK(close(model.draft(), {0, 0, 992, 740}, 4) && model.isModified() && model.isEditing());
    drag(&map, onMap(500, 400), onMap(600, 500));
    CHECK(close(model.draft(), {100, 100, 992, 740}, 4));
    drag(&map, onMap(100, 470), onMap(300, 470));
    CHECK(close(model.draft(), {300, 100, 792, 740}, 4));
    const Roi before = model.draft();
    drag(&map, onMap(50, 50), onMap(200, 200));  // außerhalb des Rahmens
    CHECK(model.draft() == before);
    model.reset();
    CHECK(!model.isModified());

    // Eine Meldung der Kamera ohne Änderung darf einen Entwurf nicht verwerfen, eine mit Änderung schon.
    model.setDraft({100, 100, 400, 300});
    model.setCamera(limits, limits.full());
    CHECK(model.draft() == Roi{100, 100, 400, 300});
    model.setCamera(limits, {200, 100, 800, 600});
    CHECK(model.draft() == Roi{200, 100, 800, 600} && !model.isModified());

    // Im Bild: gezeigt wird der Ausschnitt 800 x 600 ab 200, 100
    ImageView view;
    view.resize(900, 700);
    auto* overlay = new RoiOverlay(model, view);
    SyntheticSource source(800, 600, *findPixelFormat(std::string_view("Mono8")), 50);
    source.start([&](FramePtr f) { view.setFrame(std::move(f)); }, {});
    view.show();
    CHECK(waitFor([&] { return view.frame() != nullptr && view.zoom() > 1; }));
    CHECK(!overlay->isVisible());
    model.setEditing(true);
    CHECK(overlay->isVisible() && overlay->size() == view.size());
    const auto onView = [&](double x, double y) { return view.toWidget(QPointF(x - 200, y - 100)); };
    view.showArea(QRectF(-250, -150, 1500, 1150));  // ganzer Sensor mit Rand
    drag(overlay, onView(200, 100), onView(100, 50));
    CHECK(close(model.draft(), {100, 50, 900, 650}, 5));  // größer als das gezeigte Bild
    drag(overlay, onView(500, 300), onView(550, 330));
    CHECK(close(model.draft(), {150, 80, 900, 650}, 5));

    // Neben dem Rahmen verschiebt die Maus weiter das Bild.
    const Roi draft = model.draft();
    const QPointF corner = view.toWidget(QPointF(0, 0));
    drag(overlay, onView(1300, 900), onView(1300, 900) + QPointF(-40, -30));
    CHECK(model.draft() == draft);
    const QPointF moved = view.toWidget(QPointF(0, 0)) - corner;
    CHECK(std::abs(moved.x() + 40) < 1 && std::abs(moved.y() + 30) < 1);
    source.stop();

    // Hintergrund nur vom ganzen Sensor
    model.rememberSensor(view.frame());
    CHECK(model.sensorImage().isNull());
    model.setCamera({{800, 16, 4, 1}, {600, 2, 1, 1}}, {0, 0, 800, 600});
    model.rememberSensor(view.frame());
    CHECK(model.sensorImage().width() == 400 && model.sensorImage().height() == 300);

    // Ein Bild des Ausschnitts wird an seiner Stelle eingetragen, der Rest bleibt.
    model.rememberSensor(flat(800, 600, 50));
    model.setCamera({{800, 16, 4, 1}, {600, 2, 1, 1}}, {200, 100, 400, 300});
    CHECK(model.sensorImage().width() == 400);
    model.rememberSensor(flat(800, 600, 200));  // passt nicht zum Ausschnitt
    CHECK(qGray(model.sensorImage().pixel(150, 100)) == 50);
    model.rememberSensor(flat(400, 300, 200));
    const QImage& bg = model.sensorImage();
    CHECK(qGray(bg.pixel(100, 50)) == 200 && qGray(bg.pixel(299, 199)) == 200);
    CHECK(qGray(bg.pixel(99, 50)) == 50 && qGray(bg.pixel(300, 199)) == 50 && qGray(bg.pixel(100, 49)) == 50 && qGray(bg.pixel(100, 200)) == 50);
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
