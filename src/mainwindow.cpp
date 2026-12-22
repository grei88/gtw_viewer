/**
 * @file mainwindow.cpp
 * @brief Umsetzung von MainWindow.
 */
#include "mainwindow.h"

#include "analyzer.h"
#include "camerasource.h"
#include "charts.h"
#include "discoverydialog.h"
#include "featurepanel.h"
#include "imageview.h"
#include "quickpanel.h"
#include "recordpanel.h"
#include "unpack.h"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

namespace {

// Bei neuen Bereichen erhöhen. Eine ältere gespeicherte Anordnung würde sie an eine unpassende Stelle setzen.
constexpr int layoutVersion = 6;

void remember(const FoundCamera& camera) {
    QJsonArray routes;
    for (const CameraRoute& r : camera.routes) routes.append(r.toJson());
    QSettings().setValue("camera/last", QJsonDocument(QJsonObject{{"routes", routes}, {"selected", static_cast<int>(camera.selected)}}).toJson(QJsonDocument::Compact));
}

FoundCamera remembered() {
    const QJsonObject json = QJsonDocument::fromJson(QSettings().value("camera/last").toByteArray()).object();
    FoundCamera camera;
    for (const QJsonValue& r : json["routes"].toArray()) camera.routes.push_back(CameraRoute::fromJson(r.toObject()));
    camera.selected = static_cast<size_t>(std::max(0, json["selected"].toInt()));
    if (camera.selected >= camera.routes.size()) camera.selected = 0;
    return camera;
}

QString cameraTitle(const FoundCamera& camera) {
    const CameraRoute& r = camera.routes[camera.selected];
    return QStringLiteral("%1 %2 (%3)").arg(QString::fromStdString(r.info.model), QString::fromStdString(r.info.serial), r.producerName());
}

}

