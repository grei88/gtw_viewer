/**
 * @file recordpanel.cpp
 * @brief Umsetzung von Speichern und Wiedergabe.
 */
#include "recordpanel.h"

#include "camerasource.h"
#include "convert.h"
#include "imageview.h"
#include "numberbox.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStyle>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <random>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

enum Format { sequenceFormat, tiffFormat, tiffColorFormat, videoFormat };
enum ImageFormat { tiffImage, tiffColorImage, pngImage, rawImage, viewImage };
enum Limit { manualLimit, frameLimit, secondLimit };

constexpr double gigabyte = 1e9;
constexpr uint64_t reservedMemory = uint64_t{2} << 30;  // bleibt für Windows und andere Programme
constexpr int spareBuffers = 6;                         // Anzeige, Auswertung und Empfang brauchen auch welche

uint64_t freeMemory() {
#ifdef _WIN32
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    return GlobalMemoryStatusEx(&m) ? m.ullAvailPhys : 0;
#else
    return static_cast<uint64_t>(sysconf(_SC_AVPHYS_PAGES)) * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
#endif
}

QString sizeText(double bytes) {
    if (bytes >= 1e12) return QStringLiteral("%1 TB").arg(bytes / 1e12, 0, 'f', 2);
    return bytes >= 1e9 ? QStringLiteral("%1 GB").arg(bytes / 1e9, 0, 'f', 1) : QStringLiteral("%1 MB").arg(bytes / 1e6, 0, 'f', 1);
}

QString timeText(double seconds) {
    if (seconds >= 5400) return QStringLiteral("%1 h").arg(seconds / 3600, 0, 'f', 1);
    return seconds >= 90 ? QStringLiteral("%1 min").arg(seconds / 60, 0, 'f', 1) : QStringLiteral("%1 s").arg(seconds, 0, 'f', 1);
}

QJsonObject baseDescription() {
    return {{"application", "gtw_viewer"}, {"version", QCoreApplication::applicationVersion()}, {"date", QDateTime::currentDateTime().toString(Qt::ISODate)}};
}

// Läuft im Thread der Sitzung.
QJsonObject describeCamera(FrameSource* source) {
    QJsonObject json = baseDescription();
    auto* camera = dynamic_cast<CameraSource*>(source);
    if (!camera) return json;
    const gtw::CameraInfo& info = camera->camera().info();
    json["camera"] = QJsonObject{{"vendor", QString::fromStdString(info.vendor)}, {"model", QString::fromStdString(info.model)}, {"serial", QString::fromStdString(info.serial)},
                                 {"firmware", QString::fromStdString(info.version)}, {"producer", QString::fromStdString(info.producer)}};
    QJsonObject settings;
    try {
        for (const gtw::FeatureInfo& f : camera->camera().features())
            if (f.readable() && f.type != GTW_TYPE_COMMAND && f.type != GTW_TYPE_REGISTER && f.type != GTW_TYPE_UNKNOWN) {
                const FeatureSnapshot s = readFeature(camera->camera(), f.name);
                settings[QString::fromStdString(f.name)] = QString::fromStdString(s.value);
            }
    } catch (const std::exception&) {  // die Einstellungen sind eine Beigabe, ohne sie geht es auch
    }
    json["settings"] = settings;
    return json;
}

QString toText(const QJsonObject& json) { return QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact)); }

std::filesystem::path toPath(const QString& s) { return std::filesystem::path(s.toStdU16String()); }

// PNG kennt keine 12 Bit. Damit das Bild in anderen Programmen nicht fast schwarz ist, auf den vollen Bereich schieben.
QImage toImage(const Raster& r) {
    const bool deep = r.bits > 8;
    const int shift = (deep ? 16 : 8) - r.bits;
    QImage image(r.width, r.height, r.channels == 1 ? deep ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8 : deep ? QImage::Format_RGBX64 : QImage::Format_RGB888);
    if (image.isNull()) throw FileError("Not enough memory for the image");
    const size_t line = static_cast<size_t>(r.width) * r.channels;
    for (int y = 0; y < r.height; ++y) {
        const uint16_t* in = r.values.data() + line * y;
        if (!deep) {
            uint8_t* out = image.scanLine(y);
            for (size_t i = 0; i < line; ++i) out[i] = static_cast<uint8_t>(in[i] << shift);
        } else {
            auto* out = reinterpret_cast<uint16_t*>(image.scanLine(y));
            for (size_t i = 0, k = 0; i < line; ++i) {
                out[k++] = static_cast<uint16_t>(in[i] << shift);
                if (r.channels == 3 && i % 3 == 2) out[k++] = 0xFFFF;
            }
        }
    }
    return image;
}

