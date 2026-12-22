/**
 * @file appstyle.h
 * @brief Aussehen des Programms.
 */
#pragma once

#include <QApplication>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QStyleOption>

/// @brief Fusion, aber mit neutralen leeren Kontrollkästchen. Qt 6.11.1 füllt sie sonst im dunklen Schema mit der Akzentfarbe.
class AppStyle : public QProxyStyle {
public:
    AppStyle() : QProxyStyle(QStyleFactory::create("Fusion")) {}

    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override {
        if (element == PE_IndicatorCheckBox && !(option->state & (State_On | State_NoChange))) {
            QStyleOptionButton plain;
            if (const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option)) plain = *button;
            else plain.QStyleOption::operator=(*option);
            // Gesperrte zeichnet Qt neutral. Die Beschriftung ist davon nicht betroffen.
            plain.state &= ~State_Enabled;
            plain.palette.setCurrentColorGroup(QPalette::Disabled);
            return QProxyStyle::drawPrimitive(element, &plain, painter, widget);
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};

/// @brief Setzt Stil und dunkles Farbschema.
inline void applyAppStyle() {
    QApplication::setStyle(new AppStyle);
    QApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
}
