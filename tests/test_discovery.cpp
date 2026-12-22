/**
 * @file test_discovery.cpp
 * @brief Suche mit fehlerhaften Producern, Dialog und Zusammenfassen der Funde.
 *
 * Aufruf: test_discovery Viewer Absturz.cti Hänger.cti [Bild.png weitere.cti ...]. Mit weiteren Producern wird nur der Dialog
 * damit gezeigt und als Bild gespeichert.
 */
#include "appstyle.h"
#include "check.h"
#include "discoverydialog.h"

#include <QApplication>
#include <QFileInfo>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTreeWidget>

namespace {

CameraRoute route(const char* producer, const char* model, const char* serial, gtw_access_status status, const char* id = "x") {
    CameraRoute r;
    r.info.producer = producer;
    r.info.model = model;
    r.info.serial = serial;
    r.info.id = id;
    r.info.status = status;
    return r;
}

void testGrouping() {
    const auto g = groupCameras({route("a.cti", "Cam", "1", GTW_STATUS_BUSY), route("a.cti", "Cam", "2", GTW_STATUS_READ_WRITE),
                                 route("b.cti", "CAM", "1", GTW_STATUS_READ_WRITE), route("a.cti", "Ohne", "", GTW_STATUS_READ_WRITE),
                                 route("b.cti", "Ohne", "", GTW_STATUS_READ_WRITE), route("b.cti", "Andere", "2", GTW_STATUS_BUSY)});
    CHECK(g.size() == 5);
    CHECK(g[0].routes.size() == 2 && g[0].selected == 1);  // der freie Weg
    CHECK(g[1].routes.size() == 1 && g[4].selected == 0);

    CameraRoute r = route("C:/Pfad/\xC3\xA4.cti", "M\"x", "9", GTW_STATUS_BUSY, "id|1");
    r.info.interfaceId = "if";
    const CameraRoute copy = CameraRoute::fromJson(r.toJson());
    CHECK(copy.info.producer == r.info.producer && copy.info.model == r.info.model && copy.info.id == r.info.id);
    CHECK(copy.info.interfaceId == "if" && copy.info.status == GTW_STATUS_BUSY);
    CHECK(CameraRoute::fromJson({}).info.id.empty());
}

void testBadProducers(const QString& viewer, const QString& crash, const QString& hang) {
    const QTemporaryDir dir;
    const QString text = dir.filePath("text.cti");
    QFile file(text);
    CHECK(file.open(QIODevice::WriteOnly) && file.write("keine DLL") > 0);
    file.close();

    Discovery d(viewer, {crash, hang, text, dir.filePath("fehlt.cti"), crash + "x"}, {crash + "X"});
    d.setTimeout(4000);
    bool finished = false;
    QObject::connect(&d, &Discovery::finished, [&] { finished = true; });
    d.scan();
    CHECK(d.isRunning());
    CHECK(waitFor([&] { return finished; }, 30000));
    const auto& p = d.producers();
    CHECK(p[0].state == Producer::State::failed && p[0].message.contains("crashed"));
    CHECK(p[1].state == Producer::State::failed && p[1].message.contains("No response"));
    CHECK(p[2].state == Producer::State::failed && !p[2].message.isEmpty());
    CHECK(p[3].state == Producer::State::failed && !p[3].message.isEmpty());
    CHECK(!p[4].enabled && p[4].state == Producer::State::idle);  // abgeschaltet: nie geladen
    CHECK(d.cameras().empty());

    // Abschalten während der Suche beendet den Prozess sofort.
    d.setEnabled(1, false);
    d.setEnabled(1, true);
    CHECK(d.isRunning() && d.currentIndex() == 1);
    d.setEnabled(1, false);
    CHECK(!d.isRunning() && p[1].state == Producer::State::idle);
    CHECK(!d.add(text) && d.add(dir.filePath("neu.cti")));
    CHECK(waitFor([&] { return !d.isRunning(); }, 10000) && d.producers().size() == 6);

    Discovery broken("gibt-es-nicht.exe", {text}, {});
    broken.scan();
    CHECK(waitFor([&] { return !broken.isRunning(); }) && broken.producers()[0].state == Producer::State::failed);
}

void testDialog(const QString& viewer, const QStringList& producers, const QString& picture) {
    auto* discovery = new Discovery(viewer, producers, {producers.last()});
    DiscoveryDialog dialog(discovery);
    dialog.show();
    CHECK(waitFor([&] { return !discovery->isRunning(); }, 60000));
    waitFor([] { return false; }, 100);
    const auto lists = dialog.findChildren<QTreeWidget*>();
    CHECK(lists.size() == 2);
    for (const QPushButton* b : dialog.findChildren<QPushButton*>()) CHECK(b->isDefault() == (b->text() == "Open"));
    for (const QTreeWidget* list : lists) {
        const bool isProducers = list->headerItem()->text(0) == "Producer";
        CHECK(list->topLevelItemCount() == (isProducers ? producers.size() : static_cast<qsizetype>(discovery->cameras().size())));
    }
    if (!picture.isEmpty()) CHECK(dialog.grab().save(picture));
}

}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("gtw_viewer_test");  // nicht die Einstellungen des Benutzers ändern
    applyAppStyle();
    const QStringList a = QApplication::arguments();
    if (a.size() < 4) return 2;
    if (a.size() > 5) {
        testDialog(a[1], a.mid(5) << a[2] << a[3], a[4]);
    } else {
        testGrouping();
        testBadProducers(a[1], a[2], a[3]);
        testDialog(a[1], {a[2], a[3]}, {});
    }
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