MainWindow::MainWindow() : view(new ImageView), quick(new QuickPanel(*view)), features(new FeaturePanel), analyzer(new Analyzer), histogram(new HistogramPanel(*view)), record(new RecordPanel(*view)), playback(new PlaybackBar), banner(new QLabel), rates(new QLabel), pixel(new QLabel), zoomLabel(new QLabel) {
    auto* center = new QWidget;
    auto* layout = new QVBoxLayout(center);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    banner->setStyleSheet("background: #7a4a12; color: white; padding: 6px;");
    banner->setWordWrap(true);
    banner->hide();
    layout->addWidget(banner);
    auto* imageGrid = new QGridLayout;
    imageGrid->setSpacing(0);
    imageGrid->addWidget(view, 0, 0);
    new ImageOverlay(*view);
    imageGrid->setRowStretch(0, 1);
    imageGrid->setColumnStretch(0, 1);
    buildProfiles(imageGrid);
    layout->addLayout(imageGrid, 1);
    layout->addWidget(playback);
    setAcceptDrops(true);
    setCentralWidget(center);
    setWindowTitle("gtw_viewer");
    resize(1280, 860);

    QToolBar* bar = addToolBar(tr("Tools"));
    bar->setObjectName("tools");
    bar->setMovable(false);
    QAction* searchAction = bar->addAction(tr("Find camera"));
    searchAction->setShortcut(QKeySequence::Open);
    connect(searchAction, &QAction::triggered, this, &MainWindow::search);
    QAction* sequenceAction = bar->addAction(tr("Open sequence"));
    connect(sequenceAction, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Open sequence"), QSettings().value("record/folder").toString(), tr("Image sequences (*.gtwseq)"));
        if (!path.isEmpty()) openSequence(path);
    });
    lastAction = bar->addAction(tr("Last camera"));
    lastAction->setEnabled(!remembered().routes.empty());
    connect(lastAction, &QAction::triggered, this, &MainWindow::openLast);
    bar->addSeparator();
    runAction = bar->addAction(tr("Start"));
    runAction->setShortcut(Qt::Key_F5);
    runAction->setEnabled(false);
    connect(runAction, &QAction::triggered, this, [this] {
        runAction->setEnabled(false);  // bis die Sitzung antwortet
        if (running) session->stop();
        else session->start();
    });
    bar->addSeparator();
    connect(bar->addAction(tr("Fit")), &QAction::triggered, view, &ImageView::fit);
    connect(bar->addAction(tr("1:1")), &QAction::triggered, view, [this] { view->setZoom(1, QPointF(view->width() / 2.0, view->height() / 2.0)); });
    QAction* smooth = bar->addAction(tr("Smooth"));
    smooth->setCheckable(true);
    connect(smooth, &QAction::toggled, view, &ImageView::setSmooth);

    auto* dock = new QDockWidget(tr("Quick access"));
    dock->setObjectName("quick");
    dock->setWidget(quick);
    quick->setRecordingCheck([this] { return record->isActive(); });
    addDockWidget(Qt::LeftDockWidgetArea, dock);
    auto* featureDock = new QDockWidget(tr("All features"));
    featureDock->setObjectName("features");
    featureDock->setWidget(features);
    addDockWidget(Qt::LeftDockWidgetArea, featureDock);
    tabifyDockWidget(dock, featureDock);
    dock->raise();
    setTabPosition(Qt::LeftDockWidgetArea, QTabWidget::North);
    resizeDocks({dock}, {470}, Qt::Horizontal);
    bar->addSeparator();
    bar->addAction(dock->toggleViewAction());
    bar->addAction(featureDock->toggleViewAction());
    auto* histogramDock = new QDockWidget(tr("Histogram"));
    histogramDock->setObjectName("histogram");
    histogramDock->setWidget(histogram);
    addDockWidget(Qt::RightDockWidgetArea, histogramDock);
    auto* recordDock = new QDockWidget(tr("Recording"));
    recordDock->setObjectName("recording");
    recordDock->setWidget(record);
    addDockWidget(Qt::RightDockWidgetArea, recordDock);
    tabifyDockWidget(histogramDock, recordDock);
    histogramDock->raise();
    setTabPosition(Qt::RightDockWidgetArea, QTabWidget::North);
    resizeDocks({histogramDock}, {360}, Qt::Horizontal);
    bar->addAction(histogramDock->toggleViewAction());
    bar->addAction(recordDock->toggleViewAction());
    connect(record, &RecordPanel::message, this, &MainWindow::showNote);
    bar->addAction(profileAction);
    connect(histogram, &HistogramPanel::requestChanged, this, &MainWindow::updateRequest);
    connect(view, &ImageView::viewChanged, this, &MainWindow::updateRequest);
    connect(analyzer, &Analyzer::ready, this, [this](const std::shared_ptr<const AnalysisResult>& r) {
        if (!view->frame()) return;
        if (r->histogram.channels) histogram->setHistogram(r->histogram);
        if (!r->row.channels || !profileAction->isChecked()) return;
        rowView->setProfile(r->row, r->cross.y());
        columnView->setProfile(r->column, r->cross.x());
        view->setCross(true, r->cross, profileAverage->value());
    });

    statusBar()->addWidget(rates, 1);
    statusBar()->addPermanentWidget(pixel);
    statusBar()->addPermanentWidget(zoomLabel);
    connect(view, &ImageView::viewChanged, this, [this] { zoomLabel->setText(QStringLiteral("%1 %").arg(view->zoom() * 100, 0, 'f', 1)); });
    connect(view, &ImageView::cursorMoved, this, [this](QPoint p) {
        cursor = p;
        updatePixel();
    });
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &MainWindow::updateStatus);
    timer->start(1000);
    sinceStatus.start();
    const QSettings settings;
    restoreGeometry(settings.value("window/geometry").toByteArray());
    restoreState(settings.value("window/state").toByteArray(), layoutVersion);
    profileAction->setChecked(settings.value("window/profiles", false).toBool());
}

MainWindow::~MainWindow() {
    record->stop();
    session.reset();
    // Auch Sitzungen, die closeSession() gerade im Hintergrund schließt: Sie liefern bis zuletzt Bilder an view und analyzer.
    qDeleteAll(findChildren<Session*>(Qt::FindDirectChildrenOnly));
    // Beim Aufräumen verstecken sich die Teilfenster und melden das noch.
    histogram->disconnect(this);
    view->disconnect(this);
    delete analyzer;
}