void writeImage(const FramePtr& frame, int kind, const QString& path, QJsonObject json) {
    ThreadPool pool;
    json["frameId"] = static_cast<qint64>(frame->id);
    json["timestamp"] = static_cast<qint64>(frame->timestamp);
    json["pixelFormat"] = QString::fromUtf8(frame->format->name.data(), static_cast<qsizetype>(frame->format->name.size()));
    if (kind == rawImage) {
        json["width"] = frame->width;
        json["height"] = frame->height;
        json["stride"] = static_cast<qint64>(frame->stride);
        QFile raw(path);
        QFile info(path + ".json");
        const auto size = static_cast<qint64>(frame->size);
        const QByteArray text = QJsonDocument(json).toJson();
        if (!raw.open(QIODevice::WriteOnly) || raw.write(reinterpret_cast<const char*>(frame->data), size) != size || !raw.flush()) throw FileError(raw.errorString().toStdString());
        if (!info.open(QIODevice::WriteOnly) || info.write(text) != text.size()) throw FileError(info.errorString().toStdString());
        return;
    }
    const Raster r = kind == tiffColorImage || kind == pngImage ? colorFrame(*frame, pool) : unpackFrame(*frame, pool);
    if (kind == pngImage) {
        if (!toImage(r).save(path, "PNG")) throw FileError(path.toStdString() + ": cannot be written");
    } else {
        writeTiff(toPath(path), r.values.data(), r.width, r.height, r.channels, r.bits, toText(json).toStdString());
    }
}

}

PlaybackBar::PlaybackBar(QWidget* parent)
    : QWidget(parent), play(new QPushButton), slider(new QSlider(Qt::Horizontal)), label(new QLabel), rate(new NumberBox), loop(new QCheckBox(tr("Loop"))) {
    auto* back = new QPushButton(style()->standardIcon(QStyle::SP_MediaSkipBackward), {});
    auto* forward = new QPushButton(style()->standardIcon(QStyle::SP_MediaSkipForward), {});
    back->setAccessibleName(tr("Previous image"));
    forward->setAccessibleName(tr("Next image"));
    back->setToolTip(tr("Previous image (,)"));
    forward->setToolTip(tr("Next image (.)"));
    back->setShortcut(Qt::Key_Comma);
    forward->setShortcut(Qt::Key_Period);
    back->setAutoRepeat(true);
    forward->setAutoRepeat(true);
    play->setShortcut(Qt::Key_Space);
    play->setToolTip(tr("Play or pause (space)"));
    slider->setAccessibleName(tr("Position"));
    label->setMinimumWidth(90);
    label->setAlignment(Qt::AlignCenter);
    rate->setRange(0.1, 1000);
    rate->setSuffix(tr(" fps"));
    rate->setAccessibleName(tr("Playback rate"));
    rate->setKeyboardTracking(false);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->addWidget(back);
    layout->addWidget(play);
    layout->addWidget(forward);
    layout->addWidget(slider, 1);
    layout->addWidget(label);
    layout->addWidget(rate);
    layout->addWidget(loop);

    connect(back, &QPushButton::clicked, this, [this] { control->step(-1); });
    connect(forward, &QPushButton::clicked, this, [this] { control->step(1); });
    connect(play, &QPushButton::clicked, this, [this] {
        control->setPlaying(!control->state().playing);
        refresh();
    });
    connect(slider, &QSlider::valueChanged, this, [this](int i) { control->seek(i); });
    connect(rate, &QDoubleSpinBox::valueChanged, this, [this](double r) { control->setRate(r); });
    connect(loop, &QCheckBox::toggled, this, [this](bool on) { control->setLoop(on); });
    connect(&timer, &QTimer::timeout, this, &PlaybackBar::refresh);
    hide();
}

void PlaybackBar::setControl(std::shared_ptr<PlaybackControl> next) {
    if (!next) {
        timer.stop();
        hide();
        return;  // control behalten, ein letzter Tastendruck darf nicht ins Leere greifen
    }
    control = std::move(next);
    refresh();
    timer.start(50);
    show();
}

