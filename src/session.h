/**
 * @file session.h
 * @brief Steuert eine Bildquelle aus dem Thread der Oberfläche, ohne ihn zu blockieren.
 */
#pragma once

#include "frame.h"

#include <QObject>
#include <QThread>

#include <atomic>
#include <functional>
#include <memory>

/**
 * @brief Eine geöffnete Bildquelle.
 *
 * Öffnen, Start, Stop und Schließen laufen der Reihe nach in einem eigenen Thread, das Ergebnis kommt als Signal. Geht die
 * Verbindung verloren, schließt die Sitzung die Quelle und öffnet sie so lange neu, bis es klappt.
 */
class Session : public QObject {
    Q_OBJECT

public:
    /// @brief Öffnet die Quelle, läuft im Thread der Sitzung. Fehler sind Ausnahmen.
    using Factory = std::function<std::unique_ptr<FrameSource>()>;

    /// @brief Startet den Thread. @param factory Öffnet die Quelle @param sink Empfänger der Bilder
    Session(Factory factory, FrameSink sink, QObject* parent = nullptr);
    /// @brief Stoppt, schließt und wartet darauf. Danach kommen keine Bilder mehr.
    ~Session() override;

    /// @brief Öffnet und startet die Aufnahme. Danach kommt opened() oder failed().
    void open();
    /// @brief Startet die Aufnahme.
    void start();
    /// @brief Stoppt die Aufnahme.
    void stop();
    /// @brief Schließt die Quelle, ohne zu warten. Danach kommt closed(), sonst nichts mehr.
    void close();
    /// @brief Führt etwas im Thread der Sitzung aus, eine Ausnahme daraus kommt als failed(). @param action Bekommt die Quelle, nullptr wenn sie nicht offen ist
    void run(std::function<void(FrameSource*)> action);
    /// @brief Hält die Aufnahme an, falls sie läuft, und startet sie danach wieder, auch nach einer Ausnahme. Nur innerhalb von run().
    /// @param action Wird dazwischen ausgeführt
    void whilePaused(const std::function<void()>& action);
    /// @brief Verbindet neu, wenn die Quelle nicht mehr antwortet. Nur innerhalb von run(), die Quelle kann danach geschlossen sein.
    void checkConnection();
    /// @brief Läuft im Thread der Sitzung nach jedem Öffnen, bevor die Aufnahme startet. Vor open() setzen.
    /// @param action Bekommt die Quelle und ob es eine Neuverbindung ist
    void setPrepareAction(std::function<void(FrameSource&, bool again)> action) { prepareAction = std::move(action); }
    /// @brief Abstand der Versuche beim Neuverbinden. @param ms Millisekunden
    void setRetryInterval(int ms) { retryMs = ms; }

signals:
    /// @brief Die Quelle ist offen.
    void opened();
    /// @brief Öffnen hat nicht geklappt, die Sitzung ist unbrauchbar. @param text Grund
    void openFailed(QString text);
    /// @brief Start oder Stop. @param running Ob die Aufnahme läuft
    void runningChanged(bool running);
    /// @brief Start oder Stop hat nicht geklappt. @param text Grund
    void failed(QString text);
    /// @brief Verbindung verloren, es wird neu verbunden. @param text Grund
    void connectionLost(QString text);
    /// @brief Wieder verbunden.
    void reconnected();
    /// @brief Nach close(): Die Quelle ist zu.
    void closed();

private:
    void post(std::function<void()> action);
    void startNow();
    void stopNow();
    void lose(const QString& text);
    void prepare(bool again);
    void retry();

    Factory factory;                      ///< Öffnet die Quelle
    FrameSink sink;                       ///< Empfänger
    std::function<void(FrameSource&, bool)> prepareAction;  ///< Siehe setPrepareAction()
    QThread thread;                       ///< Thread der Sitzung
    QObject* worker;                      ///< Objekt in diesem Thread, nimmt Aufträge an
    std::unique_ptr<FrameSource> source;  ///< Nur im Thread der Sitzung
    bool wanted = false;                  ///< Aufnahme soll laufen, nur im Thread der Sitzung
    bool lost = false;                    ///< Es wird neu verbunden, nur im Thread der Sitzung
    std::atomic<bool> closing{false};     ///< Keine neuen Aufträge mehr ausführen
    std::atomic<int> retryMs{2000};       ///< Abstand der Versuche
};