void MainWindow::search() {
    auto* dialog = new DiscoveryDialog(DiscoveryDialog::savedDiscovery(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &DiscoveryDialog::chosen, this, &MainWindow::openCamera);
    dialog->open();
}

void MainWindow::openLast() {
    const FoundCamera last = remembered();
    if (last.routes.empty()) search();
    else openCamera(last);
}

void MainWindow::openMatching(const QString& selector) {
    Discovery* discovery = DiscoveryDialog::savedDiscovery();
    discovery->setParent(this);
    showBanner(tr("Searching for camera \"%1\" …").arg(selector));
    connect(discovery, &Discovery::finished, this, [this, discovery, selector] {
        discovery->deleteLater();
        showBanner({});
        for (FoundCamera& c : discovery->cameras())
            for (size_t i = 0; i < c.routes.size(); ++i)
                if (gtw::matches(c.routes[i].info, selector.toStdString())) {
                    c.selected = i;
                    return openCamera(c);
                }
        showBanner(tr("No camera matches \"%1\".").arg(selector));
    });
    discovery->scan();
}

void MainWindow::openCamera(const FoundCamera& found) {
    const FoundCamera next = found;  // found kann ein Verweis auf camera sein
    remember(next);
    lastAction->setEnabled(true);
    const gtw::CameraInfo info = next.routes[next.selected].info;
    const QString producer = QString::fromStdString(info.producer);
    if (!loadedProducer.isEmpty() && loadedProducer.compare(producer, Qt::CaseInsensitive) != 0) {
        // Zwei Producer im selben Prozess können sich stören, und entladen lässt sich keiner.
        showBanner(tr("Different producer, the viewer is restarting …"));
        closeSession([this] {
            quitting = true;
            saveLayout();
            QProcess::startDetached(QCoreApplication::applicationFilePath(), {"--open-last"});
            QCoreApplication::quit();
        });
        return;
    }
    loadedProducer = producer;
    openSource([info] { return std::make_unique<CameraSource>(info); }, cameraTitle(next));
    camera = next;
}

void MainWindow::openSequence(const QString& path) {
    auto control = std::make_shared<PlaybackControl>();
    openSource([path, control] { return std::make_unique<PlaybackSource>(std::filesystem::path(path.toStdU16String()), control); }, QFileInfo(path).fileName(), path);
    playback->setControl(control);
}

void MainWindow::openSource(Session::Factory factory, const QString& title, const QString& file) {
    camera = {};
    sequence = file;
    playback->setControl(nullptr);
    showBanner(tr("Opening %1 …").arg(title));
    setWindowTitle(title + QStringLiteral(" - gtw_viewer"));
    closeSession([this, factory = std::move(factory)] {
        lost = incomplete = 0;
        playing = !sequence.isEmpty();
        unknownFormat = 0;
        session = std::make_unique<Session>(factory, [this](FramePtr f) { receive(std::move(f)); });
        Session* s = session.get();
        connect(s, &Session::opened, this, [this] { showBanner({}); });
        connect(s, &Session::openFailed, this, [this](const QString& text) {
            setRunning(false);
            runAction->setEnabled(false);
            playback->setControl(nullptr);
            showProblem(sequence.isEmpty() ? tr("The camera cannot be opened.") : tr("The sequence cannot be opened."), text);
        });
        connect(s, &Session::runningChanged, this, &MainWindow::setRunning);
        connect(s, &Session::failed, this, [this](const QString& text) { showProblem(tr("Acquisition reports an error."), text); });
        connect(s, &Session::connectionLost, this, [this](const QString& text) {
            reconnecting = true;
            record->stop();
            showBanner(tr("Connection lost, reconnecting …  (%1)").arg(text));
        });
        connect(s, &Session::reconnected, this, [this] {
            if (reconnecting && banner->text().startsWith(tr("Connection lost"))) showBanner({});
            reconnecting = false;
        });
        auto* control = new CameraControl(*s, s);
        connect(s, &Session::opened, this, [this, control] {
            if (!camera.routes.empty()) setControl(control);
            const QString name = camera.routes.empty() ? sequence.isEmpty() ? QStringLiteral("test") : QFileInfo(sequence).completeBaseName()
                                                       : QString::fromStdString(camera.routes[camera.selected].info.model + "_" + camera.routes[camera.selected].info.serial);
            record->setSource(session.get(), name, sequence);
        });
        connect(control, &CameraControl::restored, this, [this](int count, const QStringList& problems) {
            QString text = tr("The camera had different values, %1 setting(s) restored.").arg(count);
            if (!problems.isEmpty()) text += tr(" Failed: %1").arg(problems.join(", "));
            showBanner(text);
            QTimer::singleShot(problems.isEmpty() ? 6000 : 20000, banner, [this, text] {
                if (banner->text() == text) showBanner({});
            });
        });
        connect(s, &Session::reconnected, control, &CameraControl::refresh);
        s->open();
    });
}

// Schließen kann Sekunden dauern, deshalb ohne zu warten. then läuft, wenn die Kamera frei ist.
void MainWindow::closeSession(std::function<void()> then) {
    runAction->setEnabled(false);
    setControl(nullptr);
    record->setSource(nullptr, {}, {});
    if (!session) return then();
    Session* old = session.release();
    old->disconnect(this);
    old->setParent(this);  // falls das Programm vorher endet
    connect(old, &Session::closed, this, [this, old, then = std::move(then)] {
        old->disconnect(this);
        old->deleteLater();
        view->setFrame(nullptr);
        analyzer->setFrame(nullptr);
        histogram->setHistogram({});
        rowView->setProfile({}, 0);
        columnView->setProfile({}, 0);
        profileCross = {-1, -1};
        running = reconnecting = false;
        then();
    });
    old->close();
}

// Läuft im Thread der Quelle.
void MainWindow::receive(FramePtr frame) {
    if (!frame->repeated) {
        ++received;
        receivedBytes += frame->size;
        if (!playing) lost += frame->lost;  // alte Lücken einer Aufzeichnung sind keine neuen Verluste
        if (frame->incomplete) ++incomplete;
        unknownFormat = frame->format ? 0 : frame->code;
    }
    record->offer(frame);
    analyzer->setFrame(frame);
    view->setFrame(std::move(frame));
}

void MainWindow::setControl(CameraControl* control) {
    quick->setControl(control);
    features->setControl(control);
}

void MainWindow::setRunning(bool on) {
    running = on;
    runAction->setText(on ? tr("Stop") : tr("Start"));
    runAction->setEnabled(sequence.isEmpty());  // eine Sequenz steuert die Leiste unter dem Bild
    quick->setRunning(on);
    if (!on) record->stop();
}

void MainWindow::showNote(const QString& text, bool failed) {
    if (failed) return showBanner(text);
    showBanner({});
    statusBar()->showMessage(text, 5000);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.size() == 1 && urls.first().toLocalFile().endsWith(".gtwseq", Qt::CaseInsensitive)) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) { openSequence(event->mimeData()->urls().first().toLocalFile()); }

