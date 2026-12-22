/**
 * @file imageview.cpp
 * @brief Umsetzung von ImageView.
 */
#include "imageview.h"

#include <QFile>
#include <QMouseEvent>

#include <algorithm>
#include <cmath>

namespace {

constexpr double maxZoom = 128;
constexpr double minZoom = 1.0 / 250;  // makeExcerpt kann höchstens 256-fach verkleinern

struct Params {  // Aufbau wie in view.frag
    float clip[16];
    float view[4];
    float image[4];
    float excerpt[4];
    float kind[4];
    float tone[4];
    float red[4];
    float cross[4];
};

QShader shader(const char* name) {
    QFile file(QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly)) qFatal("Missing shader: %s", name);
    return QShader::fromSerialized(file.readAll());
}

double milliseconds(std::chrono::steady_clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

}

ImageView::ImageView(QWidget* parent) : QRhiWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(160, 120);
    thread = std::thread([this] { work(); });
}

ImageView::~ImageView() {
    {
        const std::lock_guard lock(mutex);
        quit = true;
    }
    wake.notify_all();
    thread.join();
}

void ImageView::setFrame(FramePtr frame) {
    if (frame && !frame->drawable()) return;
    const bool clear = !frame;
    FramePtr old;  // außerhalb der Sperre freigeben
    {
        const std::lock_guard lock(mutex);
        old = std::exchange(latest, std::move(frame));
        newFrame = latest != nullptr;
        if (latest && view.fitting && (!old || old->width != latest->width || old->height != latest->height)) {
            applyFit();
            QMetaObject::invokeMethod(this, &ImageView::viewChanged, Qt::QueuedConnection);
        }
    }
    wake.notify_all();
    if (clear && old) QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
}

FramePtr ImageView::frame() const {
    const std::lock_guard lock(mutex);
    return latest;
}

// Mit gesperrtem mutex aufrufen.
void ImageView::applyFit() {
    if (!latest) return;
    view.zoom = std::clamp(std::min(static_cast<double>(view.width) / latest->width, static_cast<double>(view.height) / latest->height), minZoom, maxZoom);
    view.x = (latest->width - view.width / view.zoom) / 2;
    view.y = (latest->height - view.height / view.zoom) / 2;
}

void ImageView::changed() {
    wake.notify_all();
    update();  // sofort mit dem vorhandenen Ausschnitt zeichnen, der passende folgt
    emit viewChanged();
}

void ImageView::fit() {
    {
        const std::lock_guard lock(mutex);
        view.fitting = true;
        newView = true;
        applyFit();
    }
    changed();
}

void ImageView::showArea(const QRectF& area) {
    if (area.isEmpty()) return;
    {
        const std::lock_guard lock(mutex);
        view.fitting = false;
        view.zoom = std::clamp(std::min(view.width / area.width(), view.height / area.height()), minZoom, maxZoom);
        view.x = area.center().x() - view.width / view.zoom / 2;
        view.y = area.center().y() - view.height / view.zoom / 2;
        newView = true;
    }
    changed();
}

QPointF ImageView::toWidget(QPointF image) const {
    const std::lock_guard lock(mutex);
    return (image - QPointF(view.x, view.y)) * view.zoom / devicePixelRatioF();
}

QPointF ImageView::toImage(QPointF widget) const {
    const std::lock_guard lock(mutex);
    return QPointF(view.x, view.y) + widget * devicePixelRatioF() / view.zoom;
}

void ImageView::setZoom(double zoom, QPointF anchor) {
    {
        const std::lock_guard lock(mutex);
        const QPointF p = anchor * devicePixelRatioF();
        const double old = view.zoom;
        view.fitting = false;
        view.zoom = std::clamp(zoom, minZoom, maxZoom);
        view.x += p.x() / old - p.x() / view.zoom;
        view.y += p.y() / old - p.y() / view.zoom;
        newView = true;
    }
    changed();
}

