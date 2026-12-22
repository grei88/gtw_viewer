/**
 * @file recordpanel.h
 * @brief Bilder speichern, Sequenzen und Videos aufzeichnen, Wiedergabe.
 */
#pragma once

#include "cameracontrol.h"
#include "playback.h"
#include "recorder.h"
#include "videowriter.h"

#include <QTimer>
#include <QWidget>

#include <thread>

class ImageView;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;

/// @brief Leiste unter dem Bild zum Abspielen einer Sequenz.
class PlaybackBar : public QWidget {
    Q_OBJECT

public:
    explicit PlaybackBar(QWidget* parent = nullptr);
    /// @brief Verbindet sich mit einer Wiedergabe. @param control Steuerung oder nullptr, dann verschwindet die Leiste
    void setControl(std::shared_ptr<PlaybackControl> control);

private:
    void refresh();

    std::shared_ptr<PlaybackControl> control;  ///< Steuerung
    QTimer timer;                              ///< Holt den Stand
    QPushButton* play;                         ///< Wiedergabe oder Pause
    QSlider* slider;                           ///< Position
    QLabel* label;                             ///< "12 / 340"
    QDoubleSpinBox* rate;                      ///< Bilder je Sekunde
    QCheckBox* loop;                           ///< Endlos
};

/// @brief Alles zum Speichern.
class RecordPanel : public QWidget {
    Q_OBJECT

public:
    /// @brief Baut die Bedienelemente auf. @param view Bildanzeige
    explicit RecordPanel(ImageView& view, QWidget* parent = nullptr);
    /// @brief Bricht Laufendes ab und wartet auf das Schreiben.
    ~RecordPanel() override;

    /// @brief Neue Bildquelle. @param session Sitzung oder nullptr @param name Bezeichnung für Dateinamen
    /// @param sequence Pfad, wenn eine Sequenz abgespielt wird, sonst leer
    void setSource(Session* session, const QString& name, const QString& sequence);
    /// @brief Neues Bild, aus jedem Thread. @param frame Das Bild
    void offer(const FramePtr& frame);
    /// @brief Gemessene Raten der Quelle. @param fps Bilder je Sekunde @param bytesPerSecond Byte je Sekunde
    void setRates(double fps, double bytesPerSecond);
    /// @brief Beendet eine Aufzeichnung. Wartende Bilder werden noch geschrieben.
    void stop();
    /// @brief Speichert das angezeigte Bild in dem eingestellten Format.
    void saveImage();
    /// @brief Startet oder beendet die Aufzeichnung.
    void toggle();
    /// @brief Ob gerade aufgezeichnet oder geschrieben wird. @return true bis alles in der Datei steht
    bool isActive() const { return preparing || recorder != nullptr; }

signals:
    /// @brief Ein Bild wurde gespeichert oder nicht. @param text Meldung @param failed Es war ein Fehler
    void message(QString text, bool failed);

private:
    struct Settings {
        int format = 0;
        QString path;
        RecordLimits limits;
        VideoOptions video;
    };
    QWidget* buildImage();
    QWidget* buildRecording();
    Settings settings() const;
    WriterFactory writer(const Settings& s, const QString& description) const;
    QString newPath(const QString& ending) const;
    void begin(const Settings& s, const QString& description, int buffers);
    void done(const QString& error);
    void refresh();
    void showFormat();
    void report(const QString& text, bool failed);
    void testDisk();

    ImageView& view;                      ///< Bildanzeige
    Session* session = nullptr;           ///< Sitzung der offenen Quelle
    QString name = "image";               ///< Für Dateinamen
    QString sequence;                     ///< Abgespielte Sequenz oder leer
    double fps = 0;                       ///< Gemessene Bildrate
    double rate = 0;                      ///< Gemessene Datenrate
    bool preparing = false;               ///< Buffer werden angelegt
    bool enlarged = false;                ///< Die Quelle hat mehr Buffer als sonst
    std::mutex mutex;                     ///< Schützt recorder gegen offer()
    std::shared_ptr<Recorder> recorder;   ///< Laufende Aufzeichnung
    QString target;                       ///< Datei der laufenden Aufzeichnung
    std::jthread exporter;                ///< Liest beim Export die Sequenz
    std::jthread diskTest;                ///< Misst das Laufwerk
    QTimer timer;                         ///< Aktualisiert die Anzeige

    QLineEdit* folder;         ///< Zielordner
    QComboBox* imageFormat;    ///< Format für Einzelbilder
    QPushButton* saveButton;   ///< Einzelbild
    QFormLayout* form;         ///< Einstellungen der Aufzeichnung
    QComboBox* format;         ///< Sequenz, TIFF, Video
    QComboBox* limit;          ///< Von Hand, Bilder, Sekunden
    QSpinBox* limitValue;      ///< Grenze dazu
    QSpinBox* every;           ///< Jedes wievielte Bild
    QDoubleSpinBox* memory;    ///< Puffer in GB
    QDoubleSpinBox* videoRate; ///< Bildrate des Videos
    QComboBox* videoWidth;     ///< Größte Breite
    QComboBox* videoQuality;   ///< Qualität
    QCheckBox* videoVisible;   ///< Nur der sichtbare Bereich
    QPushButton* recordButton; ///< Start und Stop
    QPushButton* diskButton;   ///< Laufwerk messen
    QProgressBar* queue;       ///< Füllung der Warteschlange
    QLabel* status;            ///< Stand und Ergebnis
    QLabel* space;             ///< Freier Platz
};