void PlaybackBar::refresh() {
    const PlaybackControl::State s = control->state();
    const QSignalBlocker sliderBlocker(slider);
    const QSignalBlocker rateBlocker(rate);
    const QSignalBlocker loopBlocker(loop);
    slider->setRange(0, static_cast<int>(s.count ? s.count - 1 : 0));
    if (!slider->isSliderDown()) slider->setValue(static_cast<int>(s.position));
    if (!rate->hasFocus()) rate->setValue(s.fps);
    loop->setChecked(s.loop);
    label->setText(QStringLiteral("%1 / %2").arg(s.count ? s.position + 1 : 0).arg(s.count));
    play->setIcon(style()->standardIcon(s.playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    play->setAccessibleName(s.playing ? tr("Pause") : tr("Play"));
}

RecordPanel::RecordPanel(ImageView& v, QWidget* parent) : QWidget(parent), view(v), folder(new QLineEdit), space(new QLabel) {
    const QSettings saved;
    folder->setText(saved.value("record/folder", QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + "/gtw_viewer")).toString());
    folder->setAccessibleName(tr("Target folder"));
    auto* browse = new QPushButton(tr("Browse …"));
    auto* top = new QHBoxLayout;
    top->addWidget(folder, 1);
    top->addWidget(browse);
    space->setStyleSheet("color: palette(placeholder-text);");
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Folder")));
    layout->addLayout(top);
    layout->addWidget(space);
    layout->addWidget(buildImage());
    layout->addWidget(buildRecording());
    layout->addStretch(1);

    connect(browse, &QPushButton::clicked, this, [this] {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr("Target folder"), folder->text());
        if (!chosen.isEmpty()) folder->setText(QDir::toNativeSeparators(chosen));
    });
    connect(folder, &QLineEdit::textChanged, this, [](const QString& text) { QSettings().setValue("record/folder", text); });
    connect(&timer, &QTimer::timeout, this, &RecordPanel::refresh);
    timer.start(200);
    showFormat();
    setSource(nullptr, {}, {});
}

RecordPanel::~RecordPanel() {
    exporter.request_stop();
    std::shared_ptr<Recorder> last;
    {
        const std::lock_guard lock(mutex);
        last = std::move(recorder);
    }
    if (last) last->finish();
    if (exporter.joinable()) exporter.join();
    if (diskTest.joinable()) diskTest.join();
    QThreadPool::globalInstance()->waitForDone();  // Einzelbilder, die noch geschrieben werden
}

QWidget* RecordPanel::buildImage() {
    auto* box = new QGroupBox(tr("Image"));
    imageFormat = new QComboBox;
    imageFormat->addItems({tr("TIFF, raw values"), tr("TIFF, color"), tr("PNG"), tr("Raw data and JSON"), tr("View as displayed (PNG)")});
    imageFormat->setAccessibleName(tr("Image format"));
    imageFormat->setToolTip(tr("TIFF keeps the pixel values unchanged, 12 bit are 0 to 4095. PNG scales them to the full range."));
    imageFormat->setCurrentIndex(QSettings().value("record/image", 0).toInt());
    saveButton = new QPushButton(tr("Save image"));
    saveButton->setShortcut(QKeySequence::Save);
    saveButton->setToolTip(tr("Save the displayed image (Ctrl+S)"));
    auto* layout = new QHBoxLayout(box);
    layout->addWidget(imageFormat, 1);
    layout->addWidget(saveButton);
    connect(imageFormat, &QComboBox::currentIndexChanged, this, [](int i) { QSettings().setValue("record/image", i); });
    connect(saveButton, &QPushButton::clicked, this, &RecordPanel::saveImage);
    return box;
}

