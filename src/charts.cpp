/**
 * @file charts.cpp
 * @brief Umsetzung der Diagramme.
 */
#include "charts.h"

#include "colormap.h"
#include "numberbox.h"
#include "unpack.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

// Auf dunklem Grund auch bei Farbfehlsichtigkeit unterscheidbar (geprüft mit einem Validator, Abstand mindestens 8).
const QColor channelColors[] = {QColor(0xe6, 0x67, 0x67), QColor(0x00, 0x83, 0x00), QColor(0x39, 0x87, 0xe5)};
const QColor monoColor(0xc3, 0xc2, 0xb7);
const QColor surface(0x19, 0x1b, 0x1d);
const QColor grid(0x38, 0x3a, 0x3c);
const QColor textColor(0xa8, 0xa7, 0xa0);
const QColor strongText(0xf0, 0xef, 0xea);
const QColor accent(255, 176, 48);
constexpr double grabDistance = 8;

QColor colorOf(int channel, int channels) { return channels == 1 ? monoColor : channelColors[channel]; }
QString nameOf(int channel, int channels) { return channels == 1 ? QObject::tr("Gray") : QStringList{"R", "G", "B"}[channel]; }

// Pixelwert ohne Tausenderpunkt, Nachkommastelle nur wenn sie etwas sagt
QString number(double v) {
    QLocale locale;
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    return locale.toString(v, 'f', v < 100 && std::abs(v - std::round(v)) > 0.05 ? 1 : 0);
}

// Text auf dunklem Kästchen, damit er auf Kurven lesbar bleibt.
void drawNote(QPainter& p, QPointF topRight, const QString& text) {
    QRectF r = p.fontMetrics().boundingRect(text).adjusted(-5, -2, 5, 2);
    r.moveTopRight(topRight);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 170));
    p.drawRoundedRect(r, 3, 3);
    p.setPen(strongText);
    p.drawText(r, Qt::AlignCenter, text);
}

}

HistogramChart::HistogramChart(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setAccessibleName(tr("Histogram"));
}

void HistogramChart::setHistogram(const Histogram& h) {
    data = h;
    update();
}

void HistogramChart::setLogarithmic(bool on) {
    logarithmic = on;
    update();
}

void HistogramChart::setTone(const Tone& t) {
    tone = t;
    update();
}

QRectF HistogramChart::plot() const { return QRectF(rect()).adjusted(8, 6, -8, -34); }

int HistogramChart::handleAt(double x) const {
    const QRectF r = plot();
    const double a = std::abs(x - (r.left() + r.width() * tone.black));
    const double b = std::abs(x - (r.left() + r.width() * tone.white));
    if (std::min(a, b) > grabDistance) return 0;
    if (a == b) return x < r.center().x() ? 2 : 1;  // übereinander: in die Richtung, in der Platz ist
    return a < b ? 1 : 2;
}

void HistogramChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), surface);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = plot();
    QFont font = p.font();
    font.setPointSizeF(font.pointSizeF() * 0.85);
    p.setFont(font);

    // Je Bildpunkt eine Säule, sonst gingen einzelne Werte unter.
    const int columns = std::max(1, static_cast<int>(r.width()));
    std::array<std::vector<double>, 3> heights;
    double top = 1;
    for (int c = 0; c < data.channels; ++c) {
        heights[c].assign(static_cast<size_t>(columns), 0);
        const int bins = data.maxValue + 1;
        if (bins >= columns) {
            for (int v = 0; v < bins; ++v) heights[c][static_cast<size_t>(static_cast<int64_t>(v) * columns / bins)] += static_cast<double>(data.counts[c][v]);
        } else {
            for (int x = 0; x < columns; ++x) heights[c][x] = static_cast<double>(data.counts[c][static_cast<size_t>(static_cast<int64_t>(x) * bins / columns)]);
        }
        top = std::max(top, *std::max_element(heights[c].begin(), heights[c].end()));
    }
    const auto y = [&](double n) { return r.bottom() - r.height() * (logarithmic ? std::log10(1 + n) / std::log10(1 + top) : n / top); };

    p.setPen(QPen(grid, 1));
    if (logarithmic) {
        for (double n = 10; n < top; n *= 10) p.drawLine(QPointF(r.left(), y(n)), QPointF(r.right(), y(n)));
    } else {
        for (int i = 1; i < 4; ++i) p.drawLine(QPointF(r.left(), r.top() + r.height() * i / 4), QPointF(r.right(), r.top() + r.height() * i / 4));
    }
    // Direkt in ein Bild gerechnet. Mit Pfaden oder vielen Strichen braucht Qt dafür 50 bis 200 ms.
    const int rows = std::max(1, static_cast<int>(r.height()));
    struct Column {
        int top;   // hier beginnt die Fläche
        int from;  // Rand der Kurve, bis zum Nachbarn verbunden
        int to;
    };
    std::array<std::vector<Column>, 3> shape;
    for (int c = 0; c < data.channels; ++c) {
        shape[c].resize(static_cast<size_t>(columns));
        int before = -1;
        for (int x = 0; x < columns; ++x) {
            const int here = std::clamp(static_cast<int>(y(heights[c][x]) - r.top()), 0, rows - 1);
            if (before < 0) before = here;
            shape[c][x] = {here, std::min(here, before), std::max(here, before)};
            before = here;
        }
    }
    QImage area(columns, rows, QImage::Format_ARGB32_Premultiplied);
    area.fill(Qt::transparent);
    const int alpha = data.channels == 1 ? 70 : 45;
    for (int row = 0; row < rows; ++row) {
        auto* out = reinterpret_cast<QRgb*>(area.scanLine(row));
        for (int c = 0; c < data.channels; ++c) {
            const QRgb solid = colorOf(c, data.channels).rgb();
            const QRgb tint = qPremultiply(qRgba(qRed(solid), qGreen(solid), qBlue(solid), alpha));
            for (int x = 0; x < columns; ++x) {
                const Column& s = shape[c][x];
                if (row >= s.from && row <= s.to) {
                    out[x] = solid;
                } else if (row > s.top) {
                    const QRgb old = out[x];
                    const int keep = 255 - alpha;
                    out[x] = qRgba(qRed(tint) + qRed(old) * keep / 255, qGreen(tint) + qGreen(old) * keep / 255, qBlue(tint) + qBlue(old) * keep / 255, alpha + qAlpha(old) * keep / 255);
                }
            }
        }
    }
    p.drawImage(r.topLeft(), area);
    p.setPen(QPen(textColor, 1));
    p.drawLine(r.bottomLeft(), r.bottomRight());

    // Grauverlauf oder Falschfarben, so wie die Anzeige die Werte umsetzt.
    const QRectF bar(r.left(), r.bottom() + 3, r.width(), 7);
    for (int x = 0; x < columns; ++x) {
        const float t = tone.apply(static_cast<float>(x) / static_cast<float>(columns));
        const std::array<float, 3> c = colormap(tone.map, t);
        p.fillRect(QRectF(bar.left() + x, bar.top(), 1.5, bar.height()), QColor::fromRgbF(c[0], c[1], c[2]));
    }
    p.setPen(textColor);
    const double base = bar.bottom() + 2;
    for (int i = 0; i <= 4; ++i) {
        const QString text = QString::number(data.maxValue * i / 4);
        const QRectF label(r.left() + r.width() * i / 4 - 40, base, 80, 18);
        if (data.channels) p.drawText(i == 0 ? label.translated(40, 0) : i == 4 ? label.translated(-40, 0) : label, (i == 0 ? Qt::AlignLeft : i == 4 ? Qt::AlignRight : Qt::AlignHCenter) | Qt::AlignTop, text);
    }

    for (const double t : {static_cast<double>(tone.black), static_cast<double>(tone.white)}) {
        const double x = r.left() + r.width() * t;
        p.setPen(QPen(accent, 1.2));
        p.drawLine(QPointF(x, r.top()), QPointF(x, bar.bottom()));
        p.setBrush(accent);
        p.setPen(Qt::NoPen);
        const QPointF grip[] = {{x - 6, bar.bottom() + 6}, {x + 6, bar.bottom() + 6}, {x, bar.top()}};
        p.drawPolygon(grip, 3);
    }

    if (data.channels && hover >= r.left() && hover < r.right() && !dragged) {
        p.setPen(QPen(textColor, 1, Qt::DotLine));
        p.drawLine(QPointF(hover, r.top()), QPointF(hover, r.bottom()));
        const int bins = data.maxValue + 1;
        const int column = std::clamp(static_cast<int>(hover - r.left()), 0, columns - 1);
        const int first = static_cast<int>(static_cast<int64_t>(column) * bins / columns);
        const int last = std::max(first, static_cast<int>((static_cast<int64_t>(column) + 1) * bins / columns) - 1);
        QStringList parts{first == last ? QString::number(first) : QStringLiteral("%1\u2013%2").arg(first).arg(last)};
        for (int c = 0; c < data.channels; ++c) parts << (data.channels == 1 ? QString() : nameOf(c, 3) + " ") + QLocale().toString(static_cast<qulonglong>(heights[c][column]));
        drawNote(p, QPointF(r.right(), r.top()), parts.join(QStringLiteral("  ")));
    }
}

