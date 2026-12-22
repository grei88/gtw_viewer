/**
 * @file features.h
 * @brief Alle Features einer Kamera: auflisten, lesen, als Text darstellen und nach einer Neuverbindung wiederherstellen.
 */
#pragma once

#include <QString>
#include <QStringList>
#include <QVariant>

#include <gtw.hpp>

#include <map>
#include <string>
#include <utility>
#include <vector>

/// @brief Ein Feature im Baum.
struct FeatureNode {
    gtw::FeatureInfo info;               ///< Beschreibung
    std::vector<std::string> selectors;  ///< Auswahl-Features, von denen es abhängt
};

/// @brief Alle Features eines Moduls.
struct FeatureCatalog {
    gtw_module module = GTW_MODULE_CAMERA;      ///< Das Modul
    std::vector<gtw::CategoryInfo> categories;  ///< Kategorien, jede nach ihrer übergeordneten
    std::vector<FeatureNode> features;          ///< Features in der Reihenfolge des Baums
    QString error;                              ///< Nicht leer: Das Modul bietet keine Features an, Grund
};

/// @brief Ein Feature mit seinem Wert zum Zeitpunkt der Abfrage.
struct FeatureSnapshot {
    gtw::FeatureInfo info;                ///< Beschreibung mit Grenzen und Zugriffsrecht
    std::string value;                    ///< Wert als Text der C-API, bei Registern hexadezimal
    std::vector<gtw::EnumEntry> entries;  ///< Einträge bei ENUM
    bool pausable = false;                ///< Ohne laufende Aufnahme schreibbar
};

/// @brief Listet alle Features auf. @param camera Die Kamera @param module Das Modul @return Die Features oder ein Fehlertext
FeatureCatalog loadCatalog(gtw::Camera& camera, gtw_module module);
/// @brief Liest ein Feature. @param camera Die Kamera @param name Der Name @return Das Feature @throws gtw::Error
FeatureSnapshot readFeature(gtw::Camera& camera, const std::string& name);
/// @brief Schreibt ein Feature ohne Runden, Unzulässiges ist ein Fehler. @param camera Die Kamera @param name Der Name
/// @param value Ganzzahl, Gleitkommazahl, bool oder Text @throws gtw::Error
void writeFeature(gtw::Camera& camera, const std::string& name, const QVariant& value);

/// @brief Wert zum Anzeigen, je nach Feature dezimal, hexadezimal, als IP- oder MAC-Adresse. @param f Das Feature @return Der Text
QString featureText(const FeatureSnapshot& f);
/// @brief Eintrag einer Auswahl zum Anzeigen. @param e Der Eintrag @return "Anzeigename (Name)", bei gleichen Namen nur einer
QString entryText(const gtw::EnumEntry& e);
/**
 * @brief Liest eine Eingabe, Gegenstück zu featureText().
 * @param info  Beschreibung des Features
 * @param input Eingabe des Benutzers, Zahlen mit Komma oder Punkt, ganze Zahlen auch hexadezimal mit 0x
 * @return Wert für writeFeature(), ungültig wenn die Eingabe nicht zum Typ passt
 */
QVariant parseFeature(const gtw::FeatureInfo& info, const QString& input);

/// @brief Ob ein Befehl eine Rückfrage braucht, weil er Einstellungen verwirft oder dauerhaft speichert. @param name Name @return true bei solchen
bool isDangerousCommand(const QString& name);

/**
 * @brief Merkt sich Einstellungen, um sie nach einem Stromausfall der Kamera zu wiederholen.
 *
 * Nur im Thread der Sitzung verwenden.
 */
class SettingsMemory {
public:
    /// @brief Eine Einstellung, bei Bedarf mit den Auswahl-Features, für die sie gilt.
    struct Item {
        std::vector<std::pair<std::string, std::string>> selectors;  ///< Name und Eintrag
        std::string name;                                            ///< Name des Features
        std::string value;                                           ///< Wert als Text der C-API
    };
    /// @brief Ergebnis von restore().
    struct Result {
        int restored = 0;    ///< Geänderte Einstellungen
        QStringList failed;  ///< Namen, bei denen es nicht ging
    };

    /// @brief Merkt sich den aktuellen Wert nach einer Änderung. @param camera Die Kamera @param name Das geänderte Feature
    void record(gtw::Camera& camera, const std::string& name);
    /// @brief Vergisst alles, zum Beispiel nach dem Laden eines Parametersatzes.
    void clear();
    /**
     * @brief Schreibt alles zurück, was abweicht.
     * @param camera Die neu geöffnete Kamera, ohne laufende Aufnahme
     * @param latest Neuere Werte, sie gehen vor und werden zuletzt geschrieben
     * @return Was geändert wurde
     * @throws gtw::Error bei gestörter Verbindung
     */
    Result restore(gtw::Camera& camera, const std::vector<Item>& latest);

private:
    std::vector<std::string> selectorsOf(gtw::Camera& camera, const std::string& name);

    bool known = false;                                        ///< selectors ist gefüllt
    std::map<std::string, std::vector<std::string>> selectors; ///< Feature -> Auswahl-Features
    std::vector<Item> items;                                   ///< Änderungen in ihrer Reihenfolge
    std::map<std::string, std::string> chosen;                 ///< Zuletzt gewählte Einträge der Auswahl-Features
};