double ImageView::zoom() const {
    const std::lock_guard lock(mutex);
    return view.zoom;
}

void ImageView::pan(QPointF delta) {
    {
        const std::lock_guard lock(mutex);
        const QPointF p = delta * devicePixelRatioF() / view.zoom;
        view.fitting = false;
        view.x -= p.x();
        view.y -= p.y();
        if (latest) {  // die Bildmitte des Fensters bleibt auf dem Bild
            const double w = view.width / view.zoom / 2;
            const double h = view.height / view.zoom / 2;
            view.x = std::clamp(view.x, -w, latest->width - w);
            view.y = std::clamp(view.y, -h, latest->height - h);
        }
        newView = true;
    }
    changed();
}

void ImageView::setSmooth(bool on) {
    smooth = on;
    update();
}

void ImageView::setTone(const Tone& t) {
    tone = t;
    update();
}

void ImageView::setCross(bool on, QPoint pixel, int average) {
    if (on == crossOn && pixel == crossPixel && average == crossAverage) return;
    crossOn = on;
    crossPixel = pixel;
    crossAverage = average;
    update();
}

QRect ImageView::visibleArea() const {
    const QPointF a = toImage(QPointF(0, 0));
    const QPointF b = toImage(QPointF(width(), height()));
    const std::lock_guard lock(mutex);
    if (!latest) return {};
    return QRect(QPoint(static_cast<int>(std::floor(a.x())), static_cast<int>(std::floor(a.y()))), QPoint(static_cast<int>(std::ceil(b.x())) - 1, static_cast<int>(std::ceil(b.y())) - 1)) &
           QRect(0, 0, latest->width, latest->height);
}

void ImageView::setMaxRate(double fps) {
    const std::lock_guard lock(mutex);
    maxRate = fps;
}

void ImageView::work() {
    auto lastStart = Clock::now() - std::chrono::hours(1);
    FramePtr current;
    std::unique_lock lock(mutex);
    for (;;) {
        wake.wait(lock, [this] { return quit || (!isReady && latest && (newFrame || newView)); });
        if (quit) return;
        const double rate = maxRate >= 0 ? maxRate : static_cast<double>(latest->width) * latest->height >= 50e6 ? 30 : 0;
        const auto due = lastStart + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(rate > 0 ? 1 / rate : 0));
        if (!newView && Clock::now() < due) {
            wake.wait_until(lock, due);
            continue;
        }
        if (newFrame) lastStart = Clock::now();
        const bool keepFrame = !newFrame;
        newFrame = newView = false;
        current = latest;
        const View v = view;

        const double w = v.width / v.zoom;
        const double h = v.height / v.zoom;
        const int binning = std::max(1, static_cast<int>(1 / v.zoom + 1e-6));
        const auto area = [&](double margin) {
            const auto x = [&](double c) { return static_cast<int>(std::clamp(c, 0.0, static_cast<double>(current->width))); };
            const auto y = [&](double c) { return static_cast<int>(std::clamp(c, 0.0, static_cast<double>(current->height))); };
            return QRect(QPoint(x(v.x - w * margin), y(v.y - h * margin)), QPoint(x(v.x + w * (1 + margin) + 1), y(v.y + h * (1 + margin) + 1)));
        };
        // Beim Schieben und Zoomen reicht oft der vorhandene Ausschnitt, die GPU zeichnet ihn an der neuen Stelle.
        if (keepFrame && covered.isValid() && binning == coveredBinning && covered.contains(area(0))) {
            current.reset();
            continue;
        }
        // Ein kleiner Rand ringsum, damit beim Verschieben nicht sofort eine Lücke entsteht.
        const QRect wanted = area(0.05);
        covered = wanted;
        coveredBinning = binning;
        std::vector<uint8_t> memory = std::move(spare);
        lock.unlock();

        const auto begin = Clock::now();
        Excerpt e = makeExcerpt(current, wanted.left(), wanted.top(), wanted.right(), wanted.bottom(), binning, pool, std::move(memory));
        const double ms = milliseconds(Clock::now() - begin);
        current.reset();

        lock.lock();
        ready = std::move(e);
        readyMs = ms;
        readyIsNew = !keepFrame;
        isReady = latest != nullptr;  // sonst wurde inzwischen geleert
        if (!isReady) continue;
        QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
    }
}

