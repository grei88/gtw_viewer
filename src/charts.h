/**
 * @file charts.h
 * @brief Histogramm und Profile zeichnen.
 */
#pragma once

#include "analyzer.h"
#include "imageview.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

/// @brief Diagramm des Histogramms. Schwarz- und Weißpunkt der Anzeige lassen sich darin ziehen.
class HistogramChart : public QWidget {
    Q_OBJECT

public:
    explicit HistogramChart(QWidget* parent = nullptr);
    /// @brief Neue Daten. @param h Das Histogramm
    void setHistogram(const Histogram& h);
    /// @brief Häufigkeiten logarithmisch. @param on Ein oder aus
    void setLogarithmic(bool on);
    /// @brief Kontrast der Anzeige. @param tone Einstellungen
    void setTone(const Tone& tone);
    QSize sizeHint() const override { return {320, 220}; }
    QSize minimumSizeHint() const override { return {200, 140}; }

signals:
    /// @brief Der Benutzer hat Schwarz- oder Weißpunkt gezogen. @param black Schwarzpunkt @param white Weißpunkt, beide 0 bis 1
    void rangeDragged(double black, double white);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QRectF plot() const;
    int handleAt(double x) const;

    Histogram data;            ///< Das Histogramm
    bool logarithmic = false;  ///< Logarithmische Häufigkeiten
    Tone tone;                 ///< Kontrast der Anzeige
    int dragged = 0;           ///< 1: Schwarzpunkt, 2: Weißpunkt
    double hover = -1;         ///< Mausposition oder -1
};

/// @brief Histogramm mit Bedienung, Kennzahlen und den Einstellungen der Anzeige.
class HistogramPanel : public QWidget {
    Q_OBJECT

public:
    /// @brief Baut die Bedienelemente auf. @param view Anzeige, deren Kontrast eingestellt wird
    explicit HistogramPanel(ImageView& view, QWidget* parent = nullptr);
    /// @brief Neue Daten. @param h Das Histogramm
    void setHistogram(const Histogram& h);
    /// @brief Ob nur der sichtbare Bereich zählt. @return true für den sichtbaren Bereich
    bool visibleOnly() const;

signals:
    /// @brief Sichtbarkeit oder Bereich geändert.
    void requestChanged();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void apply();
    void stretch();

    ImageView& view;          ///< Bildanzeige
    Tone tone;                ///< Aktuelle Einstellungen
    Histogram latest;         ///< Letztes Histogramm
    HistogramChart* chart;    ///< Das Diagramm
    QLabel* stats;            ///< Kennzahlen
    QLabel* note;             ///< Hinweis, wenn nicht alles gezählt wurde
    QComboBox* area;          ///< Ganzes Bild oder sichtbarer Bereich
    QCheckBox* logarithmic;   ///< Logarithmisch
    QCheckBox* continuous;    ///< Kontrast laufend anpassen
    QDoubleSpinBox* gamma;    ///< Gamma
    QComboBox* colors;        ///< Falschfarben
    QCheckBox* clipping;      ///< Über- und Unterbelichtung markieren
};

/// @brief Profil am Rand des Bilds, passend zu dessen Zoom und Lage.
class ProfileView : public QWidget {
    Q_OBJECT

public:
    /// @brief Baut das Diagramm auf. @param view Bildanzeige @param orientation Horizontal: unter dem Bild, Vertical: daneben
    ProfileView(const ImageView& view, Qt::Orientation orientation, QWidget* parent = nullptr);
    /// @brief Neue Daten. @param p Das Profil @param position Zeile oder Spalte
    void setProfile(const Profile& p, int position);
    /// @brief Wertebereich an die Daten anpassen statt 0 bis Höchstwert. @param on Ein oder aus
    void setAutoRange(bool on);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    const ImageView& view;        ///< Bildanzeige
    Qt::Orientation orientation;  ///< Lage
    Profile data;                 ///< Das Profil
    int position = 0;             ///< Zeile oder Spalte
    bool autoRange = false;       ///< Wertebereich anpassen
    double hover = -1;            ///< Mausposition entlang des Bilds oder -1
};

/// @brief Zeigt bei starker Vergrößerung die Pixelwerte, liegt über dem Bild.
class ImageOverlay : public QWidget {
    Q_OBJECT

public:
    /// @brief Legt sich über die Anzeige. @param view Die Anzeige
    explicit ImageOverlay(ImageView& view);

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    ImageView& view;  ///< Bildanzeige
};
