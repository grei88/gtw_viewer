/**
 * @file roieditor.cpp
 * @brief Umsetzung der grafischen Einstellung des Bildausschnitts.
 */
#include "roieditor.h"

#include "imageview.h"
#include "unpack.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace {

const QColor accent(255, 176, 48);
constexpr double handleSize = 9;
constexpr double grabDistance = 7;

// Ein Pixel als RGB, bei Bayer aus dem Viererblock, in dem es liegt.
QRgb pixelAt(const Frame& f, int x, int y) {
    const PixelFormat& format = *f.format;
    const auto to8 = [&](int v) { return v * 255 / format.maxValue(); };
    uint16_t v[4] = {};
    if (format.colors == Colors::bayer) {
        x = std::min(x & ~1, f.width - 2);
        y = std::min(y & ~1, f.height - 2);
        unpackRow(f, y, x, 2, v);
        unpackRow(f, y + 1, x, 2, v + 2);
        const int red = format.redY * 2 + format.redX;
        return qRgb(to8(v[red]), (to8(v[red ^ 1]) + to8(v[red ^ 2])) / 2, to8(v[red ^ 3]));
    }
    unpackRow(f, y, x, 1, v);
    if (format.channels == 1) return qRgb(to8(v[0]), to8(v[0]), to8(v[0]));
    return format.redX ? qRgb(v[2], v[1], v[0]) : qRgb(v[0], v[1], v[2]);
}

// Nur einzelne Pixel lesen: schnell genug für den Thread der Oberfläche, auch bei großen Bildern.
QImage sampled(const Frame& f, int maxWidth) {
    const int step = std::max(f.format->colors == Colors::bayer ? 2 : 1, (f.width + maxWidth - 1) / maxWidth);
    QImage image(f.width / step, f.height / step, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        auto* out = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) out[x] = pixelAt(f, x * step, y * step);
    }
    return image;
}

// Trägt ein Bild des Ausschnitts roi in das verkleinerte Bild des ganzen Sensors ein.
void paste(QImage& sensor, const Frame& f, const Roi& roi, const RoiLimits& limits) {
    const double sx = static_cast<double>(limits.horizontal.total) / sensor.width();
    const double sy = static_cast<double>(limits.vertical.total) / sensor.height();
    const int x0 = static_cast<int>(std::ceil(roi.x / sx));
    const int x1 = std::min(sensor.width(), static_cast<int>(std::ceil((roi.x + roi.width) / sx)));
    const int y0 = static_cast<int>(std::ceil(roi.y / sy));
    const int y1 = std::min(sensor.height(), static_cast<int>(std::ceil((roi.y + roi.height) / sy)));
    for (int y = y0; y < y1; ++y) {
        auto* out = reinterpret_cast<QRgb*>(sensor.scanLine(y));
        const int fy = std::clamp(static_cast<int>(y * sy) - roi.y, 0, f.height - 1);
        for (int x = x0; x < x1; ++x) out[x] = pixelAt(f, std::clamp(static_cast<int>(x * sx) - roi.x, 0, f.width - 1), fy);
    }
}

Qt::CursorShape cursorFor(int edges) {
    switch (edges) {
    case 0: return Qt::ArrowCursor;
    case roiMove: return Qt::SizeAllCursor;
    case roiLeft:
    case roiRight: return Qt::SizeHorCursor;
    case roiTop:
    case roiBottom: return Qt::SizeVerCursor;
    case roiLeft | roiTop:
    case roiRight | roiBottom: return Qt::SizeFDiagCursor;
    default: return Qt::SizeBDiagCursor;
    }
}

}

void RoiModel::setCamera(const RoiLimits& limits, const Roi& roi) {
    if (limits == range && roi == applied) return;
    if (limits.horizontal.total != range.horizontal.total || limits.vertical.total != range.vertical.total) background = {};
    range = limits;
    applied = roi;
    wanted = roi;  // ein Entwurf passt nach einer Änderung an der Kamera nicht mehr sicher
    emit changed();
}