QWidget* RecordPanel::buildRecording() {
    auto* box = new QGroupBox(tr("Recording"));
    const QSettings saved;
    format = new QComboBox;
    format->addItems({tr("Sequence, raw (.gtwseq)"), tr("TIFF files, raw values"), tr("TIFF files, color"), tr("Video (MP4)")});
    format->setCurrentIndex(saved.value("record/format", 0).toInt());
    format->setAccessibleName(tr("Recording format"));
    format->setToolTip(tr("The sequence is the fastest and stores the images unchanged. For high data rates record a sequence and export it afterwards."));
    limit = new QComboBox;
    limit->addItems({tr("until stopped"), tr("images"), tr("seconds")});
    limit->setAccessibleName(tr("Limit"));
    limitValue = new QSpinBox;
    limitValue->setRange(1, 100000000);
    limitValue->setValue(100);
    limitValue->setAccessibleName(tr("Limit value"));
    auto* limitRow = new QHBoxLayout;
    limitRow->addWidget(limitValue, 1);
    limitRow->addWidget(limit, 1);
    every = new QSpinBox;
    every->setRange(1, 1000000);
    every->setAccessibleName(tr("Every nth image"));
    memory = new NumberBox;
    memory->setRange(0.5, 1024);
    memory->setDecimals(1);
    memory->setSuffix(tr(" GB"));
    memory->setValue(saved.value("record/memory", 2.0).toDouble());
    memory->setAccessibleName(tr("Buffer memory"));
    memory->setToolTip(tr("Images wait here while the drive is slower than the camera, at most %1 images. Acquisition restarts briefly to set up the buffers.").arg(maxBuffers));
    videoRate = new NumberBox;
    videoRate->setRange(1, 240);
    videoRate->setDecimals(1);
    videoRate->setValue(saved.value("record/videoRate", 25.0).toDouble());
    videoRate->setSuffix(tr(" fps"));
    videoRate->setAccessibleName(tr("Video frame rate"));
    videoRate->setToolTip(tr("Playback speed of the video, independent of the camera"));
    videoWidth = new QComboBox;
    for (const int w : {1280, 1920, 2560, 3840}) videoWidth->addItem(tr("%1 pixels").arg(w), w);
    videoWidth->setCurrentIndex(1);
    videoWidth->setAccessibleName(tr("Maximum width"));
    videoQuality = new QComboBox;
    videoQuality->addItems({tr("low"), tr("normal"), tr("high"), tr("very high")});
    videoQuality->setCurrentIndex(2);
    videoQuality->setAccessibleName(tr("Quality"));
    videoVisible = new QCheckBox(tr("Visible area only"));
    recordButton = new QPushButton;
    recordButton->setMinimumHeight(38);
    recordButton->setShortcut(Qt::Key_F9);
    diskButton = new QPushButton(tr("Test drive"));
    diskButton->setToolTip(tr("Writes up to 4 GB to the target folder for two seconds and deletes them again"));
    queue = new QProgressBar;
    queue->setFormat(tr("Buffer %p %"));
    status = new QLabel;
    status->setWordWrap(true);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);

    form = new QFormLayout(box);
    form->addRow(tr("Format"), format);
    form->addRow(tr("Length"), limitRow);
    form->addRow(tr("Every nth"), every);
    form->addRow(tr("Buffer"), memory);
    form->addRow(tr("Frame rate"), videoRate);
    form->addRow(tr("Width"), videoWidth);
    form->addRow(tr("Quality"), videoQuality);
    form->addRow(videoVisible);
    form->addRow(recordButton);
    form->addRow(queue);
    form->addRow(status);
    form->addRow(diskButton);

    connect(format, &QComboBox::currentIndexChanged, this, [this](int i) {
        QSettings().setValue("record/format", i);
        showFormat();
    });
    connect(limit, &QComboBox::currentIndexChanged, this, &RecordPanel::showFormat);
    connect(memory, &QDoubleSpinBox::valueChanged, this, [](double v) { QSettings().setValue("record/memory", v); });
    connect(videoRate, &QDoubleSpinBox::valueChanged, this, [](double v) { QSettings().setValue("record/videoRate", v); });
    connect(recordButton, &QPushButton::clicked, this, &RecordPanel::toggle);
    connect(diskButton, &QPushButton::clicked, this, &RecordPanel::testDisk);
    return box;
}

void RecordPanel::showFormat() {
    const bool video = format->currentIndex() == videoFormat;
    form->setRowVisible(videoRate, video);
    form->setRowVisible(videoWidth, video);
    form->setRowVisible(videoQuality, video);
    form->setRowVisible(videoVisible, video);
    form->setRowVisible(memory, sequence.isEmpty());
    form->setRowVisible(diskButton, sequence.isEmpty());
    limitValue->setEnabled(limit->currentIndex() != manualLimit);
}

void RecordPanel::setSource(Session* s, const QString& n, const QString& seq) {
    stop();
    session = s;
    sequence = seq;
    name = QString(n).replace(QRegularExpression("[^A-Za-z0-9._-]+"), "_");
    if (name.isEmpty()) name = "image";
    enlarged = false;
    fps = rate = 0;
    showFormat();
    refresh();
}