void MainWindow::showBanner(const QString& text) {
    banner->setText(text);
    banner->setVisible(!text.isEmpty());
}

void MainWindow::showProblem(const QString& title, const QString& text) {
    showBanner({});
    auto* box = new QMessageBox(QMessageBox::Warning, tr("gtw_viewer"), title, QMessageBox::NoButton, this);
    box->addButton(tr("Close"), QMessageBox::RejectRole);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setInformativeText(text);
    if (camera.routes.size() > 1) {
        FoundCamera other = camera;
        other.selected = (camera.selected + 1) % camera.routes.size();
        QPushButton* button = box->addButton(tr("Try %1").arg(other.routes[other.selected].producerName()), QMessageBox::AcceptRole);
        connect(button, &QPushButton::clicked, this, [this, other] { openCamera(other); });
    }
    box->open();
}

void MainWindow::buildProfiles(QGridLayout* grid) {
    rowView = new ProfileView(*view, Qt::Horizontal);
    columnView = new ProfileView(*view, Qt::Vertical);
    profileCorner = new QWidget;
    profileAverage = new QSpinBox;
    profileAverage->setRange(1, 1001);
    profileAverage->setSingleStep(2);
    profileAverage->setPrefix(tr("Average "));
    profileAverage->setToolTip(tr("Average over this many rows or columns"));
    profileAverage->setAccessibleName(tr("Profile average"));
    auto* range = new QCheckBox(tr("Auto range"));
    auto* corner = new QVBoxLayout(profileCorner);
    corner->setContentsMargins(6, 6, 6, 6);
    corner->addWidget(profileAverage);
    corner->addWidget(range);
    auto* hint = new QLabel(tr("Click into the image to set the crosshair"));
    hint->setWordWrap(true);
    hint->setStyleSheet("color: palette(placeholder-text);");
    corner->addWidget(hint);
    corner->addStretch(1);
    grid->addWidget(columnView, 0, 1);
    grid->addWidget(rowView, 1, 0);
    grid->addWidget(profileCorner, 1, 1);
    profileAction = new QAction(tr("Profiles"), this);
    profileAction->setCheckable(true);
    const auto show = [this](bool on) {
        for (QWidget* w : {static_cast<QWidget*>(rowView), static_cast<QWidget*>(columnView), profileCorner}) w->setVisible(on);
        if (!on) view->setCross(false, {}, 1);
        updateRequest();
    };
    connect(profileAction, &QAction::toggled, this, show);
    connect(profileAverage, &QSpinBox::valueChanged, this, &MainWindow::updateRequest);
    connect(range, &QCheckBox::toggled, rowView, &ProfileView::setAutoRange);
    connect(range, &QCheckBox::toggled, columnView, &ProfileView::setAutoRange);
    connect(view, &ImageView::clicked, this, [this](QPoint p) {
        if (!profileAction->isChecked()) return;
        profileCross = p;
        updateRequest();
    });
    show(false);
}