void RoiModel::setDraft(const Roi& roi) {
    if (!range.valid()) return;
    const Roi next = roi == applied ? roi : snapRoi(roi, range);
    if (next == wanted) return;
    wanted = next;
    emit changed();
}

void RoiModel::rememberSensor(const FramePtr& frame) {
    if (!frame || !frame->drawable() || !range.valid() || frame->width != applied.width || frame->height != applied.height) return;
    if (applied == range.full()) background = sampled(*frame, 640);
    else if (!background.isNull()) paste(background, *frame, applied, range);
    else return;
    emit changed();
}

void RoiModel::setEditing(bool on) {
    editing = on;
    emit changed();
}

RoiCanvas::RoiCanvas(RoiModel& m, QWidget* parent) : QWidget(parent), model(m) {
    setMouseTracking(true);
    connect(&model, &RoiModel::changed, this, [this] { update(); });
}

QRectF RoiCanvas::onScreen(const Roi& r) const { return {toScreen(QPointF(r.x, r.y)), toScreen(QPointF(r.x + r.width, r.y + r.height))}; }

void RoiCanvas::drawDraft(QPainter& painter) const {
    const QRectF r = onScreen(model.draft());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 160), 3));
    painter.drawRect(r);
    painter.setPen(QPen(accent, 1.5));
    painter.drawRect(r);
    painter.setBrush(accent);
    painter.setPen(QPen(QColor(0, 0, 0, 160), 1));
    for (int i = 0; i < 9; ++i) {
        if (i == 4) continue;
        const QPointF p(r.left() + r.width() * (i % 3) / 2, r.top() + r.height() * (i / 3) / 2);
        painter.drawRect(QRectF(p.x() - handleSize / 2, p.y() - handleSize / 2, handleSize, handleSize));
    }
}

int RoiCanvas::edgesAt(QPointF pos) const {
    const QRectF r = onScreen(model.draft());
    if (!r.adjusted(-grabDistance, -grabDistance, grabDistance, grabDistance).contains(pos)) return 0;
    // Bei sehr kleinen Rahmen gewinnt der nähere Rand.
    const auto edge = [](double p, double low, double high, int lowEdge, int highEdge) {
        const double a = std::abs(p - low);
        const double b = std::abs(p - high);
        if (std::min(a, b) > grabDistance) return 0;
        return a < b ? lowEdge : highEdge;
    };
    const int edges = edge(pos.x(), r.left(), r.right(), roiLeft, roiRight) | edge(pos.y(), r.top(), r.bottom(), roiTop, roiBottom);
    return edges ? edges : roiMove;
}

// Außerhalb des Rahmens gehen Mausereignisse an das Widget darunter, im Bild also an Zoom und Verschieben.
void RoiCanvas::mousePressEvent(QMouseEvent* event) {
    dragging = event->button() == Qt::LeftButton && model.limits().valid() ? edgesAt(event->position()) : 0;
    if (!dragging) return event->ignore();
    dragStart = event->position();
    before = model.draft();
}

void RoiCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging) {
        const int edges = model.limits().valid() && !(event->buttons() & Qt::LeftButton) ? edgesAt(event->position()) : 0;
        if (edges) setCursor(cursorFor(edges));
        else unsetCursor();
        return event->ignore();
    }
    const QPointF d = (event->position() - dragStart) * sensorPerPixel();
    model.setDraft(dragRoi(before, dragging, qRound(d.x()), qRound(d.y()), model.limits()));
}

void RoiCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (!dragging) event->ignore();
    dragging = 0;
}

RoiOverlay::RoiOverlay(RoiModel& m, ImageView& v) : RoiCanvas(m, &v), view(v) {
    resize(view.size());
    view.installEventFilter(this);
    connect(&view, &ImageView::viewChanged, this, [this] { update(); });
    connect(&model, &RoiModel::changed, this, [this] { setVisible(model.isEditing()); });
    hide();
}

bool RoiOverlay::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::Resize) resize(view.size());
    return RoiCanvas::eventFilter(object, event);
}

// Das gezeigte Bild beginnt am Offset der Kamera.
QPointF RoiOverlay::toScreen(QPointF sensor) const { return view.toWidget(sensor - QPointF(model.current().x, model.current().y)); }
double RoiOverlay::sensorPerPixel() const { return devicePixelRatioF() / view.zoom(); }