void RecordPanel::setRates(double f, double bytesPerSecond) {
    fps = f;
    rate = bytesPerSecond;
}

QString RecordPanel::newPath(const QString& ending) const {
    const QString base = QDir(folder->text()).absoluteFilePath(name + QDateTime::currentDateTime().toString("_yyyyMMdd_HHmmss"));
    // Zwei Bilder in derselben Sekunde dürfen sich nicht überschreiben.
    QString path = base + ending;
    for (int i = 2; QFileInfo::exists(path); ++i) path = QStringLiteral("%1_%2%3").arg(base).arg(i).arg(ending);
    return path;
}

void RecordPanel::report(const QString& text, bool failed) {
    status->setText(text);
    status->setStyleSheet(failed ? "background: #6e2b26; color: white; padding: 6px; border-radius: 3px;" : "");
}

void RecordPanel::saveImage() {
    FramePtr frame = view.frame();
    if (!frame) return;
    if (!QDir().mkpath(folder->text())) return emit message(tr("The folder cannot be created: %1").arg(folder->text()), true);
    const int kind = imageFormat->currentIndex();
    const QString endings[] = {".tif", ".tif", ".png", ".raw", ".png"};
    const QString path = newPath(endings[kind]);
    if (kind == viewImage) {
        const bool ok = view.grabFramebuffer().save(path);
        return emit message(ok ? tr("Saved: %1").arg(QDir::toNativeSeparators(path)) : tr("%1: cannot be written").arg(path), !ok);
    }
    // Platzhalter, damit ein zweites Bild in derselben Sekunde einen anderen Namen bekommt.
    if (QFile reserve(path); !reserve.open(QIODevice::WriteOnly)) return emit message(QStringLiteral("%1: %2").arg(path, reserve.errorString()), true);
    const QJsonObject json = baseDescription();
    QThreadPool::globalInstance()->start([this, frame = std::move(frame), kind, path, json]() mutable {
        QString error;
        try {
            const FramePtr copy = copyFrame(*frame);
            frame.reset();  // das Schreiben kann dauern, der Buffer soll solange nicht fehlen
            writeImage(copy, kind, path, json);
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        }
        emit message(error.isEmpty() ? tr("Saved: %1").arg(QDir::toNativeSeparators(path)) : error, !error.isEmpty());
    });
}

RecordPanel::Settings RecordPanel::settings() const {
    Settings s;
    s.format = format->currentIndex();
    const QString endings[] = {".gtwseq", ".tif", ".tif", ".mp4"};
    // Viele Einzelbilder bekommen einen eigenen Ordner.
    const bool series = s.format == tiffFormat || s.format == tiffColorFormat;
    s.path = series ? newPath({}) + "/" + name + ".tif" : newPath(endings[s.format]);
    if (limit->currentIndex() == frameLimit) s.limits.frames = static_cast<uint64_t>(limitValue->value());
    if (limit->currentIndex() == secondLimit) s.limits.seconds = limitValue->value();
    s.limits.every = every->value();
    s.video.fps = videoRate->value();
    s.video.maxWidth = videoWidth->currentData().toInt();
    s.video.quality = videoQuality->currentIndex() + 1;
    s.video.tone = view.currentTone();
    s.video.whole = !videoVisible->isChecked();
    const QRect area = view.visibleArea();
    s.video.area = {area.left(), area.top(), area.right() + 1, area.bottom() + 1};
    return s;
}

WriterFactory RecordPanel::writer(const Settings& s, const QString& description) const {
    switch (s.format) {
    case tiffFormat:
    case tiffColorFormat: return tiffWriter(s.path, description, s.format == tiffColorFormat);
    case videoFormat: return videoWriter(s.path, s.video);
    default: return sequenceWriter(s.path, description);
    }
}

