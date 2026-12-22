/**
 * @file valuecontrol.h
 * @brief Regler mit Eingabefeld für eine Zahl.
 */
#pragma once

#include "cameracontrol.h"
#include "valuescale.h"

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSlider;

/// @brief Auswahlliste für ein ENUM-Feature. Zeigt nur wählbare Einträge.
/// @param box Die Liste @param value Das Feature oder nullptr, dann verschwindet sie
void showEntries(QComboBox* box, const FeatureValue* value);

/// @brief Zahl mit Regler, Eingabefeld und wahlweise Automatik. Der Regler ist bei sehr großen Bereichen logarithmisch.
class ValueControl : public QWidget {
    Q_OBJECT

public:
    /// @brief Baut den Regler auf. @param title Beschriftung @param decimals Nachkommastellen
    ValueControl(const QString& title, int decimals, QWidget* parent = nullptr);

    /// @brief Zeigt den Wert an, außer der Benutzer stellt ihn gerade ein.
    /// @param value Das Feature oder nullptr, dann verschwindet alles @param automatic Automatik dazu oder nullptr
    void show(const FeatureValue* value, const FeatureValue* automatic = nullptr);
    /// @brief Kleine Zusatzangabe neben der Beschriftung. @param text Der Text
    void setNote(const QString& text);

signals:
    /// @brief Der Benutzer hat einen Wert eingestellt. @param value Der Wert
    void edited(double value);
    /// @brief Der Benutzer hat die Automatik umgestellt. @param entry Name des Eintrags
    void automaticChosen(const QString& entry);

private:
    double fromSlider(int position) const;
    int toSlider(double value) const;

    QLabel* note;            ///< Zusatzangabe
    QComboBox* automaticBox; ///< Automatik
    QSlider* slider;         ///< Regler
    QDoubleSpinBox* number;  ///< Eingabefeld
    ValueScale scale;        ///< Teilung des Reglers
    bool typing = false;     ///< Im Eingabefeld steht ein noch nicht übernommener Text
};
