/**
 * @file main.cpp
 * @brief Programmstart und Kommandozeile.
 */
#include "appstyle.h"
#include "bench.h"
#include "discovery.h"
#include "imageview.h"
#include "mainwindow.h"
#include "synthetic.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QLocale>
#include <QRegularExpression>
#include <QSurfaceFormat>
#include <QTimer>

#include <algorithm>
#include <string_view>

int main(int argc, char** argv) {
    // Suchprozess, siehe Discovery. Ohne Oberfläche, damit er schnell startet.
    if (argc == 3 && std::string_view(argv[1]) == "--scan") {
        const QCoreApplication app(argc, argv);
        scanProducer(QCoreApplication::arguments().at(2));
    }
    // Muss vor QApplication feststehen. Nur zum Messen: Ohne VSync zählt nur die eigene Rechenzeit, dafür kann das Bild reißen.
    if (std::any_of(argv, argv + argc, [](const char* a) { return std::string_view(a) == "--no-vsync"; })) {
        QSurfaceFormat format = QSurfaceFormat::defaultFormat();
        format.setSwapInterval(0);
        QSurfaceFormat::setDefaultFormat(format);
    }
    QApplication app(argc, argv);
    QApplication::setApplicationName("gtw_viewer");
    // Für Tests lassen sich eigene Einstellungen verwenden, damit sie die des Benutzers nicht ändern.
    QApplication::setOrganizationName(qEnvironmentVariable("GTW_VIEWER_SETTINGS", "gtw_viewer"));
    QApplication::setApplicationVersion(VIEWER_VERSION);
    applyAppStyle();
    QIcon icon;
    for (const int size : {16, 24, 32, 48, 64, 256}) icon.addFile(QStringLiteral(":/icon_%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);
    // Englisch wie die Oberfläche, unabhängig von der Einstellung des PCs
    QLocale locale(QLocale::English, QLocale::UnitedStates);
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    QLocale::setDefault(locale);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption synthetic("synthetic", "Test images, for example 14192x10640,BayerRG12p,22", "WxH,format,fps");
    const QCommandLineOption open("open", "Open a camera, selection \"Producer|Interface|Camera\" as in gtw::open", "selection");
    const QCommandLineOption openLast("open-last", "Open the last used camera");
    const QCommandLineOption play("play", "Play an image sequence", "file");
    const QCommandLineOption bench("bench", "Measure the display, result as JSON", "file");
    const QCommandLineOption seconds("seconds", "Duration per view while measuring", "s", "5");
    const QCommandLineOption rate("max-rate", "Maximum display rate, 0 for no limit, default 30 from 50 MP on", "fps", "-1");
    const QCommandLineOption maximized("maximized", "Open the window maximized");
    const QCommandLineOption screenshot("screenshot", "Save a picture of the window after --seconds and quit", "file");
    const QCommandLineOption noVsync("no-vsync", "Do not wait for the monitor, for measuring only");
    parser.addOptions({open, openLast, play, synthetic, bench, seconds, rate, maximized, noVsync, screenshot});
    parser.process(app);

    MainWindow window;
    window.imageView()->setMaxRate(parser.value(rate).toDouble());
    if (parser.isSet(maximized)) window.showMaximized();
    else window.show();
    if (parser.isSet(synthetic)) {
        const auto match = QRegularExpression("^(\\d+)x(\\d+),(\\w+),([\\d.]+)$").match(parser.value(synthetic));
        const PixelFormat* format = findPixelFormat(std::string_view(match.captured(3).toStdString()));
        const int width = match.captured(1).toInt();
        const int height = match.captured(2).toInt();
        const double fps = match.captured(4).toDouble();
        if (!match.hasMatch() || !format || width < 2 || height < 2 || width > 65536 || height > 65536 || fps <= 0) {
            qCritical("--synthetic: %s is invalid", qPrintable(parser.value(synthetic)));
            return 2;
        }
        window.openSource([=] { return std::make_unique<SyntheticSource>(width, height, *format, fps); }, "Test image " + parser.value(synthetic));
    } else if (parser.isSet(play)) {
        window.openSequence(QFileInfo(parser.value(play)).absoluteFilePath());
    } else if (parser.isSet(open)) {
        window.openMatching(parser.value(open));
    } else if (parser.isSet(openLast)) {
        window.openLast();
    } else {
        window.search();
    }
    if (parser.isSet(screenshot))
        QTimer::singleShot(static_cast<int>(parser.value(seconds).toDouble() * 1000), &window, [&] {
            window.grab().save(parser.value(screenshot));
            window.close();
        });
    if (parser.isSet(bench)) runBench(window, parser.value(bench), parser.value(seconds).toDouble());
    return QApplication::exec();
}