void RoiOverlay::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    const QRectF sensor(toScreen(QPointF(0, 0)), toScreen(QPointF(model.limits().horizontal.total, model.limits().vertical.total)));
    const QRectF image = onScreen(model.current());
    // Neben dem Livebild der Rest des Sensors, soweit er schon einmal zu sehen war.
    if (!model.sensorImage().isNull() && !(model.current() == model.limits().full())) {
        QPainterPath outside;
        outside.addRect(sensor);
        QPainterPath inside;
        inside.addRect(image);
        painter.save();
        painter.setClipPath(outside.subtracted(inside));
        painter.setOpacity(0.45);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(sensor, model.sensorImage());
        painter.restore();
    }
    painter.setPen(QPen(QColor(255, 255, 255, 90), 1, Qt::DashLine));
    painter.drawRect(sensor);
    // Alles, was wegfiele, abdunkeln
    QPainterPath shade;
    shade.addRect(sensor);
    QPainterPath keep;
    keep.addRect(onScreen(model.draft()));
    painter.fillPath(shade.subtracted(keep), QColor(0, 0, 0, 110));
    drawDraft(painter);

    const Roi& d = model.draft();
    const QString text = QStringLiteral("%1 x %2  @ %3, %4").arg(d.width).arg(d.height).arg(d.x).arg(d.y);
    QRectF label = painter.fontMetrics().boundingRect(text).adjusted(-6, -3, 6, 3);
    const QRectF r = onScreen(d);
    label.moveBottomLeft(QPointF(r.left(), r.top() - 8));
    label.moveLeft(std::clamp(label.left(), 4.0, std::max(4.0, width() - label.width() - 4)));
    label.moveTop(std::clamp(label.top(), 4.0, std::max(4.0, height() - label.height() - 4)));
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 170));
    painter.drawRoundedRect(label, 4, 4);
    painter.setPen(accent);
    painter.drawText(label, Qt::AlignCenter, text);
}

SensorMap::SensorMap(RoiModel& m, QWidget* parent) : RoiCanvas(m, parent) {
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    connect(&model, &RoiModel::changed, this, [this] { updateGeometry(); });
}

int SensorMap::heightForWidth(int w) const {
    if (!model.limits().valid()) return w * 3 / 4;
    return std::clamp(w * model.limits().vertical.total / model.limits().horizontal.total, 40, w * 3 / 2);
}

double SensorMap::sensorPerPixel() const {
    const RoiLimits& l = model.limits();
    if (!l.valid()) return 1;
    const double margin = 2 * handleSize;
    return std::max(l.horizontal.total / std::max(1.0, width() - margin), l.vertical.total / std::max(1.0, height() - margin));
}

QPointF SensorMap::toScreen(QPointF sensor) const {
    const RoiLimits& l = model.limits();
    const double scale = 1 / sensorPerPixel();
    return QPointF((width() - l.horizontal.total * scale) / 2, (height() - l.vertical.total * scale) / 2) + sensor * scale;
}

void SensorMap::paintEvent(QPaintEvent*) {
    if (!model.limits().valid()) return;
    QPainter painter(this);
    const QRectF sensor(toScreen(QPointF(0, 0)), toScreen(QPointF(model.limits().horizontal.total, model.limits().vertical.total)));
    painter.fillRect(sensor, QColor(25, 27, 29));
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (!model.sensorImage().isNull()) painter.drawImage(sensor, model.sensorImage());
    painter.setPen(QPen(QColor(255, 255, 255, 90), 1));
    painter.drawRect(sensor);
    if (model.isModified()) {
        painter.setPen(QPen(QColor(255, 255, 255, 170), 1, Qt::DashLine));
        painter.drawRect(onScreen(model.current()));
    }
    QPainterPath shade;
    shade.addRect(sensor);
    QPainterPath keep;
    keep.addRect(onScreen(model.draft()));
    painter.fillPath(shade.subtracted(keep), QColor(0, 0, 0, 120));
    drawDraft(painter);
}