void RecordPanel::toggle() {
    if (recorder) return stop();
    if (preparing || !session) return;
    const Settings s = settings();
    if (!QDir().mkpath(QFileInfo(s.path).path())) return report(tr("The folder cannot be created: %1").arg(QFileInfo(s.path).path()), true);
    if (!sequence.isEmpty()) {
        // Export: Bild für Bild aus der Datei, so schnell es geht und ohne Auslassen
        begin(s, {}, 0);
        exporter = std::jthread([r = recorder, path = sequence](std::stop_token token) {
            try {
                SequenceReader reader(toPath(path));
                for (size_t i = 0; i < reader.size() && !token.stop_requested() && r->progress().accepting; ++i) r->offer(reader.read(i), true);
            } catch (const std::exception&) {  // eine beschädigte Datei endet eben früher
            }
            r->finish();
        });
        return;
    }
    preparing = true;
    report(tr("Preparing buffers …"), false);
    const uint64_t available = freeMemory();
    const uint64_t most = available > reservedMemory * 5 / 4 ? available - reservedMemory : reservedMemory / 4;
    const auto wanted = std::min(static_cast<uint64_t>(memory->value() * gigabyte), most);
    enlarged = true;
    session->run([this, s, wanted, owner = session](FrameSource* source) {
        int buffers = 0;
        QString description;
        if (source) {
            description = toText(describeCamera(source));
            source->setBufferMemory(wanted);
            owner->whilePaused([] {});  // erst ein neuer Start legt die Buffer an
            buffers = source->buffers();
        }
        QMetaObject::invokeMethod(this, [this, s, description, buffers, owner] {
            if (session != owner || !preparing) return;  // inzwischen eine andere Quelle
            preparing = false;
            if (!buffers) return report(tr("The camera is not connected"), true);
            begin(s, description, buffers);
        }, Qt::QueuedConnection);
    });
}

void RecordPanel::begin(const Settings& s, const QString& description, int buffers) {
    RecordLimits limits = s.limits;
    limits.queue = static_cast<size_t>(std::max(2, buffers - spareBuffers));
    auto next = std::make_shared<Recorder>(writer(s, description), limits);
    connect(next.get(), &Recorder::finished, this, &RecordPanel::done);
    target = s.path;
    {
        const std::lock_guard lock(mutex);
        recorder = std::move(next);
    }
    queue->setRange(0, static_cast<int>(limits.queue));
    report({}, false);
    refresh();
    if (session && sequence.isEmpty()) session->start();
}

void RecordPanel::stop() {
    preparing = false;
    if (recorder) recorder->finish();
}

void RecordPanel::done(const QString& error) {
    const RecordProgress p = recorder ? recorder->progress() : RecordProgress{};
    std::shared_ptr<Recorder> old;  // sein Thread ist fertig, aber nicht unter der Sperre freigeben
    {
        const std::lock_guard lock(mutex);
        old = std::move(recorder);
    }
    if (exporter.joinable()) {
        exporter.request_stop();
        exporter.join();
    }
    old.reset();
    QString text;
    if (p.written) {
        const QFileInfo info(target);
        const bool series = target.endsWith(".tif");
        text = tr("%1 images saved: %2").arg(p.written).arg(QDir::toNativeSeparators(series ? info.path() : target));
        if (p.lost && sequence.isEmpty()) text += tr("\n%1 images lost by the camera connection").arg(p.lost);
        if (p.dropped) text += tr("\n%1 images skipped, the drive was too slow").arg(p.dropped);
    } else if (error.isEmpty()) {
        text = tr("No images recorded");
    }
    if (!error.isEmpty()) text = error + (text.isEmpty() ? QString() : "\n" + text);
    report(text, !error.isEmpty() || p.dropped || (p.lost && sequence.isEmpty()));  // Lücken einer Sequenz sind schon bekannt
    // Den vielen Speicher wieder freigeben.
    if (std::exchange(enlarged, false) && session)
        session->run([owner = session](FrameSource* source) {
            if (!source) return;
            source->setBufferMemory(0);
            owner->whilePaused([] {});
        });
    refresh();
}

void RecordPanel::offer(const FramePtr& frame) {
    std::shared_ptr<Recorder> r;
    {
        const std::lock_guard lock(mutex);
        r = recorder;
    }
    if (r && sequence.isEmpty()) r->offer(frame);
}

