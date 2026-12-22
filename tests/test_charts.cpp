/**
 * @file test_charts.cpp
 * @brief Prüft Kontrast und Farben auf der GPU, das Ziehen im Histogramm und die Auswertung im Hintergrund.
 *
 * Aufruf: test_charts [Ordner]. Mit Ordner entstehen dort Bilder der Diagramme zum Ansehen.
 */
#include "analyzer.h"
#include "appstyle.h"
#include "charts.h"
#include "check.h"
#include "synthetic.h"
#include "valuecontrol.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QGridLayout>
#include <QMouseEvent>

namespace {

struct Held {
    Frame frame;
    std::vector<uint8_t> data;
};

FramePtr makeFrame(const char* format, int width, int height, const std::function<int(int, int)>& value) {
    auto held = std::make_shared<Held>();
    const PixelFormat& f = *findPixelFormat(std::string_view(format));
    const size_t stride = (static_cast<size_t>(width) * f.storedBits() + 7) / 8;
    held->data.assign(stride * height, 0);
    for (int y = 0; y < height; ++y)
        for (int i = 0; i < width * f.channels; ++i) packValue(f.packing, held->data.data() + stride * y, i, static_cast<uint16_t>(value(i, y)));
    held->frame.data = held->data.data();
    held->frame.size = held->data.size();
    held->frame.width = width;
    held->frame.height = height;
    held->frame.stride = stride;
    held->frame.format = &f;
    return FramePtr(held, &held->frame);
}

void mouse(QWidget* w, QEvent::Type type, QPointF pos, Qt::MouseButtons buttons) {
    QMouseEvent e(type, pos, w->mapToGlobal(pos), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}

bool close(QColor c, const std::array<float, 3>& want, int tolerance = 3) {
    const int have[] = {c.red(), c.green(), c.blue()};
    for (int i = 0; i < 3; ++i)
        if (std::abs(have[i] - want[i] * 255) > tolerance) return false;
    return true;
}

// Verlauf 0 bis 4095 über 64 Pixel, je Pixel ein Feld von 8 x 8 Bildpunkten
void testTone() {
    ImageView view;
    view.resize(512, 128);
    view.show();
    const auto level = [](int x, int) { return x * 65; };  // 0 .. 4095
    view.setFrame(makeFrame("Mono12", 64, 16, level));
    CHECK(waitFor([&] { return view.shownFrames() == 1; }));
    const auto test = [&](const Tone& tone, const char* name) {
        view.setTone(tone);
        const QImage image = view.grabFramebuffer();
        const double scale = static_cast<double>(image.width()) / view.width();
        int wrong = 0;
        for (int x = 0; x < 64; ++x) {
            const QPointF p = view.toWidget(QPointF(x + 0.5, 8.5)) * scale;
            const float v = static_cast<float>(level(x, 0)) / 4095;
            std::array<float, 3> want = colormap(tone.map, tone.apply(v));
            if (tone.clipping && x == 63) want = {1.0f, 0.1f, 0.1f};
            if (tone.clipping && x == 0) want = {0.15f, 0.35f, 1.0f};
            wrong += !close(image.pixelColor(p.toPoint()), want);
        }
        if (wrong) std::printf("%s: %d Felder falsch\n", name, wrong);
        CHECK(wrong == 0);
    };
    test({}, "linear");
    test({0.2f, 0.6f, 1, 0, false}, "gespreizt");
    test({0, 1, 2.2f, 0, false}, "Gamma");
    test({0.1f, 0.9f, 0.5f, 1, false}, "Viridis");
    test({0, 1, 1, 2, false}, "Inferno");
    test({0, 1, 1, 0, true}, "Markierung");
    test({0.3f, 0.5f, 1, 2, true}, "Markierung mit Falschfarben");
    // Fadenkreuz genau in der Mitte des Pixels
    view.setTone({});
    view.setCross(true, {20, 4}, 1);
    const QImage image = view.grabFramebuffer();
    const double scale = static_cast<double>(image.width()) / view.width();
    const std::array<float, 3> accent{1.0f, 0.69f, 0.19f};
    CHECK(close(image.pixelColor((view.toWidget(QPointF(20.5, 12.5)) * scale).toPoint()), accent) && close(image.pixelColor((view.toWidget(QPointF(50.5, 4.5)) * scale).toPoint()), accent));
    CHECK(!close(image.pixelColor((view.toWidget(QPointF(21.5, 12.5)) * scale).toPoint()), accent));
}

void testDragging() {
    HistogramChart chart;
    chart.resize(416, 240);
    Tone tone;
    QObject::connect(&chart, &HistogramChart::rangeDragged, &chart, [&](double b, double w) {
        tone.black = static_cast<float>(b);
        tone.white = static_cast<float>(w);
        chart.setTone(tone);
    });
    const auto at = [](double t) { return QPointF(8 + 400 * t, 100); };
    const auto drag = [&](double from, double to) {
        mouse(&chart, QEvent::MouseButtonPress, at(from), Qt::LeftButton);
        mouse(&chart, QEvent::MouseMove, at(to), Qt::LeftButton);
        mouse(&chart, QEvent::MouseButtonRelease, at(to), Qt::NoButton);
    };
    drag(0, 0.25);
    CHECK(std::abs(tone.black - 0.25f) < 0.01f && tone.white == 1);
    drag(1, 0.5);
    CHECK(std::abs(tone.white - 0.5f) < 0.01f);
    drag(0.75, 0.9);  // daneben
    CHECK(std::abs(tone.white - 0.5f) < 0.01f);
    drag(0.5, 0.1);  // nicht am Schwarzpunkt vorbei
    CHECK(tone.white > tone.black && tone.white < 0.27f);
    drag(tone.white, 0.8);  // beide liegen übereinander und müssen sich wieder trennen lassen
    CHECK(tone.white > 0.7f || tone.black < 0.25f || tone.white - tone.black > 0.1f);
}

void testAnalyzer() {
    Analyzer analyzer;
    std::shared_ptr<const AnalysisResult> result;
    int results = 0;
    QObject::connect(&analyzer, &Analyzer::ready, &analyzer, [&](const auto& r) {
        result = r;
        ++results;
    });
    const FramePtr big = makeFrame("Mono8", 6000, 5000, [](int x, int y) { return (x + y) % 256; });
    analyzer.setFrame(big);
    CHECK(!waitFor([&] { return results > 0; }, 200));  // ohne Auftrag wird nicht gerechnet
    AnalysisRequest r;
    r.histogram = true;
    analyzer.setRequest(r);
    CHECK(waitFor([&] { return results > 0; }));
    // 30 MP: im Livebild nur teilweise, nach einer Pause vollständig
    CHECK(result->histogram.rowStep == 2 && result->row.channels == 0);
    CHECK(waitFor([&] { return result->histogram.rowStep == 1; }, 3000) && result->histogram.stats[0].count == 30000000);
    const int settled = results;
    CHECK(!waitFor([&] { return results > settled; }, 700));  // dann ist Ruhe
    r.whole = false;
    r.area = {10, 20, 110, 70};
    r.profiles = true;
    r.cross = {5, 99999};
    analyzer.setRequest(r);
    CHECK(waitFor([&] { return results > settled; }) && result->histogram.stats[0].count == 5000);
    CHECK(result->cross == QPoint(5, 4999) && result->row.values[0].size() == 6000 && result->column.values[0].size() == 5000);
    CHECK(result->row.values[0][3] == static_cast<float>((3 + 4999) % 256) && result->column.values[0][7] == 12);
    CHECK(waitFor([&] { return big.use_count() == 2; }));  // nur das neueste Bild wird festgehalten
    analyzer.setFrame(nullptr);
    CHECK(big.use_count() == 1);
}

// Mit englischer Zahlenschreibweise darf aus 12,5 nicht 125 werden. Auswahlen zeigen beide Namen.
void testInput() {
    QLocale locale(QLocale::English, QLocale::UnitedStates);
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    QLocale::setDefault(locale);
    ValueControl control("Gain", 2);
    FeatureValue gain;
    gain.info.type = GTW_TYPE_FLOAT;
    gain.info.access = GTW_FEATURE_READ_WRITE;
    gain.info.hasRange = true;
    gain.info.floatMax = 1000;
    control.ValueControl::show(&gain);
    double value = -1;
    QObject::connect(&control, &ValueControl::edited, &control, [&](double v) { value = v; });
    auto* box = control.findChild<QDoubleSpinBox*>();
    auto* line = box->findChild<QLineEdit*>();
    for (const auto& [text, want] : {std::pair("12,5", 12.5), std::pair("7.25", 7.25), std::pair("300", 300.0), std::pair("0,5", 0.5)}) {
        line->clear();
        for (const char c : std::string_view(text)) {
            QKeyEvent key(QEvent::KeyPress, 0, Qt::NoModifier, QString(QLatin1Char(c)));
            QCoreApplication::sendEvent(box, &key);
        }
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(box, &enter);
        if (value != want) std::printf("%s wurde %g\n", text, value);
        CHECK(value == want);
    }
    CHECK(box->text() == "0.50");

    QComboBox combo;
    FeatureValue mode;
    mode.info.type = GTW_TYPE_ENUM;
    mode.info.access = GTW_FEATURE_READ_WRITE;
    mode.text = "RisingEdge";
    mode.entries = {{"RisingEdge", "Rising Edge", 0, true}, {"Off", "Off", 1, true}, {"Hidden", "Hidden", 2, false}};
    showEntries(&combo, &mode);
    CHECK(combo.count() == 2 && combo.currentText() == "Rising Edge (RisingEdge)" && combo.itemText(1) == "Off" && combo.currentData() == "RisingEdge");
}

// Ein Profil mit starkem Rauschen über 14192 Pixel ist der teuerste Fall.
void testPaintTime() {
    ImageView view;
    view.resize(1600, 900);
    view.setFrame(makeFrame("BayerRG12p", 14192, 4, [](int x, int y) { return (x * 7919 + y * 104729) % 4096; }));
    view.fit();
    const FramePtr frame = view.frame();
    ThreadPool pool;
    const auto measure = [](QWidget& w, const char* name) {
        QImage image(w.size(), QImage::Format_RGB32);
        w.render(&image);
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 5; ++i) w.render(&image);
        const double ms = static_cast<double>(timer.nsecsElapsed()) / 5e6;
        std::printf("%s zeichnen: %.1f ms\n", name, ms);
#ifdef NDEBUG
        CHECK(ms < 12);  // zusammen unter einer Bildwiederholung bleiben, mit Reserve für langsamere PCs
#endif
    };
    ProfileView row(view, Qt::Horizontal);
    row.resize(1600, 130);
    row.setProfile(rowProfile(*frame, 1, 1), 1);
    measure(row, "Profil");
    HistogramChart chart;
    chart.resize(330, 1050);
    const Histogram h = makeHistogram(*frame, {0, 0, frame->width, frame->height}, 1, pool);
    chart.setHistogram(h);
    measure(chart, "Histogramm");
    chart.setLogarithmic(true);
    measure(chart, "Histogramm, logarithmisch");
    HistogramPanel panel(view);
    panel.resize(330, 1300);
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 5; ++i) panel.setHistogram(h);
    std::printf("setHistogram: %.1f ms\n", static_cast<double>(timer.nsecsElapsed()) / 5e6);
}

