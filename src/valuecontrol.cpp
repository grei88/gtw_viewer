/**
 * @file valuecontrol.cpp
 * @brief Umsetzung von ValueControl.
 */
#include "valuecontrol.h"

#include "numberbox.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

constexpr int sliderSteps = 10000;

}

void showEntries(QComboBox* box, const FeatureValue* value) {
    box->setVisible(value != nullptr);
    if (!value || box->view()->isVisible()) return;
    const QSignalBlocker blocker(box);
    QStringList names;
    for (const gtw::EnumEntry& e : value->entries)
        if (e.available || e.name == value->text) names << QString::fromStdString(e.name);
    QStringList shown;
    for (int i = 0; i < box->count(); ++i) shown << box->itemData(i).toString();
    if (names != shown) {
        box->clear();
        for (const gtw::EnumEntry& e : value->entries)
            if (names.contains(QString::fromStdString(e.name))) box->addItem(entryText(e), QString::fromStdString(e.name));
    }
    box->view()->setMinimumWidth(box->view()->sizeHintForColumn(0) + 30);  // die Liste darf breiter sein als das Feld
    box->setCurrentIndex(box->findData(QString::fromStdString(value->text)));
    box->setEnabled(value->info.available());
    box->setToolTip(QString::fromStdString(value->info.description));
}

ValueControl::ValueControl(const QString& title, int decimals, QWidget* parent)
    : QWidget(parent), note(new QLabel), automaticBox(new QComboBox), slider(new QSlider(Qt::Horizontal)), number(new NumberBox) {
    auto* label = new QLabel(title);
    note->setStyleSheet("color: palette(placeholder-text);");
    slider->setRange(0, sliderSteps);
    slider->setPageStep(sliderSteps / 20);
    number->setDecimals(decimals);
    number->setKeyboardTracking(false);
    number->setMinimumWidth(120);
    number->setAlignment(Qt::AlignRight);
    number->setAccessibleName(title);
    slider->setAccessibleName(title + tr(" slider"));
    automaticBox->setAccessibleName(title + tr(" auto"));
    automaticBox->setToolTip(tr("Auto"));

    auto* top = new QHBoxLayout;
    top->addWidget(label);
    top->addWidget(note);
    top->addStretch(1);
    top->addWidget(automaticBox);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(slider, 1);
    bottom->addWidget(number);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 4);
    layout->setSpacing(2);
    layout->addLayout(top);
    layout->addLayout(bottom);

    connect(slider, &QSlider::valueChanged, this, [this](int position) {
        const double v = fromSlider(position);
        {
            const QSignalBlocker blocker(number);
            number->setValue(v);
        }
        emit edited(v);
    });
    connect(number, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        typing = false;
        {
            const QSignalBlocker blocker(slider);
            slider->setValue(toSlider(v));
        }
        emit edited(v);
    });
    connect(static_cast<NumberBox*>(number)->lineEdit(), &QLineEdit::textEdited, this, [this] { typing = true; });
    connect(number, &QDoubleSpinBox::editingFinished, this, [this] { typing = false; });
    connect(automaticBox, &QComboBox::activated, this, [this](int i) { emit automaticChosen(automaticBox->itemData(i).toString()); });
}

double ValueControl::fromSlider(int position) const { return scale.value(static_cast<double>(position) / sliderSteps); }
int ValueControl::toSlider(double value) const { return static_cast<int>(std::lround(sliderSteps * scale.position(value))); }

void ValueControl::show(const FeatureValue* value, const FeatureValue* automatic) {
    setVisible(value != nullptr);
    if (!value) return;
    showEntries(automaticBox, automatic);
    const bool isAutomatic = automatic && automatic->text != "Off";
    slider->setEnabled(value->info.writable() && !isAutomatic);
    number->setEnabled(value->info.writable() && !isAutomatic);
    setToolTip(QString::fromStdString(value->info.description));
    if (!value->info.available()) return;
    if (slider->isSliderDown() || typing) return;  // dem Benutzer nicht dazwischenfunken

    const QSignalBlocker sliderBlocker(slider);
    const QSignalBlocker numberBlocker(number);
    const bool isFloat = value->info.type == GTW_TYPE_FLOAT;
    double low = isFloat ? value->info.floatMin : static_cast<double>(value->info.intMin);
    double high = isFloat ? value->info.floatMax : static_cast<double>(value->info.intMax);
    if (!std::isfinite(low) || !std::isfinite(high)) {
        low = std::min(0.0, value->number);
        high = std::max(1.0, value->number * 10);
    }
    scale = ValueScale::between(low, high, isFloat ? 0 : static_cast<double>(value->info.intInc));
    number->setRange(low, high);
    number->setSuffix(value->info.unit.empty() ? QString() : " " + QString::fromStdString(value->info.unit == "us" ? "\xC2\xB5s" : value->info.unit));
    number->setStepType(scale.logarithmic ? QAbstractSpinBox::AdaptiveDecimalStepType : QAbstractSpinBox::DefaultStepType);
    number->setValue(value->number);
    slider->setValue(toSlider(value->number));
}

void ValueControl::setNote(const QString& text) { note->setText(text); }