void ImageView::initialize(QRhiCommandBuffer*) {
    if (device == rhi() && pipeline) return;
    releaseResources();
    device = rhi();
    params.reset(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Params)));
    params->create();
    texture.reset(device->newTexture(QRhiTexture::R16, QSize(1, 1)));
    texture->create();
    sampler.reset(device->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    sampler->create();
    bindings.reset(device->newShaderResourceBindings());
    bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, params.get()),
                           QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, texture.get(), sampler.get())});
    bindings->create();
    pipeline.reset(device->newGraphicsPipeline());
    pipeline->setShaderStages({{QRhiShaderStage::Vertex, shader(":/shaders/view.vert.qsb")}, {QRhiShaderStage::Fragment, shader(":/shaders/view.frag.qsb")}});
    pipeline->setVertexInputLayout({});
    pipeline->setShaderResourceBindings(bindings.get());
    pipeline->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
    pipeline->create();
    // Der gezeigte Ausschnitt lag auf dem alten Gerät und muss neu berechnet werden.
    shown = {};
    {
        const std::lock_guard lock(mutex);
        covered = {};
        newView = true;
    }
    wake.notify_all();
}

void ImageView::releaseResources() {
    pipeline.reset();
    bindings.reset();
    sampler.reset();
    texture.reset();
    params.reset();
    device = nullptr;
}

void ImageView::render(QRhiCommandBuffer* cb) {
    QRhiResourceUpdateBatch* updates = device->nextResourceUpdateBatch();
    const auto begin = Clock::now();
    View v;
    bool fresh = false;
    bool newImage = false;
    double excerptMs = 0;
    Excerpt old;
    {
        const std::lock_guard lock(mutex);
        v = view;
        if (isReady) {
            old = std::exchange(shown, std::move(ready));
            spare = std::move(old.data);
            ready = {};
            isReady = false;
            excerptMs = readyMs;
            fresh = true;
            newImage = readyIsNew;
        }
        if (!latest) shown = {};
    }
    if (fresh) wake.notify_all();
    const bool rgb = shown.format && shown.format->colors == Colors::rgb;
    if (fresh && shown.width > 0) {
        const auto format = rgb ? QRhiTexture::RGBA8 : QRhiTexture::R16;
        // Die Textur wächst nur. Sie bei jeder Zoomstufe neu anzulegen, würde die Oberfläche bremsen.
        const QSize need(shown.width, shown.height);
        const QSize have = texture->pixelSize();
        if (texture->format() != format || need.width() > have.width() || need.height() > have.height()) {
            const auto roundUp = [](int v) { return (v + 511) / 512 * 512; };
            texture->setFormat(format);
            texture->setPixelSize(QSize(roundUp(need.width()), roundUp(need.height())).expandedTo(have));
            texture->create();
        }
        // Ohne Kopie: shown bleibt bis zum nächsten render unverändert.
        QRhiTextureSubresourceUploadDescription pixels(QByteArray::fromRawData(reinterpret_cast<const char*>(shown.data.data()), static_cast<qsizetype>(shown.data.size())));
        pixels.setSourceSize(need);
        pixels.setDataStride(static_cast<quint32>(shown.width) * (rgb ? 4 : 2));
        updates->uploadTexture(texture.get(), QRhiTextureUploadEntry(0, 0, pixels));
        if (newImage) {
            ++shownCount;
            QMetaObject::invokeMethod(this, &ImageView::imageShown, Qt::QueuedConnection);
        }
    }

    const QSize size = renderTarget()->pixelSize();
    const auto f = [](auto value) { return static_cast<float>(value); };
    Params p{};
    const QMatrix4x4 clip = device->clipSpaceCorrMatrix();
    std::copy_n(clip.constData(), 16, p.clip);
    p.kind[2] = -1;
    if (shown.format && shown.width > 0) {
        const PixelFormat& format = *shown.format;
        const float values[][4] = {{f(v.x), f(v.y), f(1 / v.zoom), f(size.height())},
                                   {f(shown.imageWidth), f(shown.imageHeight), f(size.width()), smooth || v.zoom < 1 ? 1.0f : 0.0f},
                                   {f(shown.x), f(shown.y), f(shown.binning), shown.scale},
                                   {f(shown.width), f(shown.height), rgb ? 2.0f : format.colors == Colors::bayer ? 1.0f : 0.0f, 0},
                                   {tone.black, 1 / (tone.white - tone.black), 1 / tone.gamma, f(tone.map)},
                                   {f(format.redX), f(format.redY), tone.clipping ? 1.0f : 0.0f, 0},
                                   {std::floor(f((crossPixel.x() + 0.5 - v.x) * v.zoom)) + 0.5f, std::floor(f((crossPixel.y() + 0.5 - v.y) * v.zoom)) + 0.5f, crossAverage > 1 ? f(crossAverage * v.zoom / 2) : 0.0f, crossOn ? 1.0f : 0.0f}};
        static_assert(sizeof values == sizeof(Params) - sizeof p.clip);
        std::copy_n(&values[0][0], sizeof values / sizeof(float), p.view);
    }
    updates->updateDynamicBuffer(params.get(), 0, sizeof p, &p);

    cb->beginPass(renderTarget(), Qt::black, {1.0f, 0}, updates);
    cb->setGraphicsPipeline(pipeline.get());
    cb->setViewport(QRhiViewport(0, 0, f(size.width()), f(size.height())));
    cb->setShaderResources();
    cb->draw(3);
    cb->endPass();
    if (fresh && timings.size() < 10000) timings.push_back({excerptMs, milliseconds(Clock::now() - begin)});
}