void MainWindow::updateRequest() {
    AnalysisRequest r;
    r.histogram = histogram->isVisible();
    r.whole = !histogram->visibleOnly();
    const QRect area = view->visibleArea();
    r.area = {area.left(), area.top(), area.right() + 1, area.bottom() + 1};
    r.profiles = profileAction->isChecked();
    r.cross = profileCross;
    r.average = profileAverage->value();
    analyzer->setRequest(r);
}

void MainWindow::saveLayout() const {
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/state", saveState(layoutVersion));
    settings.setValue("window/profiles", profileAction->isChecked());
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (isVisible()) saveLayout();
    if (!session) return event->accept();
    event->ignore();
    hide();
    if (quitting) return;
    quitting = true;
    closeSession([] { QCoreApplication::quit(); });  // ein verstecktes Fenster zu schließen, beendet das Programm nicht
}

void MainWindow::updateStatus() {
    const double seconds = static_cast<double>(sinceStatus.restart()) / 1000;
    const uint64_t frames = received;
    const uint64_t bytes = receivedBytes;
    const uint64_t shown = view->shownFrames();
    if (seconds > 0) {
        QString text = tr("Camera %1 fps   Display %2 fps   %3 MB/s   lost %4   incomplete %5")
                           .arg(static_cast<double>(frames - lastReceived) / seconds, 0, 'f', 1)
                           .arg(static_cast<double>(shown - lastShown) / seconds, 0, 'f', 1)
                           .arg(static_cast<double>(bytes - lastBytes) / seconds / 1e6, 0, 'f', 0)
                           .arg(lost.load())
                           .arg(incomplete.load());
        if (unknownFormat) text += tr("   Pixel format 0x%1 cannot be displayed").arg(unknownFormat.load(), 8, 16, QLatin1Char('0'));
        else if (running && !reconnecting && frames == lastReceived) text += tr("   waiting for images");
        rates->setText(text);
        record->setRates(static_cast<double>(frames - lastReceived) / seconds, static_cast<double>(bytes - lastBytes) / seconds);
        quick->setMeasuredRate(static_cast<double>(frames - lastReceived) / seconds);
    }
    lastReceived = frames;
    lastBytes = bytes;
    lastShown = shown;
    updatePixel();
}

void MainWindow::updatePixel() {
    const FramePtr frame = view->frame();
    if (!frame || cursor.x() < 0 || cursor.x() >= frame->width || cursor.y() >= frame->height) return pixel->clear();
    uint16_t v[3] = {};
    unpackRow(*frame, cursor.y(), cursor.x(), 1, v);
    const QString value = frame->format->channels == 1 ? QString::number(v[0]) : QStringLiteral("%1 / %2 / %3").arg(v[0]).arg(v[1]).arg(v[2]);
    pixel->setText(QStringLiteral("(%1, %2) = %3").arg(cursor.x()).arg(cursor.y()).arg(value));
}
