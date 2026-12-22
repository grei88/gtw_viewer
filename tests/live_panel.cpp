/**
 * @file live_panel.cpp
 * @brief Von Hand zu starten: bedient den Feature-Baum mit Maus und Tastatur an einer echten Kamera oder dem Simulator.
 *
 * Aufruf: live_panel Producer.cti Seriennummer [Bild.png]. Stellt die geänderten Werte am Ende zurück.
 */
#include "appstyle.h"
#include "camerasource.h"
#include "check.h"
#include "featurepanel.h"

#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QTreeView>

#include <atomic>
#include <cmath>

namespace {

// where: Stelle im Feld, rechts von einem Regler liegt die Eingabe
void click(QTreeView* tree, const QModelIndex& index, double where = 0.8) {
    tree->scrollTo(index);
    const QRectF cell = tree->visualRect(index);
    const QPointF pos(cell.left() + cell.width() * where, cell.center().y());
    QWidget* target = tree->viewport();
    for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent e(type, pos, target->mapToGlobal(pos), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &e);
    }
}

void enterText(QTreeView* tree, const QString& text) {
    auto* line = tree->viewport()->findChild<QLineEdit*>();
    CHECK(line != nullptr);
    if (!line) return;
    line->setText(text);
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(line, &press);
    CHECK(waitFor([&] { return tree->viewport()->findChild<QLineEdit*>() == nullptr; }));  // schließt erst mit dem nächsten Ereignis
}

double maximumOf(Session& session, const char* name) {
    std::atomic<bool> done{false};
    double v = 0;
    session.run([&](FrameSource* s) {
        v = dynamic_cast<CameraSource*>(s)->camera().info(name).floatMax;
        done = true;
    });
    CHECK(waitFor([&] { return done.load(); }));
    return v;
}

