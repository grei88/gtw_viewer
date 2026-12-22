/**
 * @file live_features.cpp
 * @brief Von Hand zu starten: Feature-Liste einer echten Kamera und Wiederherstellen nach einem Neustart.
 *
 * Aufruf: live_features Producer.cti Seriennummer Liste.txt [Feature Wert ...]. Schreibt alle Features mit Kategorie und Wert in
 * die Datei. Mit Features dahinter ändert es diese und einige des Schnellzugriffs, startet die Kamera mit DeviceReset neu
 * und prüft, ob danach alles wieder stimmt. Am Ende hat die Kamera ihre Werte vom Anfang.
 */
#include "cameracontrol.h"
#include "camerasource.h"
#include "check.h"

#include <QFile>

#include <atomic>
#include <cmath>

int main(int argc, char** argv) {
    const QCoreApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 4) return 2;
    gtw::CameraInfo info;
    {
        gtw::detail::System system(argv[1]);
        for (const auto& c : system.cameras(argv[1], 1000))
            if (c.serial == argv[2]) info = c;
    }
    std::atomic<uint64_t> frames{0};
    std::atomic<int> width{0};
    Session session([info] { return std::make_unique<CameraSource>(info); }, [&](FramePtr f) {
        width = f->width;
        ++frames;
    });
    auto* control = new CameraControl(session, &session);
    std::shared_ptr<const CameraState> state;
    std::shared_ptr<const FeatureCatalog> catalog;
    std::shared_ptr<const std::vector<FeatureSnapshot>> values;
    QString error;
    int updates = 0;
    int lost = 0;
    int back = 0;
    int restored = -1;
    QStringList problems;
    QObject::connect(control, &CameraControl::changed, &app, [&](const auto& s) { state = s; ++updates; });
    QObject::connect(control, &CameraControl::catalogLoaded, &app, [&](const auto& c) { catalog = c; });
    QObject::connect(control, &CameraControl::featuresRead, &app, [&](const auto& v) { values = v; });
    QObject::connect(control, &CameraControl::failed, &app, [&](const QString& t) { error = t; });
    QObject::connect(control, &CameraControl::restored, &app, [&](int n, const QStringList& p) { restored = n; problems = p; });
    QObject::connect(&session, &Session::connectionLost, &app, [&] { ++lost; });
    QObject::connect(&session, &Session::reconnected, &app, [&] { ++back; });
    const auto settled = [&](auto&& action) {
        const int before = updates;
        action();
        return waitFor([&] { return updates > before; }, 10000);
    };
    const auto read = [&](const QStringList& names) {
        values.reset();
        control->readFeatures(names);
        return waitFor([&] { return values != nullptr; }, 20000);
    };

    session.open();
    CHECK(waitFor([&] { return frames > 2; }, 15000));
    QElapsedTimer timer;
    timer.start();
    control->loadCatalog(GTW_MODULE_CAMERA);
    CHECK(waitFor([&] { return catalog != nullptr; }, 20000) && catalog->error.isEmpty());
    std::printf("Baum laden: %lld ms, %d Kategorien, %d Features\n", static_cast<long long>(timer.elapsed()), static_cast<int>(catalog->categories.size()), static_cast<int>(catalog->features.size()));
    QStringList all;
    for (const FeatureNode& f : catalog->features) all << QString::fromStdString(f.info.name);
    timer.start();
    CHECK(read(all) && static_cast<qsizetype>(values->size()) == all.size());
    std::printf("Alle Werte lesen: %lld ms\n", static_cast<long long>(timer.elapsed()));
    QFile file(argv[3]);
    CHECK(file.open(QIODevice::WriteOnly));
    for (const FeatureSnapshot& f : *values) file.write(QByteArray::fromStdString(f.info.category + "/" + f.info.name + "=" + (f.info.type == GTW_TYPE_REGISTER ? "" : f.value) + "\n"));
    file.close();

    if (argc > 5) {
        CHECK(settled([&] { control->refresh(); }));
        const CameraState original = *state;
        std::vector<std::pair<QString, QVariant>> changes;
        std::vector<std::pair<QString, QVariant>> undo;
        QStringList names;
        for (int i = 4; i + 1 < argc; i += 2) names << argv[i];
        CHECK(read(names));
        for (int i = 0; i < names.size(); ++i) {
            const FeatureSnapshot& f = (*values)[static_cast<size_t>(i)];
            const auto toValue = [&](const QString& t) { return f.info.type == GTW_TYPE_BOOL ? QVariant(t == "true") : f.info.type == GTW_TYPE_ENUM ? QVariant(t) : parseFeature(f.info, t); };
            changes.emplace_back(names[i], toValue(argv[5 + 2 * i]));
            undo.emplace_back(names[i], toValue(QString::fromStdString(f.value)));
        }
        for (const auto& [name, value] : changes) CHECK(settled([&] { control->setFeature(name, value); }));
        CHECK(settled([&] { control->set(Role::pixelFormat, "Mono12Packed"); }));
        CHECK(settled([&] { control->setRoi({200, 100, 800, 600}); }));
        CHECK(settled([&] { control->set(Role::exposure, 7000.0); }));
        CHECK(settled([&] { control->set(Role::frameRate, 11.0); }));
        CHECK(settled([&] { control->set(Role::gain, 4.0); }));
        CHECK(settled([&] { control->refresh(); }) && error.isEmpty());
        CHECK(read(names));
        const auto wanted = values;
        const CameraState before = *state;

        // Am Gedächtnis vorbei neu starten, wie bei einem Stromausfall.
        session.run([](FrameSource* s) { dynamic_cast<CameraSource*>(s)->camera().execute("DeviceReset", 0); });
        timer.start();
        CHECK(waitFor([&] { return lost == 1; }, 20000));
        std::printf("Verloren nach %.1f s\n", static_cast<double>(timer.elapsed()) / 1000);
        CHECK(waitFor([&] { return back == 1; }, 60000));
        const uint64_t count = frames;
        CHECK(waitFor([&] { return frames > count + 3; }, 20000));
        std::printf("Bilder wieder nach %.1f s, %d wiederhergestellt, Probleme: %s\n", static_cast<double>(timer.elapsed()) / 1000, restored, qPrintable(problems.join(", ")));
        CHECK(restored > 0 && problems.isEmpty() && width == 800);
        CHECK(settled([&] { control->refresh(); }));
        CHECK(state->roi == before.roi);
        for (const Role r : {Role::pixelFormat, Role::exposureAuto, Role::gainAuto, Role::triggerMode, Role::triggerSource, Role::triggerSelector})
            if (before.get(r)) CHECK(state->get(r) && state->get(r)->text == before.get(r)->text);
        for (const Role r : {Role::exposure, Role::frameRate, Role::gain}) CHECK(std::abs(state->get(r)->number - before.get(r)->number) < 0.1);
        CHECK(read(names));
        for (size_t i = 0; i < wanted->size(); ++i) {
            std::printf("  %s: %s, vorher %s\n", (*wanted)[i].info.name.c_str(), (*values)[i].value.c_str(), (*wanted)[i].value.c_str());
            CHECK((*values)[i].value == (*wanted)[i].value);
        }

        // Zurück zum Anfang
        for (const auto& [name, value] : undo) CHECK(settled([&] { control->setFeature(name, value); }));
        CHECK(settled([&] { control->set(Role::pixelFormat, QString::fromStdString(original.get(Role::pixelFormat)->text)); }));
        CHECK(settled([&] { control->setRoi(original.roi); }));
        for (const Role r : {Role::exposure, Role::frameRate, Role::gain}) CHECK(settled([&] { control->set(r, original.get(r)->number); }));
        CHECK(error.isEmpty());
        if (!error.isEmpty()) std::printf("Meldung: %s\n", qPrintable(error));
    }
    std::printf(failures ? "%d Fehler\n" : "alles in Ordnung\n", failures);
    return failures ? 1 : 0;
}
