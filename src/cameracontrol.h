/**
 * @file cameracontrol.h
 * @brief Die wichtigsten Einstellungen einer Kamera, aus dem Thread der Oberfläche bedienbar.
 */
#pragma once

#include "features.h"
#include "roi.h"
#include "session.h"

#include <QHash>
#include <QObject>
#include <QVariant>

#include <gtw.hpp>

#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>

/// @brief Einstellungen des Schnellzugriffs. Wie sie bei der Kamera heißen, steht in cameracontrol.cpp.
enum class Role {
    exposure,           ///< Belichtungszeit
    exposureAuto,       ///< Belichtungsautomatik
    frameRate,          ///< Bildrate
    frameRateEnable,    ///< Bildrate einstellbar
    gainSelector,       ///< Welche Verstärkung
    gain,               ///< Verstärkung
    gainAuto,           ///< Verstärkungsautomatik
    triggerSelector,    ///< Was der Trigger auslöst
    triggerMode,        ///< Trigger ein oder aus
    triggerSource,      ///< Quelle
    triggerActivation,  ///< Flanke
    triggerSoftware,    ///< Befehl zum Auslösen
    pixelFormat         ///< Pixelformat
};

/// @brief Ein Feature mit seinem Wert zum Zeitpunkt der Abfrage.
struct FeatureValue {
    gtw::FeatureInfo info;                ///< Beschreibung mit Grenzen und Zugriffsrecht
    double number = 0;                    ///< Wert bei INT und FLOAT
    bool flag = false;                    ///< Wert bei BOOL
    std::string text;                     ///< Name des Eintrags bei ENUM
    std::vector<gtw::EnumEntry> entries;  ///< Einträge bei ENUM
};

/// @brief Zustand des Schnellzugriffs.
struct CameraState {
    std::map<Role, FeatureValue> features;  ///< Was die Kamera kennt, auch zurzeit Gesperrtes (gtw::FeatureInfo::available())
    RoiLimits limits;                       ///< Grenzen des Ausschnitts, ungültig wenn die Kamera keinen kennt
    Roi roi;                                ///< Eingestellter Ausschnitt

    /// @brief Ein Feature. @param role Welches @return Das Feature oder nullptr
    const FeatureValue* get(Role role) const {
        const auto it = features.find(role);
        return it == features.end() ? nullptr : &it->second;
    }
};

/**
 * @brief Liest und schreibt die Einstellungen über eine Session.
 *
 * Alle Aufrufe kehren sofort zurück. Sperrt die Kamera etwas während der Aufnahme, wird sie dafür kurz angehalten. Mehrere
 * Änderungen derselben Einstellung, die noch warten, werden zusammengefasst, zum Beispiel beim Ziehen eines Reglers.
 */
class CameraControl : public QObject {
    Q_OBJECT

public:
    /// @brief Verbindet sich mit einer Sitzung. @param session Muss länger leben
    explicit CameraControl(Session& session, QObject* parent = nullptr);

    /// @brief Liest alles neu, danach kommt changed().
    void refresh();
    /// @brief Ändert eine Einstellung. @param role Welche @param value Zahl, bool oder Name des Eintrags
    void set(Role role, const QVariant& value);
    /// @brief Löst einen Softwaretrigger aus. Wartet noch einer, passiert nichts.
    void trigger();
    /// @brief Setzt den Ausschnitt. @param roi Der Ausschnitt, wird auf zulässige Werte gerundet
    void setRoi(const Roi& roi);

    /// @brief Listet alle Features auf, danach kommt catalogLoaded(). @param module Das Modul
    void loadCatalog(gtw_module module);
    /// @brief Liest Features, danach kommt featuresRead(). Läuft noch eine Abfrage, passiert nichts. @param names Die Namen
    void readFeatures(const QStringList& names);
    /// @brief Schreibt ein beliebiges Feature. @param name Der Name @param value Der Wert, siehe writeFeature()
    void setFeature(const QString& name, const QVariant& value);
    /// @brief Führt einen Befehl aus. Start und Stop der Aufnahme übernimmt die Sitzung. @param name Der Name
    void execute(const QString& name);

signals:
    /// @brief Neuer Zustand. @param state Der Zustand, ohne Kamera leer
    void changed(std::shared_ptr<const CameraState> state);
    /// @brief Eine Änderung hat nicht geklappt. @param text Grund
    void failed(QString text);
    /// @brief Eine Änderung hat geklappt.
    void succeeded();
    /// @brief Ergebnis von loadCatalog(). @param catalog Die Features
    void catalogLoaded(std::shared_ptr<const FeatureCatalog> catalog);
    /// @brief Ergebnis von readFeatures(). @param features Die Features, fehlerhafte fehlen
    void featuresRead(std::shared_ptr<const std::vector<FeatureSnapshot>> features);
    /// @brief Nach einer Neuverbindung wurden Einstellungen zurückgeschrieben. @param count Anzahl @param problems Was nicht ging
    void restored(int count, QStringList problems);

private:
    void post(std::function<void(gtw::Camera&)> action);
    void write(gtw::Camera& camera, const std::string& name, const std::function<void()>& change);
    void restore(gtw::Camera& camera);
    void publish(gtw::Camera& camera, int version);

    Session& session;                        ///< Sitzung mit der Kamera
    std::mutex mutex;                        ///< Schützt pending
    QHash<int, QVariant> pending;            ///< Noch nicht geschriebene Werte
    QHash<QString, QVariant> pendingFeatures;///< Wie pending, für setFeature()
    int writes = 0;                          ///< Zählt Änderungen, damit überholte Abfragen verworfen werden
    std::atomic<bool> refreshing{false};     ///< Eine Abfrage ist unterwegs
    std::atomic<bool> triggering{false};     ///< Ein Trigger ist unterwegs
    std::atomic<bool> reading{false};        ///< readFeatures() ist unterwegs
    CameraState last;                        ///< Letzter gelesener Zustand, nur im Thread der Sitzung
    std::chrono::steady_clock::time_point forgetUntil{};  ///< Bis dahin last nicht füllen, nur im Thread der Sitzung
    std::set<std::string> writableIdle;      ///< Ohne Aufnahme schreibbar, nur im Thread der Sitzung
    SettingsMemory memory;                   ///< Änderungen, nur im Thread der Sitzung
};

Q_DECLARE_METATYPE(std::shared_ptr<const CameraState>)
Q_DECLARE_METATYPE(std::shared_ptr<const FeatureCatalog>)
Q_DECLARE_METATYPE(std::shared_ptr<const std::vector<FeatureSnapshot>>)

/// @brief Liest den Zustand. @param camera Die Kamera @return Der Zustand @throws gtw::Error bei gestörter Verbindung
CameraState readCameraState(gtw::Camera& camera);

/// @brief Setzt den Ausschnitt in einer Reihenfolge ohne unzulässige Zwischenwerte. @param camera Die Kamera @param wanted Der Ausschnitt
void applyRoi(gtw::Camera& camera, const Roi& wanted);
