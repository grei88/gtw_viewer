/**
 * @file discovery.h
 * @brief Kamerasuche, je Producer in einem eigenen Prozess.
 */
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimer>

#include <gtw.hpp>

#include <vector>

/// @brief Eine Kamera über einen bestimmten Producer.
struct CameraRoute {
    gtw::CameraInfo info;  ///< Angaben zum Öffnen, Texte in UTF-8

    /// @brief Zum Speichern. @return JSON
    QJsonObject toJson() const;
    /// @brief Gegenstück zu toJson(). @param json Das JSON @return Der Weg, bei unvollständigen Angaben ohne ID
    static CameraRoute fromJson(const QJsonObject& json);
    /// @brief Dateiname des Producers. @return Zum Beispiel "sv_gev_tl_x64.cti"
    QString producerName() const;
};

/// @brief Eine Kamera mit allen Producern, die sie finden.
struct FoundCamera {
    std::vector<CameraRoute> routes;  ///< Mindestens einer, in der Reihenfolge der Producer
    size_t selected = 0;              ///< Gewählter Producer
};

/// @brief Fasst Kameras zusammen, die von mehreren Producern gefunden wurden (gleiches Modell, gleiche Seriennummer).
/// @param routes Alle Funde @return Die Kameras in der Reihenfolge des ersten Funds
std::vector<FoundCamera> groupCameras(const std::vector<CameraRoute>& routes);

/// @brief Ein Producer und das Ergebnis seiner Suche.
struct Producer {
    /// @brief Stand der Suche.
    enum class State {
        idle,      ///< Noch nicht gesucht
        waiting,   ///< Kommt noch dran
        scanning,  ///< Wird gerade durchsucht
        done,      ///< Fertig, cameras gilt
        failed     ///< Fehler, Absturz oder Zeitüberschreitung, siehe message
    };
    QString path;                      ///< Pfad der .cti
    bool enabled = true;               ///< Darf geladen werden
    State state = State::idle;         ///< Stand
    QString message;                   ///< Fehlertext
    QString type;                      ///< Technik, zum Beispiel "GEV"
    QString version;                   ///< Version laut Producer
    std::vector<CameraRoute> cameras;  ///< Gefundene Kameras
};

/**
 * @brief Sucht Kameras.
 *
 * Eine geladene .cti bleibt bis zum Programmende im Prozess, und ein Fehler darin träfe das ganze Programm. Deshalb startet
 * sich das Programm für jeden Producer selbst mit `--scan`, einen nach dem anderen.
 */
class Discovery : public QObject {
    Q_OBJECT

public:
    /// @brief Legt die Liste an. @param program Programm, das `--scan <cti>` versteht @param paths Pfade der .cti @param disabled Abgeschaltete
    Discovery(QString program, const QStringList& paths, const QStringList& disabled, QObject* parent = nullptr);
    ~Discovery() override;

    /// @brief Alle Producer. @return Die Liste
    const std::vector<Producer>& producers() const { return list; }
    /// @brief Schaltet einen Producer ein oder aus. @param index Nummer @param on Ein. Ein neu eingeschalteter wird durchsucht
    void setEnabled(size_t index, bool on);
    /// @brief Nimmt einen weiteren Producer auf und durchsucht ihn. @param path Pfad der .cti @return false, wenn er schon da ist
    bool add(const QString& path);
    /// @brief Durchsucht alle eingeschalteten Producer.
    void scan();
    /// @brief Bricht die Suche ab.
    void cancel();
    /// @brief Ob gesucht wird. @return true während der Suche
    bool isRunning() const { return current >= 0; }
    /// @brief Welcher Producer gerade dran ist. @return Nummer oder -1
    int currentIndex() const { return current; }
    /// @brief Zeitlimit je Producer. @param ms Millisekunden
    void setTimeout(int ms) { limit = ms; }
    /// @brief Alle gefundenen Kameras eingeschalteter Producer. @return Die Kameras
    std::vector<FoundCamera> cameras() const;

    /// @brief Alle .cti aus GENICAM_GENTL64_PATH. @return Pfade, jeder einmal
    static QStringList installedProducers();

signals:
    /// @brief Ein Eintrag hat sich geändert. @param index Nummer
    void changed(int index);
    /// @brief Alle sind fertig.
    void finished();

private:
    void next();
    void receive();
    void complete(const QString& problem);

    QString program;             ///< Programm für die Suche
    std::vector<Producer> list;  ///< Alle Producer
    int current = -1;            ///< Wird gerade durchsucht oder -1
    int limit = 20000;           ///< Zeitlimit in ms
    QProcess* process = nullptr; ///< Laufende Suche
    QByteArray output;           ///< Bisherige Ausgabe
    QTimer timer;                ///< Zeitlimit
};

/// @brief Der Teil im eigenen Prozess: lädt den Producer und schreibt das Ergebnis nach stdout. Kehrt nicht zurück.
/// @param cti Pfad der .cti
[[noreturn]] void scanProducer(const QString& cti);