int countRows(const QAbstractItemModel* m, const QModelIndex& parent = {}) {
    int n = 0;
    for (int i = 0; i < m->rowCount(parent); ++i) {
        const QModelIndex child = m->index(i, 0, parent);
        n += m->hasChildren(child) ? countRows(m, child) : 1;
    }
    return n;
}

}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication::setOrganizationName("gtw_viewer_test");
    applyAppStyle();
    if (argc < 3) return 2;
    gtw::CameraInfo info;
    {
        gtw::detail::System system(argv[1]);
        for (const auto& c : system.cameras(argv[1], 1000))
            if (c.serial == argv[2]) info = c;
    }
    std::atomic<bool> running{false};
    Session session([info] { return std::make_unique<CameraSource>(info); }, [](FramePtr) {});
    auto* control = new CameraControl(session, &session);
    QObject::connect(&session, &Session::runningChanged, &app, [&](bool on) { running = on; });
    session.open();
    CHECK(waitFor([&] { return running.load(); }, 15000));

    FeaturePanel panel;
    panel.resize(420, 760);
    auto* tree = panel.findChild<QTreeView*>();
    auto* search = panel.findChildren<QLineEdit*>().first();
    const auto boxes = panel.findChildren<QComboBox*>();
    QComboBox* level = boxes[0]->count() == 4 ? boxes[0] : boxes[1];
    QComboBox* module = level == boxes[0] ? boxes[1] : boxes[0];
    level->setCurrentIndex(0);
    panel.setControl(control);
    CHECK(!panel.findChild<QTreeView*>()->model()->rowCount());  // unsichtbar wird nichts geladen
    panel.show();
    const QAbstractItemModel* rows = tree->model();
    CHECK(waitFor([&] { return rows->rowCount() > 0; }, 10000));
    const int beginner = countRows(rows);
    for (const int w : {900, 330, 420}) {
        panel.resize(w, 760);
        waitFor([] { return false; }, 50);
        CHECK(tree->columnViewportPosition(1) + 100 < tree->viewport()->width());  // Werte sichtbar
    }
    level->setCurrentIndex(3);
    const int all = countRows(rows);
    CHECK(beginner > 0 && all > beginner);
    std::printf("Beginner %d, alle %d\n", beginner, all);

    const auto valueIndex = [&](const char* name) {
        const auto found = rows->match(rows->index(0, 0), Qt::UserRole + 1, QString::fromLatin1(name), 1, Qt::MatchExactly | Qt::MatchRecursive);
        return found.isEmpty() ? QModelIndex() : found.first().siblingAtColumn(1);
    };
    const auto read = [&](const char* name) {
        std::string value;
        std::atomic<bool> done{false};
        session.run([&](FrameSource* s) {
            value = dynamic_cast<CameraSource*>(s)->camera().get<std::string>(name);
            done = true;
        });
        CHECK(waitFor([&] { return done.load(); }, 5000));
        return QString::fromStdString(value);
    };

    search->setText("exposuretime");
    CHECK(countRows(rows) >= 1 && countRows(rows) < 10 && valueIndex("ExposureTime").isValid() && !valueIndex("Width").isValid());
    CHECK(waitFor([&] { return !valueIndex("ExposureTime").data().toString().isEmpty(); }));
    const QString exposure = read("ExposureTime");
    click(tree, valueIndex("ExposureTime"));
    enterText(tree, "12345,0");
    waitFor([] { return false; }, 500);
    CHECK(waitFor([&] { return valueIndex("ExposureTime").data().toString().startsWith("12345"); }) && read("ExposureTime").startsWith("12345"));

    QLabel* message = nullptr;
    for (QLabel* l : panel.findChildren<QLabel*>())
        if (l->styleSheet().contains("#6e2b26")) message = l;
    CHECK(message && !message->isVisible());
    click(tree, valueIndex("ExposureTime"));
    enterText(tree, "abc");
    CHECK(message->isVisible() && message->text().contains("not a valid input"));
    click(tree, valueIndex("ExposureTime"));
    enterText(tree, "-5");  // von der Kamera abgelehnt
    CHECK(waitFor([&] { return message->text().contains("-5"); }) && read("ExposureTime").startsWith("12345"));

    // Eine Abfrage mitten im Tippen darf den Text nicht ändern.
    click(tree, valueIndex("ExposureTime"));
    if (auto* line = tree->viewport()->findChild<QLineEdit*>()) {
        line->setText("77");
        waitFor([] { return false; }, 2300);
        CHECK(tree->viewport()->findChild<QLineEdit*>() == line && line->text() == "77");
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(line, &escape);
        CHECK(waitFor([&] { return tree->viewport()->findChild<QLineEdit*>() == nullptr; }));
    }
    click(tree, valueIndex("ExposureTime"));
    enterText(tree, exposure);
    CHECK(waitFor([&] { return read("ExposureTime") == exposure; }));

    // Schieberegler im Baum: ziehen, Zwischenwerte zusammenfassen, Endanschläge
    const auto drag = [&](const QModelIndex& index, double from, double to) {
        const QRectF r = QRectF(FeatureDelegate::sliderRect(tree->visualRect(index))).adjusted(7, 0, -7, 0);
        const auto at = [&](double t) { return QPointF(r.left() + r.width() * t, r.center().y()); };
        const auto mouse = [&](QEvent::Type type, double t, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at(t), tree->viewport()->mapToGlobal(at(t)), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(tree->viewport(), &e);
        };
        mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
        for (int i = 1; i <= 20; ++i) {
            mouse(QEvent::MouseMove, from + (to - from) * i / 20, Qt::LeftButton);
            waitFor([] { return false; }, 10);
        }
        mouse(QEvent::MouseButtonRelease, to, Qt::NoButton);
    };
    const double highest = maximumOf(session, "ExposureTime");
    drag(valueIndex("ExposureTime"), 0.5, 1.3);
    CHECK(waitFor([&] { return std::abs(read("ExposureTime").toDouble() - highest) < 1; }));
    drag(valueIndex("ExposureTime"), 0.9, 0.5);
    waitFor([] { return false; }, 1500);
    const double middle = read("ExposureTime").toDouble();
    CHECK(middle > highest / 1e5 && middle < highest / 10);  // logarithmisch: die Mitte liegt weit unten
    CHECK(tree->viewport()->findChild<QLineEdit*>() == nullptr);
    std::printf("Regler: ganz rechts %g, Mitte %g, angezeigt %s\n", highest, middle, valueIndex("ExposureTime").data().toString().toLatin1().constData());
    click(tree, valueIndex("ExposureTime"), 0.8);
    enterText(tree, exposure);
    CHECK(waitFor([&] { return read("ExposureTime") == exposure; }));

    // Auswahl, während der Aufnahme gesperrt: wird angehalten und wieder gestartet
    search->setText("PixelFormat");
    const QString format = read("PixelFormat");
    CHECK(waitFor([&] { return valueIndex("PixelFormat").data().toString() == format; }));
    click(tree, valueIndex("PixelFormat"));
    auto* box = tree->viewport()->findChild<QComboBox*>();
    if (box) {
        const int i = box->findData("Mono8");
        CHECK(i >= 0);
        box->setCurrentIndex(i);
        emit box->activated(i);
        CHECK(waitFor([&] { return valueIndex("PixelFormat").data().toString() == "Mono8"; }) && read("PixelFormat") == "Mono8");
    } else {
        CHECK(false && "PixelFormat nicht änderbar");
    }
    control->setFeature("PixelFormat", format);
    CHECK(waitFor([&] { return read("PixelFormat") == format; }));

    // Selektor in der Beschreibung, Befehl per Klick
    search->setText("Trigger");
    waitFor([] { return false; }, 300);
    click(tree, valueIndex("TriggerMode").siblingAtColumn(0));
    waitFor([] { return false; }, 300);
    bool described = false;
    for (const QLabel* l : panel.findChildren<QLabel*>()) described |= l->text().contains("TriggerMode") && l->text().contains("TriggerSelector");
    CHECK(described);
    if (argc > 3) CHECK(panel.grab().save(argv[3]));
    int succeeded = 0;
    QObject::connect(control, &CameraControl::succeeded, &app, [&] { ++succeeded; });
    click(tree, valueIndex("TriggerSoftware"));
    CHECK(waitFor([&] { return succeeded > 0; }));

    // Start und Stop aus dem Baum laufen über die Sitzung.
    search->setText("Acquisition");
    waitFor([] { return false; }, 300);
    click(tree, valueIndex("AcquisitionStop"));
    CHECK(waitFor([&] { return !running; }));
    click(tree, valueIndex("AcquisitionStart"));
    CHECK(waitFor([&] { return running.load(); }));

    // Module des Producers: Features oder eine Erklärung
    search->clear();
    for (int i = 1; i < module->count(); ++i) {
        module->setCurrentIndex(i);
        waitFor([] { return false; }, 500);
        bool explained = false;
        for (const QLabel* l : panel.findChildren<QLabel*>()) explained |= l->text().contains("offers no features");
        std::printf("%s: %d\n", qPrintable(module->currentText()), countRows(rows));
        CHECK(countRows(rows) > 0 || explained);
    }
    panel.setControl(nullptr);
    std::printf(failures ? "%d Fehler\n" : "alles in Ordnung\n", failures);
    return failures ? 1 : 0;
}