void savePictures(const QString& folder) {
    struct Case {
        const char* format;
        const char* name;
        double zoom;
    };
    for (const Case& c : {Case{"BayerRG12p", "bayer", 0}, Case{"Mono8", "mono", 0}, Case{"Mono12", "werte", 48}, Case{"RGB8", "rgbwerte", 60}}) {
        QWidget window;
        auto* grid = new QGridLayout(&window);
        grid->setSpacing(0);
        auto* view = new ImageView;
        auto* row = new ProfileView(*view, Qt::Horizontal);
        auto* column = new ProfileView(*view, Qt::Vertical);
        auto* panel = new HistogramPanel(*view);
        new ImageOverlay(*view);
        grid->addWidget(view, 0, 0);
        grid->addWidget(column, 0, 1);
        grid->addWidget(row, 1, 0);
        grid->addWidget(panel, 0, 2, 2, 1);
        grid->setColumnStretch(0, 1);
        grid->setRowStretch(0, 1);
        panel->setFixedWidth(330);
        window.resize(1250, 760);
        SyntheticSource source(1200, 1000, *findPixelFormat(std::string_view(c.format)), 10);
        Analyzer analyzer;
        QObject::connect(&analyzer, &Analyzer::ready, &window, [&](const auto& r) {
            panel->setHistogram(r->histogram);
            row->setProfile(r->row, r->cross.y());
            column->setProfile(r->column, r->cross.x());
            view->setCross(true, r->cross, 21);
        });
        AnalysisRequest r;
        r.histogram = r.profiles = true;
        r.average = 21;
        r.cross = {500, 400};
        analyzer.setRequest(r);
        source.start([&](FramePtr f) {
            analyzer.setFrame(f);
            view->setFrame(std::move(f));
        }, {});
        window.show();
        waitFor([&] { return view->shownFrames() > 3; });
        if (c.zoom > 0) view->setZoom(c.zoom, QPointF(300, 300));
        panel->findChildren<QComboBox*>().last()->setCurrentIndex(std::string_view(c.name) == "mono" ? 2 : 0);
        waitFor([] { return false; }, 600);
        CHECK(window.grab().save(folder + "/chart_" + c.name + ".png"));
        source.stop();
        view->setFrame(nullptr);
        analyzer.setFrame(nullptr);
    }
}

}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    applyAppStyle();
    if (argc > 1) {
        savePictures(argv[1]);
    } else {
        testTone();
        testDragging();
        testAnalyzer();
        testInput();
        testPaintTime();
    }
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