void HistogramChart::mousePressEvent(QMouseEvent* event) {
    dragged = event->button() == Qt::LeftButton ? handleAt(event->position().x()) : 0;
}

void HistogramChart::mouseMoveEvent(QMouseEvent* event) {
    hover = event->position().x();
    if (!dragged) {
        setCursor(handleAt(hover) ? Qt::SizeHorCursor : Qt::ArrowCursor);
        update();
        return;
    }
    const QRectF r = plot();
    const double t = std::clamp((hover - r.left()) / r.width(), 0.0, 1.0);
    constexpr double gap = 0.002;  // sonst wäre die Verstärkung unendlich
    if (dragged == 1) emit rangeDragged(std::min<double>(t, tone.white - gap), tone.white);
    else emit rangeDragged(tone.black, std::max<double>(t, tone.black + gap));
}

void HistogramChart::mouseReleaseEvent(QMouseEvent*) { dragged = 0; }

void HistogramChart::leaveEvent(QEvent*) {
    hover = -1;
    update();
}

HistogramPanel::HistogramPanel(ImageView& v, QWidget* parent)
    : QWidget(parent), view(v), chart(new HistogramChart), stats(new QLabel), note(new QLabel), area(new QComboBox), logarithmic(new QCheckBox(tr("Logarithmic"))),
      continuous(new QCheckBox(tr("continuous"))), gamma(new NumberBox), colors(new QComboBox), clipping(new QCheckBox(tr("Mark over- and underexposure"))) {
    area->addItems({tr("Whole image"), tr("Visible area")});
    area->setAccessibleName(tr("Histogram area"));
    colors->addItems({tr("Gray or color"), "Viridis", "Inferno"});
    colors->setAccessibleName(tr("False colors"));
    colors->setToolTip(tr("Color images are mapped by brightness"));
    gamma->setRange(0.2, 5);
    gamma->setSingleStep(0.1);
    gamma->setValue(1);
    gamma->setAccessibleName(tr("Gamma"));
    clipping->setToolTip(tr("Red: at least one channel at its maximum. Blue: all channels at 0."));
    stats->setTextInteractionFlags(Qt::TextSelectableByMouse);
    note->setStyleSheet("color: palette(placeholder-text);");
    note->setWordWrap(true);
    auto* automatic = new QPushButton(tr("Auto"));
    automatic->setToolTip(tr("Set black and white point to 0.1 % and 99.9 % of the pixels"));
    auto* reset = new QPushButton(tr("Reset"));

    auto* top = new QHBoxLayout;
    top->addWidget(area, 1);
    top->addWidget(logarithmic);
    auto* contrast = new QHBoxLayout;
    contrast->addWidget(automatic);
    contrast->addWidget(continuous);
    contrast->addStretch(1);
    contrast->addWidget(reset);
    auto* form = new QFormLayout;
    form->addRow(tr("Gamma"), gamma);
    form->addRow(tr("Colors"), colors);
    form->addRow(clipping);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(chart, 1);
    layout->addWidget(note);
    layout->addWidget(stats);
    layout->addLayout(contrast);
    layout->addLayout(form);

    connect(area, &QComboBox::currentIndexChanged, this, &HistogramPanel::requestChanged);
    connect(logarithmic, &QCheckBox::toggled, chart, &HistogramChart::setLogarithmic);
    connect(chart, &HistogramChart::rangeDragged, this, [this](double black, double white) {
        continuous->setChecked(false);
        tone.black = static_cast<float>(black);
        tone.white = static_cast<float>(white);
        apply();
    });
    connect(automatic, &QPushButton::clicked, this, &HistogramPanel::stretch);
    connect(continuous, &QCheckBox::toggled, this, [this](bool on) {
        if (on) stretch();
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        continuous->setChecked(false);
        const QSignalBlocker blocker(gamma);
        gamma->setValue(1);
        tone.black = 0;
        tone.white = 1;
        tone.gamma = 1;
        apply();
    });
    connect(gamma, &QDoubleSpinBox::valueChanged, this, [this](double g) {
        tone.gamma = static_cast<float>(g);
        apply();
    });
    connect(colors, &QComboBox::currentIndexChanged, this, [this](int i) {
        tone.map = i;
        apply();
    });
    connect(clipping, &QCheckBox::toggled, this, [this](bool on) {
        tone.clipping = on;
        apply();
    });
}

