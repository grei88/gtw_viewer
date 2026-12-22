/**
 * @file numberbox.h
 * @brief Eingabefeld für Zahlen.
 */
#pragma once

#include <QDoubleSpinBox>

/// @brief Nimmt Komma und Punkt als Dezimaltrennzeichen an. Mit englischer Schreibweise läse Qt "12,5" sonst als 125.
class NumberBox : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;
    using QDoubleSpinBox::lineEdit;
    QValidator::State validate(QString& text, int& pos) const override {
        text.replace(',', '.');
        return QDoubleSpinBox::validate(text, pos);
    }
    double valueFromText(const QString& text) const override { return QDoubleSpinBox::valueFromText(QString(text).replace(',', '.')); }
};
