/**
 * @file imageview.h
 * @brief Zeigt ein Bild beliebiger Größe mit Zoom und Verschieben.
 */
#pragma once

#include "colormap.h"
#include "excerpt.h"

#include <QRhiWidget>
#include <rhi/qrhi.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

/**
 * @brief Bildanzeige.
 *
 * Ein eigener Thread holt aus dem neuesten Bild den sichtbaren Teil in passender Größe, nur der geht an die GPU. Bilder, für
 * die keine Zeit ist, werden übersprungen. Koordinaten sind Bildpixel, der Zoom zählt echte Bildschirmpixel.
 */
class ImageView : public QRhiWidget {
    Q_OBJECT

public:
    /// @brief Zeiten eines angezeigten Bilds in Millisekunden.
    struct Timing {
        double excerpt;  ///< Ausschnitt berechnen (im eigenen Thread)
        double upload;   ///< Vorbereiten des Hochladens (im Thread der Oberfläche)
    };

    explicit ImageView(QWidget* parent = nullptr);
    ~ImageView() override;

    /// @brief Neues Bild, aus jedem Thread. @param frame Das Bild oder nullptr zum Leeren. Nicht darstellbare werden ignoriert
    void setFrame(FramePtr frame);
    /// @brief Das neueste Bild. @return Das Bild oder nullptr
    FramePtr frame() const;

    /// @brief Zeigt einen Bereich, auch über den Bildrand hinaus. @param area Bereich in Bildpixeln
    void showArea(const QRectF& area);
    /// @brief Lage eines Bildpunkts im Widget. @param image Bildkoordinate @return Koordinate im Widget
    QPointF toWidget(QPointF image) const;
    /// @brief Gegenstück zu toWidget(). @param widget Koordinate im Widget @return Bildkoordinate
    QPointF toImage(QPointF widget) const;
    /// @brief Ganzes Bild zeigen, auch nach Größenänderungen.
    void fit();
    /// @brief Zoom ändern. @param zoom Bildschirmpixel je Bildpixel @param anchor Punkt im Widget, der stehen bleibt
    void setZoom(double zoom, QPointF anchor);
    /// @brief Aktueller Zoom. @return Bildschirmpixel je Bildpixel
    double zoom() const;
    /// @brief Verschiebt das Bild. @param delta Weg in Koordinaten des Widgets
    void pan(QPointF delta);
    /// @brief Glätten statt harter Pixel. @param on Ein oder aus
    void setSmooth(bool on);
    /// @brief Kontrast und Farben der Anzeige. @param tone Die Einstellungen
    void setTone(const Tone& tone);
    /// @brief Kontrast und Farben. @return Die Einstellungen
    const Tone& currentTone() const { return tone; }
    /// @brief Fadenkreuz. @param on Zeigen @param pixel Lage in Bildpixeln @param average Breite der gemittelten Streifen
    void setCross(bool on, QPoint pixel, int average);
    /// @brief Sichtbarer Bereich. @return In Bildpixeln, auf das Bild begrenzt
    QRect visibleArea() const;
    /// @brief Obergrenze für die Anzeige. @param fps Bilder je Sekunde, 0 ohne Grenze, negativ: 30 für Bilder ab 50 MP, sonst ohne
    void setMaxRate(double fps);

    /// @brief Zahl der angezeigten Bilder. @return Anzahl seit dem Start
    uint64_t shownFrames() const { return shownCount; }
    /// @brief Zeiten seit dem letzten Aufruf. @return Je angezeigtem Ausschnitt ein Eintrag, höchstens 10000
    std::vector<Timing> takeTimings() { return std::exchange(timings, {}); }

signals:
    /// @brief Zoom oder Lage geändert.
    void viewChanged();
    /// @brief Die Maus steht auf einem Bildpixel. @param pixel Das Pixel, außerhalb des Bilds (-1, -1)
    void cursorMoved(QPoint pixel);
    /// @brief Klick ohne Ziehen auf ein Bildpixel. @param pixel Das Pixel
    void clicked(QPoint pixel);
    /// @brief Ein neues Bild ist zu sehen.
    void imageShown();

protected:
    void initialize(QRhiCommandBuffer* cb) override;
    void render(QRhiCommandBuffer* cb) override;
    void releaseResources() override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    /// @brief Sichtbarer Bereich.
    struct View {
        double x = 0;         ///< Bildkoordinate am linken Rand
        double y = 0;         ///< Bildkoordinate am oberen Rand
        double zoom = 1;      ///< Bildschirmpixel je Bildpixel
        bool fitting = true;  ///< Ganzes Bild einpassen
        int width = 1;        ///< Breite des Fensters in Bildschirmpixeln
        int height = 1;       ///< Höhe des Fensters in Bildschirmpixeln
    };

    void work();
    void applyFit();
    QPoint pixelAt(QPointF widget) const;
    void changed();

    using Clock = std::chrono::steady_clock;

    mutable std::mutex mutex;           ///< Schützt alles bis ready
    std::condition_variable wake;       ///< Arbeit für den Thread
    FramePtr latest;                    ///< Neuestes Bild
    View view;                          ///< Sichtbarer Bereich
    bool newFrame = false;              ///< latest ist noch nicht berechnet
    bool newView = false;               ///< view ist noch nicht berechnet
    bool quit = false;                  ///< Thread beenden
    double maxRate = -1;                ///< Siehe setMaxRate()
    QRect covered;                      ///< Bildbereich des letzten Ausschnitts, right und bottom ausschließlich
    int coveredBinning = 1;             ///< Seine Verkleinerung
    std::vector<uint8_t> spare;         ///< Speicher zum Wiederverwenden
    Excerpt ready;                      ///< Fertig berechnet, noch nicht hochgeladen
    double readyMs = 0;                 ///< Rechenzeit dazu
    bool readyIsNew = false;            ///< ready stammt aus einem neuen Bild
    bool isReady = false;               ///< ready ist gültig

    Excerpt shown;                      ///< Liegt auf der GPU
    uint64_t shownCount = 0;            ///< Angezeigte Bilder
    std::vector<Timing> timings;        ///< Messwerte
    bool smooth = false;                ///< Glätten
    Tone tone;                          ///< Kontrast und Farben
    bool crossOn = false;               ///< Fadenkreuz zeigen
    QPoint crossPixel;                  ///< Lage des Fadenkreuzes
    int crossAverage = 1;               ///< Breite der gemittelten Streifen
    QPointF pressed;                    ///< Mausposition beim Drücken
    bool moved = false;                 ///< Seitdem gezogen
    QPointF dragged;                    ///< Letzte Mausposition beim Verschieben

    QRhi* device = nullptr;                                ///< Zu welchem QRhi die folgenden Objekte gehören
    std::unique_ptr<QRhiBuffer> params;                    ///< Werte für den Shader
    std::unique_ptr<QRhiTexture> texture;                  ///< Der Ausschnitt
    std::unique_ptr<QRhiSampler> sampler;                  ///< Zugriff auf die Textur
    std::unique_ptr<QRhiShaderResourceBindings> bindings;  ///< Verbindet beides mit dem Shader
    std::unique_ptr<QRhiGraphicsPipeline> pipeline;        ///< Zeichenvorgang

    ThreadPool pool;     ///< Rechnet die Ausschnitte
    std::thread thread;  ///< Führt work() aus
};
