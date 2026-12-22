/**
 * @file mainwindow.h
 * @brief Hauptfenster.
 */
#pragma once

#include "discovery.h"
#include "session.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QPoint>

#include <atomic>
#include <memory>

class ImageView;
class QAction;
class QGridLayout;
class QLabel;
class CameraControl;
class Analyzer;
class FeaturePanel;
class HistogramPanel;
class PlaybackBar;
class ProfileView;
class RecordPanel;
class QSpinBox;
class QuickPanel;

/// @brief Hauptfenster mit Bild, Werkzeugleiste und Statuszeile.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow();
    ~MainWindow() override;

    /// @brief Öffnet den Suchdialog.
    void search();
    /// @brief Öffnet eine Kamera. Gehört sie zu einem anderen Producer als die bisherige, startet das Programm dafür neu.
    /// @param camera Die Kamera
    void openCamera(const FoundCamera& camera);
    /// @brief Öffnet die zuletzt verwendete Kamera.
    void openLast();
    /// @brief Sucht und öffnet die erste passende Kamera. @param selector Auswahl wie bei gtw::matches()
    void openMatching(const QString& selector);
    /// @brief Spielt eine Sequenz ab. @param path Datei (.gtwseq)
    void openSequence(const QString& path);
    /// @brief Zeigt Bilder einer beliebigen Quelle. @param factory Öffnet die Quelle @param title Bezeichnung für den Fenstertitel
    /// @param file Pfad, wenn es eine Sequenz ist
    void openSource(Session::Factory factory, const QString& title, const QString& file = {});

    /// @brief Die Bildanzeige. @return Das Widget
    ImageView* imageView() const { return view; }
    /// @brief Empfangene Bilder. @return Anzahl seit dem Programmstart
    uint64_t receivedFrames() const { return received; }
    /// @brief Verlorene Bilder laut Bildnummern. @return Anzahl seit dem Öffnen
    uint64_t lostFrames() const { return lost; }

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void closeSession(std::function<void()> then);
    void receive(FramePtr frame);
    void setControl(CameraControl* control);
    void setRunning(bool on);
    void showProblem(const QString& title, const QString& text);
    void showBanner(const QString& text);
    void showNote(const QString& text, bool failed);
    void saveLayout() const;
    void buildProfiles(QGridLayout* grid);
    void updateRequest();
    void updateStatus();
    void updatePixel();

    ImageView* view;                          ///< Bildanzeige
    QuickPanel* quick;                        ///< Schnellzugriff
    FeaturePanel* features;                   ///< Alle Features
    Analyzer* analyzer;                       ///< Rechnet Histogramm und Profile
    HistogramPanel* histogram;                ///< Histogramm und Kontrast
    ProfileView* rowView;                     ///< Horizontales Profil
    ProfileView* columnView;                  ///< Vertikales Profil
    QWidget* profileCorner;                   ///< Einstellungen der Profile
    QSpinBox* profileAverage;                 ///< Zeilen oder Spalten zum Mitteln
    QAction* profileAction;                   ///< Profile zeigen
    QPoint profileCross{-1, -1};              ///< Lage der Profile, negativ: Bildmitte
    RecordPanel* record;                      ///< Speichern und Aufzeichnen
    PlaybackBar* playback;                    ///< Wiedergabe unter dem Bild
    QString sequence;                         ///< Abgespielte Sequenz oder leer
    QLabel* banner;                           ///< Hinweis über dem Bild, zum Beispiel bei verlorener Verbindung
    QAction* runAction;                       ///< Start und Stop
    QAction* lastAction;                      ///< Letzte Kamera
    QLabel* rates;                            ///< Raten und Verluste
    QLabel* pixel;                            ///< Wert unter der Maus
    QLabel* zoomLabel;                        ///< Zoom
    QPoint cursor{-1, -1};                    ///< Pixel unter der Maus
    std::atomic<uint64_t> received{0};        ///< Empfangene Bilder
    std::atomic<uint64_t> receivedBytes{0};   ///< Empfangene Byte
    std::atomic<uint64_t> lost{0};            ///< Verlorene Bilder
    std::atomic<uint64_t> incomplete{0};      ///< Unvollständige Bilder
    std::atomic<bool> playing{false};         ///< Bilder kommen aus einer Sequenz
    std::atomic<uint32_t> unknownFormat{0};   ///< Nicht darstellbares Pixelformat oder 0
    uint64_t lastReceived = 0;                ///< Stand bei der letzten Anzeige
    uint64_t lastBytes = 0;                   ///< Stand bei der letzten Anzeige
    uint64_t lastShown = 0;                   ///< Stand bei der letzten Anzeige
    QElapsedTimer sinceStatus;                ///< Zeit seit der letzten Anzeige
    bool running = false;                     ///< Die Aufnahme läuft
    bool reconnecting = false;                ///< Verbindung verloren
    bool quitting = false;                    ///< Fenster schließt, sobald die Kamera zu ist
    FoundCamera camera;                       ///< Offene Kamera, leer bei anderen Quellen
    QString loadedProducer;                   ///< In diesem Prozess geladene .cti
    std::unique_ptr<Session> session;         ///< Offene Quelle
};
