/**
 * @file quickpanel.h
 * @brief Schnellzugriff: die wichtigsten Einstellungen der Kamera.
 */
#pragma once

#include "cameracontrol.h"
#include "roieditor.h"

#include <QScrollArea>
#include <QTimer>

#include <functional>
#include <optional>

class ImageView;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSpinBox;
class ValueControl;

/// @brief Belichtung, Bildrate, Verstärkung, Trigger, Pixelformat und Bildausschnitt. Was die Kamera nicht hat, fehlt.
class QuickPanel : public QScrollArea {
    Q_OBJECT

public:
    /// @brief Baut die Bedienelemente auf. @param view Bildanzeige, bekommt den Rahmen für den Bildausschnitt
    explicit QuickPanel(ImageView& view, QWidget* parent = nullptr);

    /// @brief Verbindet sich mit einer Kamera. @param control Die Steuerung oder nullptr
    void setControl(CameraControl* control);
    /// @brief Gemessene Bildrate, steht neben der eingestellten. @param fps Bilder je Sekunde
    void setMeasuredRate(double fps);
    /// @brief Ob die Aufnahme läuft. Nur dann lässt sich die Miniatur des Sensors neu aufnehmen. @param on Läuft
    void setRunning(bool on);
    /// @brief Fragt, ob gerade aufgezeichnet wird. Dann bleibt der Ausschnitt unangetastet. @param check Die Abfrage
    void setRecordingCheck(std::function<bool()> check) { recording = std::move(check); }

private:
    QWidget* buildTrigger();
    QWidget* buildRoi();
    void show(const CameraState& state);
    void showRoi();
    void applyRoi();
    void editRoi(bool on);
    void refreshPreview();
    void finishPreview(bool received);
    void showPreviewButton();
    void send(Role role, const QVariant& value);

    ImageView& view;                   ///< Bildanzeige
    CameraControl* control = nullptr;  ///< Steuerung der offenen Kamera
    QTimer refreshTimer;               ///< Liest regelmäßig neu, zum Beispiel wegen Automatiken
    QTimer triggerTimer;               ///< Zyklischer Softwaretrigger
    RoiModel roi;                      ///< Bildausschnitt
    bool running = false;              ///< Aufnahme läuft
    std::function<bool()> recording;   ///< Wird gerade aufgezeichnet
    std::optional<Roi> previewReturn;  ///< Ausschnitt, zu dem die Neuaufnahme der Miniatur zurückkehrt
    std::optional<Roi> previewDraft;   ///< Entwurf, der danach wiederhergestellt wird
    bool previewWaiting = false;       ///< Wartet auf ein Bild des ganzen Sensors
    QTimer previewTimer;               ///< Bricht die Neuaufnahme ohne Bild ab

    QWidget* content;                  ///< Alles unter der Meldung
    QLabel* message;                   ///< Letzter Fehler
    ValueControl* exposure;            ///< Belichtungszeit
    ValueControl* rate;                ///< Bildrate
    QCheckBox* rateEnable;             ///< Bildrate einstellbar
    ValueControl* gain;                ///< Verstärkung
    QComboBox* gainSelector;           ///< Welche Verstärkung
    QWidget* formatRow;                ///< Pixelformat mit Beschriftung
    QComboBox* format;                 ///< Pixelformat
    QGroupBox* triggerBox;             ///< Trigger, das Häkchen schaltet ihn ein
    QComboBox* triggerSelector;        ///< Was ausgelöst wird
    QComboBox* triggerSource;          ///< Quelle
    QComboBox* triggerActivation;      ///< Flanke
    QPushButton* triggerButton;        ///< Softwaretrigger
    QCheckBox* triggerCyclic;          ///< Zyklisch auslösen
    QSpinBox* triggerInterval;         ///< Abstand
    QGroupBox* roiBox;                 ///< Bildausschnitt
    QSpinBox* roiNumbers[4];           ///< X, Y, Breite, Höhe
    QPushButton* roiEdit;              ///< Rahmen im Bild
    QPushButton* roiRefresh;           ///< Miniatur neu aufnehmen
    QPushButton* roiApply;             ///< Übernehmen
    QPushButton* roiReset;             ///< Verwerfen
};
