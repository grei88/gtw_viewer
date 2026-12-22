/**
 * @file analyzer.h
 * @brief Rechnet Histogramm und Profile im Hintergrund.
 */
#pragma once

#include "analysis.h"

#include <QObject>
#include <QPoint>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

/// @brief Was gerechnet werden soll.
struct AnalysisRequest {
    bool histogram = false;  ///< Histogramm
    bool profiles = false;   ///< Beide Profile
    bool whole = true;       ///< Histogramm über das ganze Bild statt area
    PixelRect area;          ///< Bereich für das Histogramm
    QPoint cross{-1, -1};    ///< Lage der Profile, negativ: Bildmitte
    int average = 1;         ///< Zeilen oder Spalten, über die gemittelt wird
};

/// @brief Ergebnis zu einem Bild.
struct AnalysisResult {
    Histogram histogram;  ///< Ohne Kanäle, wenn nicht verlangt
    Profile row;          ///< Waagrechtes Profil
    Profile column;       ///< Senkrechtes Profil
    QPoint cross;         ///< Tatsächliche Lage der Profile
};

/**
 * @brief Rechnet mit dem jeweils neuesten Bild, höchstens zehnmal je Sekunde.
 *
 * Bei laufender Aufnahme und mehr als 20 MP zählt das Histogramm nur einen Teil der Zeilen. Kommt eine Weile kein neues
 * Bild, wird vollständig nachgezählt.
 */
class Analyzer : public QObject {
    Q_OBJECT

public:
    explicit Analyzer(QObject* parent = nullptr);
    ~Analyzer() override;

    /// @brief Neues Bild, aus jedem Thread. @param frame Das Bild oder nullptr
    void setFrame(FramePtr frame);
    /// @brief Ändert, was gerechnet wird. @param request Der Auftrag
    void setRequest(const AnalysisRequest& request);

signals:
    /// @brief Neues Ergebnis. @param result Das Ergebnis
    void ready(std::shared_ptr<const AnalysisResult> result);

private:
    void work();

    std::mutex mutex;              ///< Schützt alles bis quit
    std::condition_variable wake;  ///< Neue Arbeit oder Ende
    FramePtr latest;               ///< Neuestes Bild
    AnalysisRequest request;       ///< Auftrag
    bool newFrame = false;         ///< latest ist noch nicht gerechnet
    bool newRequest = false;       ///< request ist noch nicht gerechnet
    bool quit = false;             ///< Thread beenden
    ThreadPool pool{4};            ///< Weniger Threads als die Anzeige, die geht vor
    std::thread thread;            ///< Führt work() aus
};
