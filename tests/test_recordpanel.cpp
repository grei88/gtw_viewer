/**
 * @file test_recordpanel.cpp
 * @brief Bedient Speichern, Aufzeichnen, Wiedergabe und Export wie ein Benutzer, mit künstlichen Bildern.
 *
 * Aufruf: test_recordpanel [Bild.png]. Mit Namen entsteht dort ein Bild der Bedienleiste.
 */
#include "appstyle.h"
#include "check.h"
#include "imageview.h"
#include "recordpanel.h"
#include "session.h"
#include "synthetic.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTemporaryDir>

namespace {

template <class T>
T* named(QWidget& parent, const char* name) {
    for (T* w : parent.findChildren<T*>())
        if (w->accessibleName() == name) return w;
    std::printf("Bedienelement fehlt: %s\n", name);
    std::exit(1);
}

QStringList files(const QString& folder, const char* pattern) { return QDir(folder).entryList({pattern}, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time); }

}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication::setOrganizationName("gtw_viewer_test");
    QSettings().clear();
    applyAppStyle();
    const QTemporaryDir temporary;
    const QString folder = temporary.path() + QStringLiteral("/neu/Bilder \u00E4");  // entsteht erst beim Speichern

    ImageView view;
    view.resize(500, 400);
    view.show();
    RecordPanel panel(view);
    panel.resize(360, 640);
    named<QLineEdit>(panel, "Target folder")->setText(folder);
    QString text;
    bool failed = false;
    QObject::connect(&panel, &RecordPanel::message, &panel, [&](const QString& t, bool f) {
        text = t;
        failed = f;
    });
    std::atomic<bool> running{false};
    std::atomic<uint64_t> frames{0};
    std::atomic<uint64_t> lastId{0};
    const FrameSink sink = [&](FramePtr f) {
        lastId = f->id;
        ++frames;
        panel.offer(f);
        view.setFrame(std::move(f));
    };
    const auto recordingEnds = [&](int ms = 30000) { return waitFor([&] { return !panel.isActive(); }, ms); };
    const auto shows = [&](const QString& part) {
        for (const QLabel* l : panel.findChildren<QLabel*>())
            if (l->text().contains(part)) return true;
        return false;
    };

    auto session = std::make_unique<Session>([] { return std::make_unique<SyntheticSource>(1000, 800, *findPixelFormat(std::string_view("BayerRG12p")), 50); }, sink);
    QObject::connect(session.get(), &Session::runningChanged, &app, [&](bool on) { running = on; });
    session->open();
    CHECK(waitFor([&] { return running && view.frame(); }));
    panel.setSource(session.get(), "Test cam/7", {});
    panel.setRates(50, 60e6);
    CHECK(waitFor([&] { return shows("enough for"); }));  // auch bei einem Ordner, den es noch nicht gibt
    if (argc > 1) {
        panel.show();
        waitFor([] { return false; }, 300);
        CHECK(panel.grab().save(argv[1]));
    }

    // Einzelbilder in allen Formaten, zwei schnell hintereinander
    auto* imageFormat = named<QComboBox>(panel, "Image format");
    const struct {
        const char* pattern;
        QImage::Format format;
    } expected[] = {{"*.tif", QImage::Format_Invalid}, {"*.tif", QImage::Format_Invalid}, {"*.png", QImage::Format_RGBX64}, {"*.raw", QImage::Format_Invalid}, {"*.png", QImage::Format_Invalid}};
    for (int i = 0; i < 5; ++i) {
        const auto before = files(folder, expected[i].pattern).size();
        imageFormat->setCurrentIndex(i);
        text.clear();
        panel.saveImage();
        if (i == 0) panel.saveImage();
        CHECK(waitFor([&] { return text.startsWith("Saved"); }) && !failed);
        CHECK(waitFor([&] { return files(folder, expected[i].pattern).size() == before + (i == 0 ? 2 : 1); }));
        waitFor([] { return false; }, i == 0 ? 300 : 0);
    }
    CHECK(files(folder, "*.raw.json").size() == 1 && QFileInfo(folder + "/" + files(folder, "*.raw").first()).size() == 1000 * 800 * 3 / 2);
    bool deep = false;
    for (const QString& f : files(folder, "*.png")) {
        const QImage image(folder + "/" + f);
        CHECK(!image.isNull());
        if (image.size() == QSize(1000, 800)) deep = image.depth() == 64 || image.depth() == 48;
    }
    CHECK(deep);
    CHECK(files(folder, "Test_cam_7_*").size() == 7);

    // Sequenz mit fester Länge: lückenlos, danach wieder normale Bufferzahl und laufendes Bild
    auto* format = named<QComboBox>(panel, "Recording format");
    auto* limit = named<QComboBox>(panel, "Limit");
    auto* limitValue = named<QSpinBox>(panel, "Limit value");
    named<QDoubleSpinBox>(panel, "Buffer memory")->setValue(0.5);
    format->setCurrentIndex(0);
    limit->setCurrentIndex(1);
    limitValue->setValue(20);
    panel.toggle();
    CHECK(panel.isActive() && recordingEnds() && shows("20 images saved"));
    const QString path = folder + "/" + files(folder, "*.gtwseq").value(0);
    {
        SequenceReader reader(path.toStdU16String());
        CHECK(reader.isComplete() && reader.size() == 20 && reader.description().find("gtw_viewer") != std::string::npos);
        for (size_t i = 1; i < reader.size(); ++i) CHECK(reader.entry(i).id == reader.entry(i - 1).id + 1 && reader.entry(i).missing == 0);
        CHECK(std::abs(recordedRate(reader) - 50) < 8);
    }
    uint64_t count = frames;
    CHECK(waitFor([&] { return frames > count + 5; }));
    std::atomic<int> buffers{0};
    session->run([&](FrameSource* s) { buffers = s->buffers(); });
    CHECK(waitFor([&] { return buffers == 8; }));

    // Von Hand beenden, sofort noch einmal, und beenden während der Vorbereitung
    limit->setCurrentIndex(0);
    panel.toggle();
    waitFor([] { return false; }, 700);
    panel.toggle();
    CHECK(recordingEnds() && files(folder, "*.gtwseq").size() == 2);
    panel.toggle();
    panel.stop();
    CHECK(recordingEnds() && !panel.isActive());
    count = frames;
    CHECK(waitFor([&] { return frames > count + 5; }));

    // Unbrauchbarer Ordner
    QLineEdit* line = named<QLineEdit>(panel, "Target folder");
    line->setText("Q:/gibt/es/nicht");
    panel.toggle();
    CHECK(!panel.isActive() && shows("cannot be created"));
    line->setText(folder);

    // Quelle schließen, während noch aufgezeichnet wird: Datei muss vollständig sein.
    panel.toggle();
    waitFor([] { return false; }, 700);
    panel.setSource(nullptr, {}, {});
    session.reset();
    CHECK(recordingEnds());
    for (const QString& f : files(folder, "*.gtwseq")) CHECK(SequenceReader((folder + "/" + f).toStdU16String()).isComplete());

    // Wiedergabe
    auto control = std::make_shared<PlaybackControl>();
    PlaybackBar bar;
    bar.setControl(control);
    session = std::make_unique<Session>([&] { return std::make_unique<PlaybackSource>(path.toStdU16String(), control); }, sink);
    frames = 0;
    session->open();
    CHECK(waitFor([&] { return frames > 25; }));  // läuft endlos
    SequenceReader reader(path.toStdU16String());
    control->setPlaying(false);
    waitFor([] { return false; }, 100);
    for (const int i : {7, 0, 19}) {
        control->seek(i);
        CHECK(waitFor([&] { return lastId == reader.entry(static_cast<size_t>(i)).id; }));
    }
    control->seek(1000);
    CHECK(control->state().position == 19);
    control->step(-1);
    CHECK(waitFor([&] { return lastId == reader.entry(18).id; }));
    named<QSlider>(bar, "Position")->setValue(3);
    CHECK(waitFor([&] { return lastId == reader.entry(3).id; }));
    control->setLoop(false);
    control->setRate(500);
    control->setPlaying(true);
    CHECK(waitFor([&] { return !control->state().playing; }) && control->state().position == 19);
    count = frames;
    control->setPlaying(true);  // am Ende: noch einmal von vorn
    CHECK(waitFor([&] { return frames == count + 20; }));

    // Export: jedes Bild genau einmal
    panel.setSource(session.get(), "export", path);
    for (const int kind : {1, 2, 3}) {
        format->setCurrentIndex(kind);
        panel.toggle();
        CHECK(panel.isActive() && recordingEnds(60000) && shows("20 images saved"));
    }
    int tiffs = 0;
    for (const QString& d : files(folder, "export_*"))
        if (QFileInfo(folder + "/" + d).isDir()) tiffs += static_cast<int>(files(folder + "/" + d, "export_*.tif").size());
    CHECK(tiffs == 40);
    const QStringList videos = files(folder, "export_*.mp4");
    CHECK(videos.size() == 1 && QFileInfo(folder + "/" + videos.value(0)).size() > 20000);
    panel.setSource(nullptr, {}, {});
    session.reset();
    QSettings().clear();
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