void HistogramPanel::apply() {
    chart->setTone(tone);
    view.setTone(tone);
}

void HistogramPanel::stretch() {
    if (!latest.channels) return;
    const double range = latest.maxValue;
    double black = latest.percentile(0.001) / range;
    double white = latest.percentile(0.999) / range;
    if (white - black < 0.01) {  // fast einfarbiges Bild, Rauschen nicht auf vollen Kontrast ziehen
        black = std::max(0.0, black - 0.005);
        white = std::min(1.0, black + 0.01);
        black = white - 0.01;
    }
    tone.black = static_cast<float>(black);
    tone.white = static_cast<float>(white);
    apply();
}

bool HistogramPanel::visibleOnly() const { return area->currentIndex() == 1; }

void HistogramPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    emit requestChanged();
}

void HistogramPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    emit requestChanged();
}

void HistogramPanel::setHistogram(const Histogram& h) {
    latest = h;
    chart->setHistogram(h);
    if (continuous->isChecked()) stretch();
    note->setVisible(h.rowStep > 1);
    note->setText(tr("Live image: counting 1 of %1 row pairs").arg(h.rowStep));
    QString html = "<table cellspacing='0' cellpadding='2' width='100%'><tr><td></td>";
    for (const QString& head : {tr("Mean"), QStringLiteral("\u03C3"), tr("Min"), tr("Max"), tr("Saturated")}) html += "<td align='right'>" + head + "</td>";
    html += "</tr>";
    for (int c = 0; c < h.channels; ++c) {
        const ChannelStats& s = h.stats[c];
        html += QStringLiteral("<tr><td><span style='color:%1'>\u25A0</span> %2</td>").arg(colorOf(c, h.channels).name(), nameOf(c, h.channels));
        const QString percent = s.saturated > 0 && s.saturated < 0.00005 ? QStringLiteral("&lt; 0.01 %") : QLocale().toString(s.saturated * 100, 'f', 2) + " %";
        for (const QString& cell : {number(s.mean), number(s.deviation), QString::number(s.minimum), QString::number(s.maximum), percent}) html += "<td align='right'>" + cell + "</td>";
        html += "</tr>";
    }
    html = h.channels ? html + "</table>" : tr("No image");
    if (stats->text() != html) stats->setText(html);
}

ProfileView::ProfileView(const ImageView& v, Qt::Orientation o, QWidget* parent) : QWidget(parent), view(v), orientation(o) {
    setMouseTracking(true);
    setAccessibleName(o == Qt::Horizontal ? tr("Horizontal profile") : tr("Vertical profile"));
    if (o == Qt::Horizontal) setFixedHeight(130);
    else setFixedWidth(150);
    connect(&view, &ImageView::viewChanged, this, [this] { update(); });
}