void ImageView::resizeEvent(QResizeEvent* event) {
    QRhiWidget::resizeEvent(event);
    {
        const std::lock_guard lock(mutex);
        view.width = std::max(1, qRound(width() * devicePixelRatioF()));
        view.height = std::max(1, qRound(height() * devicePixelRatioF()));
        if (view.fitting) applyFit();
        newView = true;
    }
    changed();
}

void ImageView::wheelEvent(QWheelEvent* event) {
    setZoom(zoom() * std::pow(1.25, event->angleDelta().y() / 120.0), event->position());
    event->accept();
}

void ImageView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    pressed = dragged = event->position();
    moved = false;
}

void ImageView::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        // Ein leichtes Zittern beim Klicken soll das Bild nicht verschieben.
        if (!moved && (event->position() - pressed).manhattanLength() > 3) {
            moved = true;
            setCursor(Qt::ClosedHandCursor);
        }
        if (moved) {
            pan(event->position() - dragged);
            dragged = event->position();
        }
    }
    emit cursorMoved(pixelAt(event->position()));
}

QPoint ImageView::pixelAt(QPointF widget) const {
    const QPointF p = toImage(widget);
    const std::lock_guard lock(mutex);
    if (!latest || p.x() < 0 || p.y() < 0 || p.x() >= latest->width || p.y() >= latest->height) return {-1, -1};
    return {static_cast<int>(p.x()), static_cast<int>(p.y())};
}

void ImageView::mouseReleaseEvent(QMouseEvent* event) {
    unsetCursor();
    if (event->button() != Qt::LeftButton || moved) return;
    const QPoint pixel = pixelAt(event->position());
    if (pixel.x() >= 0) emit clicked(pixel);
}
void ImageView::mouseDoubleClickEvent(QMouseEvent*) { fit(); }
void ImageView::leaveEvent(QEvent*) { emit cursorMoved(QPoint(-1, -1)); }
