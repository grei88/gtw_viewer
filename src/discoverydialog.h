/**
 * @file discoverydialog.h
 * @brief Dialog zur Auswahl von Producern und Kamera.
 */
#pragma once

#include "discovery.h"

#include <QDialog>

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

/// @brief Zeigt Producer (abschaltbar) und gefundene Kameras. Sucht beim Öffnen von selbst.
class DiscoveryDialog : public QDialog {
    Q_OBJECT

public:
    /// @brief Baut den Dialog auf. @param discovery Die Suche, wird übernommen
    explicit DiscoveryDialog(Discovery* discovery, QWidget* parent = nullptr);

    /// @brief Suche mit allen bekannten Producern und der gespeicherten Auswahl. @return Neues Objekt
    static Discovery* savedDiscovery();

signals:
    /// @brief Der Benutzer hat eine Kamera gewählt. @param camera Die Kamera
    void chosen(const FoundCamera& camera);

private:
    void updateProducer(int index);
    void updateCameras();
    void updateState();
    void accept() override;
    void addProducer();
    void save() const;

    Discovery* discovery;             ///< Die Suche
    std::vector<FoundCamera> cameras; ///< Inhalt der Liste
    QTreeWidget* producerList;        ///< Producer
    QTreeWidget* cameraList;          ///< Kameras
    QLabel* status;                   ///< Zusammenfassung
    QPushButton* searchButton;        ///< Suche starten
    QPushButton* openButton;          ///< Kamera öffnen
    bool updating = false;            ///< Änderungen an den Listen kommen vom Programm
};