void ProfileView::setProfile(const Profile& p, int pos) {
    data = p;
    position = pos;
    update();
}

void ProfileView::setAutoRange(bool on) {
    autoRange = on;
    update();
}

void ProfileView::paintEvent(QPaintEvent*) {
    const bool horizontal = orientation == Qt::Horizontal;
    QPainter p(this);
    p.fillRect(rect(), surface);
    if (!data.channels || data.values[0].empty()) return;
    p.setRenderHint(QPainter::Antialiasing);
    QFont font = p.font();
    font.setPointSizeF(font.pointSizeF() * 0.85);
    p.setFont(font);

    const int length = horizontal ? width() : height();
    const double depth = (horizontal ? height() : width()) - 12;
    const auto imageAt = [&](double screen) { return horizontal ? view.toImage(QPointF(screen, 0)).x() : view.toImage(QPointF(0, screen)).y(); };
    const auto count = static_cast<int>(data.values[0].size());
    const auto sampleAt = [&](double screen) { return static_cast<int>(std::floor(imageAt(screen) / data.step)); };

    // Kleinster und größter Wert je Bildpunkt, sonst verschwinden bei großen Bildern schmale Spitzen.
    struct Range {
        float low = 0;
        float high = 0;
        bool valid = false;
    };
    std::array<std::vector<Range>, 3> ranges;
    float low = static_cast<float>(data.maxValue);
    float high = 0;
    for (int c = 0; c < data.channels; ++c) {
        ranges[c].resize(static_cast<size_t>(length));
        for (int s = 0; s < length; ++s) {
            const int first = std::max(0, sampleAt(s));
            const int last = std::min(count - 1, std::max(first, sampleAt(s + 1) - 1));
            if (sampleAt(s) >= count || sampleAt(s + 1) < 0 || first > last) continue;
            const auto [a, b] = std::minmax_element(data.values[c].begin() + first, data.values[c].begin() + last + 1);
            ranges[c][s] = {*a, *b, true};
            low = std::min(low, *a);
            high = std::max(high, *b);
        }
    }
    double from = 0;
    double to = data.maxValue;
    if (autoRange && high >= low) {
        const double margin = std::max(1.0, (high - low) * 0.05);
        from = std::max(0.0, low - margin);
        to = std::min<double>(data.maxValue, high + margin);
    }
    const auto point = [&](double along, double value) {
        const double d = (value - from) / std::max(1e-9, to - from) * depth;
        return horizontal ? QPointF(along, height() - 6 - d) : QPointF(6 + d, along);
    };
    p.setPen(QPen(grid, 1));
    for (int i = 0; i <= 4; ++i) p.drawLine(point(0, from + (to - from) * i / 4), point(length, from + (to - from) * i / 4));

    // Je Bildpunkt ein Strich vom kleinsten zum größten Wert, bis an den Nachbarn verlängert. Ein geglätteter Pfad mit denselben
    // Punkten sieht kaum anders aus, braucht bei großen Bildern aber fast eine Sekunde.
    p.setRenderHint(QPainter::Antialiasing, false);
    QList<QLineF> lines;
    for (int c = 0; c < data.channels; ++c) {
        lines.clear();
        for (int s = 0; s < length; ++s) {
            Range r = ranges[c][s];
            if (!r.valid) continue;
            if (s > 0 && ranges[c][s - 1].valid) {
                r.low = std::min(r.low, ranges[c][s - 1].high);
                r.high = std::max(r.high, ranges[c][s - 1].low);
            }
            QPointF from1 = point(s, r.low);
            const QPointF to1 = point(s, r.high);
            if ((to1 - from1).manhattanLength() < 1) from1 += horizontal ? QPointF(0, 1) : QPointF(-1, 0);
            lines << QLineF(from1, to1);
        }
        p.setPen(QPen(colorOf(c, data.channels), 1));
        p.drawLines(lines);
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(textColor);
    const QString title = horizontal ? tr("Row %1").arg(position) : tr("Column %1").arg(position);
    if (horizontal) {
        p.drawText(QRectF(4, 2, 200, 16), Qt::AlignLeft, number(to));
        p.drawText(QRectF(4, height() - 18, 200, 16), Qt::AlignLeft, number(from));
        p.drawText(QRectF(70, 2, 200, 16), Qt::AlignLeft, title);
    } else {
        p.drawText(QRectF(4, 2, width() - 8, 16), Qt::AlignLeft, number(from));
        p.drawText(QRectF(4, 2, width() - 8, 16), Qt::AlignRight, number(to));
        p.drawText(QRectF(4, height() - 18, width() - 8, 16), Qt::AlignHCenter, title);
    }
    if (hover < 0) return;
    const int i = sampleAt(hover);
    if (i < 0 || i >= count) return;
    p.setPen(QPen(textColor, 1, Qt::DotLine));
    p.drawLine(point(hover, from), point(hover, to));
    QStringList parts{QString::number(i * data.step) + ":"};
    for (int c = 0; c < data.channels; ++c) parts << (data.channels == 1 ? QString() : nameOf(c, 3) + " ") + number(data.values[c][static_cast<size_t>(i)]);
    drawNote(p, QPointF(width() - 4, horizontal ? 2 : std::clamp(hover + 6, 20.0, height() - 40.0)), parts.join(' '));
}

void ProfileView::mouseMoveEvent(QMouseEvent* event) {
    hover = orientation == Qt::Horizontal ? event->position().x() : event->position().y();
    update();
}

void ProfileView::leaveEvent(QEvent*) {
    hover = -1;
    update();
}

ImageOverlay::ImageOverlay(ImageView& v) : QWidget(&v), view(v) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    resize(view.size());
    view.installEventFilter(this);
    connect(&view, &ImageView::viewChanged, this, [this] {
        setVisible(view.zoom() / devicePixelRatioF() >= 32);
        if (isVisible()) update();
    });
    connect(&view, &ImageView::imageShown, this, [this] {
        if (isVisible()) update();
    });
    hide();
}

