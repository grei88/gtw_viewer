/**
 * @file roieditor.h
 * @brief Bildausschnitt grafisch einstellen: im Bild und auf einer Miniatur des Sensors.
 */
#pragma once

#include "frame.h"
#include "roi.h"

#include <QImage>
#include <QObject>
#include <QWidget>

class ImageView;

/// @brief Gemeinsamer Zustand von Bild, Miniatur und Zahlenfeldern.
class RoiModel : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    /// @brief Stand der Kamera. @param limits Grenzen, ungültig ohne Kamera @param roi Eingestellter Ausschnitt
    void setCamera(const RoiLimits& limits, const Roi& roi);
    /// @brief Entwurf ändern. @param roi Der neue Entwurf, wird gerundet
    void setDraft(const Roi& roi);
    /// @brief Entwurf verwerfen.
    void reset() { setDraft(applied); }
    /**
     * @brief Aktualisiert den Hintergrund der Miniatur.
     *
     * Ein Bild des ganzen Sensors ersetzt ihn, ein Bild des Ausschnitts wird an seiner Stelle eingetragen, sofern es schon einen
     * Hintergrund gibt. Liest nur einzelne Pixel, darf also im Thread der Oberfläche laufen.
     * @param frame Das Bild, muss zum eingestellten Ausschnitt passen, sonst wird es ignoriert
     */
    void rememberSensor(const FramePtr& frame);
    /// @brief Rahmen im Bild auch ohne Änderung zeigen. @param on Ein oder aus
    void setEditing(bool on);

    /// @brief Grenzen. @return Die Grenzen
    const RoiLimits& limits() const { return range; }
    /// @brief Ausschnitt der Kamera. @return Der Ausschnitt
    const Roi& current() const { return applied; }
    /// @brief Entwurf. @return Der Entwurf, ohne Änderung gleich current()
    const Roi& draft() const { return wanted; }
    /// @brief Ob es etwas zu übernehmen gibt. @return true bei einem geänderten Entwurf
    bool isModified() const { return range.valid() && !(wanted == applied); }
    /// @brief Ob der Rahmen im Bild sichtbar ist. @return true beim Bearbeiten
    bool isEditing() const { return range.valid() && (editing || isModified()); }
    /// @brief Verkleinertes Bild des ganzen Sensors. @return Das Bild, eventuell leer
    const QImage& sensorImage() const { return background; }

signals:
    /// @brief Etwas hat sich geändert.
    void changed();

private:
    RoiLimits range;       ///< Grenzen
    Roi applied;           ///< Ausschnitt der Kamera
    Roi wanted;            ///< Entwurf
    QImage background;     ///< Ganzer Sensor
    bool editing = false;  ///< Rahmen zeigen
};

/// @brief Zeichnet den Entwurf mit Anfassern und lässt ihn ziehen. Die Lage auf dem Bildschirm bestimmt die abgeleitete Klasse.
class RoiCanvas : public QWidget {
    Q_OBJECT

public:
    /// @brief Verbindet sich mit dem Zustand. @param model Der Zustand
    RoiCanvas(RoiModel& model, QWidget* parent);

protected:
    /// @brief Umrechnung in das Widget. @param sensor Sensorkoordinate @return Koordinate im Widget
    virtual QPointF toScreen(QPointF sensor) const = 0;
    /// @brief Sensorpixel je Pixel des Widgets. @return Der Faktor
    virtual double sensorPerPixel() const = 0;
    /// @brief Rechteck im Widget. @param r Ausschnitt @return Das Rechteck
    QRectF onScreen(const Roi& r) const;
    /// @brief Zeichnet Rahmen, Anfasser und Größe. @param painter Zeichner
    void drawDraft(QPainter& painter) const;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

    RoiModel& model;  ///< Gemeinsamer Zustand

private:
    int edgesAt(QPointF pos) const;

    int dragging = 0;    ///< Seiten, die gerade gezogen werden
    QPointF dragStart;   ///< Mausposition zu Beginn
    Roi before;          ///< Entwurf zu Beginn
};

/// @brief Rahmen über der Bildanzeige.
class RoiOverlay : public RoiCanvas {
    Q_OBJECT

public:
    /// @brief Legt sich über die Anzeige. @param model Der Zustand @param view Die Anzeige
    RoiOverlay(RoiModel& model, ImageView& view);

protected:
    QPointF toScreen(QPointF sensor) const override;
    double sensorPerPixel() const override;
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    ImageView& view;  ///< Bildanzeige
};

/// @brief Miniatur des ganzen Sensors.
class SensorMap : public RoiCanvas {
    Q_OBJECT

public:
    /// @brief Baut die Miniatur auf. @param model Der Zustand
    explicit SensorMap(RoiModel& model, QWidget* parent = nullptr);
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override { return {260, heightForWidth(260)}; }

protected:
    QPointF toScreen(QPointF sensor) const override;
    double sensorPerPixel() const override;
    void paintEvent(QPaintEvent* event) override;
};