void RecordPanel::refresh() {
    const bool busy = recorder != nullptr;
    recordButton->setText(busy ? recorder->progress().accepting ? tr("Stop recording") : tr("Writing …") : !sequence.isEmpty() ? tr("Export sequence") : tr("Record"));
    recordButton->setToolTip(tr("Start or stop (F9)"));
    recordButton->setEnabled(session && !preparing && (!busy || recorder->progress().accepting));
    recordButton->setStyleSheet(busy ? "background: #7a2a24; color: white;" : "");
    saveButton->setEnabled(view.frame() != nullptr);
    for (QWidget* w : {static_cast<QWidget*>(format), static_cast<QWidget*>(limit), static_cast<QWidget*>(every), static_cast<QWidget*>(memory), static_cast<QWidget*>(diskButton), static_cast<QWidget*>(videoRate),
                       static_cast<QWidget*>(videoWidth), static_cast<QWidget*>(videoQuality), static_cast<QWidget*>(videoVisible)})
        w->setEnabled(!busy && !preparing);
    limitValue->setEnabled(!busy && !preparing && limit->currentIndex() != manualLimit);
    form->setRowVisible(queue, busy);
    if (busy) {
        const RecordProgress p = recorder->progress();
        queue->setValue(static_cast<int>(p.queued));
        QString text = tr("%1 images, %2, %3").arg(p.written).arg(timeText(p.seconds), sizeText(static_cast<double>(p.bytes)));
        if (p.dropped) text += tr("\n%1 skipped, the drive is too slow").arg(p.dropped);
        if (p.lost) text += tr("\n%1 lost").arg(p.lost);
        report(text, p.dropped || p.lost);
    }

    // Der Ordner entsteht erst beim Speichern, solange zählt der nächste vorhandene darüber.
    QFileInfo place(QDir::cleanPath(folder->text()));
    while (!place.exists() && place.path() != place.filePath()) place = QFileInfo(place.path());
    const QStorageInfo drive(place.filePath());
    if (!drive.isValid()) return space->setText(tr("Folder not available"));
    QString text = tr("%1 free").arg(sizeText(static_cast<double>(drive.bytesAvailable())));
    if (rate > 0 && format->currentIndex() == sequenceFormat && sequence.isEmpty())
        text += tr(", enough for %1 at %2 MB/s").arg(timeText(static_cast<double>(drive.bytesAvailable()) * every->value() / rate)).arg(rate / 1e6 / every->value(), 0, 'f', 0);
    if (drive.fileSystemType().startsWith("FAT")) text += tr(". FAT drives allow at most 4 GB per file.");
    space->setText(text);
}

void RecordPanel::testDisk() {
    if (!QDir().mkpath(folder->text())) return report(tr("The folder cannot be created: %1").arg(folder->text()), true);
    diskButton->setEnabled(false);
    report(tr("Testing the drive …"), false);
    if (diskTest.joinable()) diskTest.join();
    diskTest = std::jthread([this, path = QDir(folder->text()).absoluteFilePath("gtw_viewer_speed_test.tmp")] {
        QString text;
        bool failed = false;
        double speed = 0;
        try {
            // Zufällige Daten, sonst misst man bei manchen Laufwerken nur ihre Kompression.
            std::vector<uint8_t> data(size_t{64} << 20);
            std::mt19937_64 generator(1);
            for (size_t i = 0; i < data.size(); i += 8) {
                const uint64_t v = generator();
                std::memcpy(data.data() + i, &v, 8);
            }
            DirectFile file(toPath(path));
            const auto begin = std::chrono::steady_clock::now();
            double seconds = 0;
            uint64_t written = 0;
            for (; seconds < 2 && written < uint64_t{4} * 1000000000 - data.size(); written += data.size()) {
                file.write(written, data.data(), data.size());
                seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
            }
            speed = static_cast<double>(written) / seconds;
        } catch (const std::exception& e) {
            text = QString::fromUtf8(e.what());
            failed = true;
        }
        QFile::remove(path);
        QMetaObject::invokeMethod(this, [this, text, failed, speed] {
            QString result = text;
            if (!failed) {
                result = tr("The drive writes %1 MB/s.").arg(speed / 1e6, 0, 'f', 0);
                const double need = rate / every->value();
                // Bei kleinen Bildern begrenzt die Zahl der Buffer, nicht der Speicher.
                const double buffered = std::min(memory->value() * gigabyte, fps > 0 ? maxBuffers * rate / fps : memory->value() * gigabyte);
                if (need > speed) result += tr(" The camera delivers %1 MB/s, a buffer of %2 GB lasts about %3.").arg(need / 1e6, 0, 'f', 0).arg(buffered / gigabyte, 0, 'f', 1).arg(timeText(buffered / (need - speed)));
                else if (need > 0) result += tr(" That is enough for the %1 MB/s of the camera.").arg(need / 1e6, 0, 'f', 0);
            }
            report(result, failed);
            refresh();
        }, Qt::QueuedConnection);
    });
}