bool ImageOverlay::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::Resize) resize(view.size());
    return QWidget::eventFilter(object, event);
}

void ImageOverlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const FramePtr frame = view.frame();
    if (!frame) return;
    const PixelFormat& f = *frame->format;
    const QPointF a = view.toImage(QPointF(0, 0));
    const QPointF b = view.toImage(QPointF(width(), height()));
    const int left = std::max(0, static_cast<int>(std::floor(a.x())));
    const int top = std::max(0, static_cast<int>(std::floor(a.y())));
    const int right = std::min(frame->width, static_cast<int>(std::ceil(b.x())));
    const int bottom = std::min(frame->height, static_cast<int>(std::ceil(b.y())));
    if (right <= left || bottom <= top) return;
    const double size = view.zoom() / devicePixelRatioF();
    QFont font = p.font();
    font.setPixelSize(static_cast<int>(std::clamp(size / (f.channels == 3 ? 4.2 : 3.6), 8.0, 16.0)));
    p.setFont(font);
    std::vector<uint16_t> row(static_cast<size_t>(right - left) * f.channels);
    for (int y = top; y < bottom; ++y) {
        unpackRow(*frame, y, left, right - left, row.data());
        for (int x = left; x < right; ++x) {
            const uint16_t* v = row.data() + static_cast<size_t>(x - left) * f.channels;
            const QRectF cell(view.toWidget(QPointF(x, y)), QSizeF(size, size));
            const QString text = f.channels == 1 ? QString::number(v[0]) : QStringLiteral("%1\n%2\n%3").arg(v[f.redX]).arg(v[1]).arg(v[2 - f.redX]);
            // Mit Schatten statt Farbwechsel, das bleibt auf jedem Untergrund lesbar.
            p.setPen(QColor(0, 0, 0, 200));
            p.drawText(cell.translated(1, 1), Qt::AlignCenter, text);
            p.setPen(Qt::white);
            p.drawText(cell, Qt::AlignCenter, text);
        }
    }
}
