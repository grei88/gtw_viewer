/**
 * @file quickpanel.cpp
 * @brief Umsetzung von QuickPanel.
 */
#include "quickpanel.h"

#include "imageview.h"
#include "valuecontrol.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {

QComboBox* makeBox(const QString& name) {
    auto* box = new QComboBox;
    box->setAccessibleName(name);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(12);
    return box;
}

void showRow(QFormLayout* form, QComboBox* box, const FeatureValue* value) {
    showEntries(box, value);
    form->setRowVisible(box, value != nullptr);
    box->setEnabled(value && value->info.available() && value->entries.size() > 1);
}

}

QuickPanel::QuickPanel(ImageView& v, QWidget* parent)
    : QScrollArea(parent), view(v), content(new QWidget), message(new QLabel), exposure(new ValueControl(tr("Exposure"), 1)), rate(new ValueControl(tr("Frame rate"), 2)),
      rateEnable(new QCheckBox(tr("Set frame rate"))), gain(new ValueControl(tr("Gain"), 2)), gainSelector(makeBox(tr("Gain selector"))), formatRow(new QWidget),
      format(makeBox(tr("Pixel format"))) {
    message->setWordWrap(true);
    message->setStyleSheet("background: #6e2b26; color: white; padding: 6px; border-radius: 3px;");
    message->hide();

    auto* formatLayout = new QHBoxLayout(formatRow);
    formatLayout->setContentsMargins(0, 0, 0, 0);
    formatLayout->addWidget(new QLabel(tr("Pixel format")));
    formatLayout->addWidget(format, 1);

    auto* inner = new QVBoxLayout(content);
    inner->setContentsMargins(0, 0, 0, 0);
    inner->addWidget(exposure);
    inner->addWidget(rate);
    inner->addWidget(rateEnable);
    inner->addWidget(gainSelector);
    inner->addWidget(gain);
    inner->addWidget(formatRow);
    inner->addWidget(buildTrigger());
    inner->addWidget(buildRoi());
    auto* all = new QWidget;
    auto* layout = new QVBoxLayout(all);
    layout->addWidget(message);
    layout->addWidget(content);
    layout->addStretch(1);
    setWidget(all);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    setMinimumWidth(320);

    connect(exposure, &ValueControl::edited, this, [this](double x) { send(Role::exposure, x); });
    connect(exposure, &ValueControl::automaticChosen, this, [this](const QString& s) { send(Role::exposureAuto, s); });
    connect(rate, &ValueControl::edited, this, [this](double x) { send(Role::frameRate, x); });
    // toggled statt clicked, denn Bedienungshilfen lösen nur das aus. show() blockiert dafür die Signale.
    connect(rateEnable, &QCheckBox::toggled, this, [this](bool on) { send(Role::frameRateEnable, on); });
    connect(gain, &ValueControl::edited, this, [this](double x) { send(Role::gain, x); });
    connect(gain, &ValueControl::automaticChosen, this, [this](const QString& s) { send(Role::gainAuto, s); });
    const std::pair<QComboBox*, Role> boxes[] = {{gainSelector, Role::gainSelector}, {format, Role::pixelFormat}, {triggerSelector, Role::triggerSelector}, {triggerSource, Role::triggerSource}, {triggerActivation, Role::triggerActivation}};
    for (const auto& [box, role] : boxes)
        connect(box, &QComboBox::activated, this, [this, b = box, r = role](int i) { send(r, b->itemData(i)); });

    connect(&refreshTimer, &QTimer::timeout, this, [this] {
        if (!control) return;
        control->refresh();
        roi.rememberSensor(view.frame());  // hält den sichtbaren Teil der Miniatur aktuell
    });
    refreshTimer.start(1000);
    connect(&triggerTimer, &QTimer::timeout, this, [this] {
        if (control && triggerButton->isEnabled()) control->trigger();
    });
    previewTimer.setSingleShot(true);
    connect(&previewTimer, &QTimer::timeout, this, [this] { finishPreview(false); });
    // Das erste Bild des ganzen Sensors nach dem Umschalten
    connect(&view, &ImageView::imageShown, this, [this] {
        if (!previewWaiting || !(roi.current() == roi.limits().full())) return;
        const FramePtr frame = view.frame();
        if (!frame || frame->repeated || frame->width != roi.current().width || frame->height != roi.current().height) return;
        roi.rememberSensor(frame);
        finishPreview(true);
    });
    new RoiOverlay(roi, view);
    connect(&roi, &RoiModel::changed, this, &QuickPanel::showRoi);
    setControl(nullptr);
}

QWidget* QuickPanel::buildTrigger() {
    triggerBox = new QGroupBox(tr("Trigger"));
    triggerBox->setCheckable(true);
    triggerSelector = makeBox(tr("Trigger selector"));
    triggerSource = makeBox(tr("Trigger source"));
    triggerActivation = makeBox(tr("Trigger activation"));
    triggerButton = new QPushButton(tr("Trigger now"));
    triggerButton->setMinimumHeight(38);
    triggerButton->setShortcut(Qt::Key_F6);
    triggerButton->setToolTip(tr("Software trigger (F6). Requires the trigger to be on with source Software."));
    triggerCyclic = new QCheckBox(tr("repeat every"));
    triggerInterval = new QSpinBox;
    triggerInterval->setRange(1, 60000);
    triggerInterval->setValue(500);
    triggerInterval->setSuffix(tr(" ms"));

    auto* form = new QFormLayout(triggerBox);
    form->addRow(tr("Selector"), triggerSelector);
    form->addRow(tr("Source"), triggerSource);
    form->addRow(tr("Activation"), triggerActivation);
    form->addRow(triggerButton);
    auto* cyclic = new QHBoxLayout;
    cyclic->addWidget(triggerCyclic);
    cyclic->addWidget(triggerInterval, 1);
    form->addRow(cyclic);

    connect(triggerBox, &QGroupBox::toggled, this, [this](bool on) { send(Role::triggerMode, on ? "On" : "Off"); });
    connect(triggerButton, &QPushButton::clicked, this, [this] {
        if (control) control->trigger();
    });
    const auto restart = [this] {
        if (triggerCyclic->isChecked()) triggerTimer.start(triggerInterval->value());
        else triggerTimer.stop();
    };
    connect(triggerCyclic, &QCheckBox::toggled, this, restart);
    connect(triggerInterval, &QSpinBox::valueChanged, this, restart);
    return triggerBox;
}

QWidget* QuickPanel::buildRoi() {
    roiBox = new QGroupBox(tr("Region of interest"));
    auto* layout = new QVBoxLayout(roiBox);
    layout->addWidget(new SensorMap(roi));
    roiRefresh = new QPushButton(tr("Refresh preview"));
    roiRefresh->setToolTip(tr("Takes a new image of the full sensor for the preview.\nWith a smaller region the camera briefly switches to the full sensor and back."));
    layout->addWidget(roiRefresh);
    connect(roiRefresh, &QPushButton::clicked, this, &QuickPanel::refreshPreview);
    auto* grid = new QGridLayout;
    const QString names[] = {tr("X"), tr("Y"), tr("Width"), tr("Height")};
    for (int i = 0; i < 4; ++i) {
        auto* box = roiNumbers[i] = new QSpinBox;
        box->setKeyboardTracking(false);
        box->setAccessibleName(tr("ROI ") + names[i]);
        grid->addWidget(new QLabel(names[i]), i / 2, i % 2 * 2);
        grid->addWidget(box, i / 2, i % 2 * 2 + 1);
        connect(box, &QSpinBox::valueChanged, this, [this] {
            roi.setDraft({roiNumbers[0]->value(), roiNumbers[1]->value(), roiNumbers[2]->value(), roiNumbers[3]->value()});
            showRoi();  // die Kamera erlaubt vielleicht nicht genau diesen Wert
        });
    }
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    layout->addLayout(grid);

    roiEdit = new QPushButton(tr("Drag in image"));
    roiEdit->setCheckable(true);
    auto* full = new QPushButton(tr("Full sensor"));
    auto* center = new QPushButton(tr("Center"));
    roiApply = new QPushButton(tr("Apply"));
    roiReset = new QPushButton(tr("Discard"));
    auto* buttons = new QGridLayout;
    buttons->addWidget(roiEdit, 0, 0, 1, 2);
    buttons->addWidget(full, 1, 0);
    buttons->addWidget(center, 1, 1);
    buttons->addWidget(roiApply, 2, 0);
    buttons->addWidget(roiReset, 2, 1);
    layout->addLayout(buttons);

    connect(roiEdit, &QPushButton::toggled, this, &QuickPanel::editRoi);
    connect(full, &QPushButton::clicked, this, [this] { roi.setDraft(roi.limits().full()); });
    connect(center, &QPushButton::clicked, this, [this] {
        const RoiLimits& l = roi.limits();
        Roi r = roi.draft();
        r.x = (l.horizontal.total - r.width) / 2;
        r.y = (l.vertical.total - r.height) / 2;
        roi.setDraft(r);
    });
    connect(roiApply, &QPushButton::clicked, this, &QuickPanel::applyRoi);
    connect(roiReset, &QPushButton::clicked, this, [this] {
        roi.reset();
        roiEdit->setChecked(false);
    });
    return roiBox;
}

void QuickPanel::setControl(CameraControl* next) {
    if (control) control->disconnect(this);
    control = next;
    content->setVisible(control != nullptr);
    message->hide();
    triggerCyclic->setChecked(false);
    roiEdit->setChecked(false);
    previewTimer.stop();
    previewReturn.reset();
    previewDraft.reset();
    previewWaiting = false;
    showPreviewButton();
    if (!control) {
        show({});
        return;
    }
    connect(control, &CameraControl::changed, this, [this](const std::shared_ptr<const CameraState>& state) { show(*state); });
    connect(control, &CameraControl::failed, this, [this](const QString& text) {
        message->setText(text);
        message->show();
    });
    connect(control, &CameraControl::succeeded, message, &QWidget::hide);
    control->refresh();
}

void QuickPanel::setMeasuredRate(double fps) { rate->setNote(tr("measured %1").arg(fps, 0, 'f', 1)); }

void QuickPanel::setRunning(bool on) {
    running = on;
    showPreviewButton();
}

void QuickPanel::send(Role role, const QVariant& value) {
    if (control) control->set(role, value);
}

void QuickPanel::show(const CameraState& state) {
    exposure->show(state.get(Role::exposure), state.get(Role::exposureAuto));
    rate->show(state.get(Role::frameRate));
    gain->show(state.get(Role::gain), state.get(Role::gainAuto));

    const FeatureValue* enable = state.get(Role::frameRateEnable);
    rateEnable->setVisible(enable && enable->info.type == GTW_TYPE_BOOL);
    if (enable) {
        const QSignalBlocker blocker(rateEnable);
        rateEnable->setChecked(enable->flag);
        rateEnable->setEnabled(enable->info.available());
        rateEnable->setToolTip(enable->info.available() ? QString() : tr("Currently locked, usually because the trigger is on"));
    }

    const FeatureValue* selector = state.get(Role::gainSelector);
    showEntries(gainSelector, selector && selector->entries.size() > 1 ? selector : nullptr);

    const FeatureValue* pixel = state.get(Role::pixelFormat);
    showEntries(format, pixel);
    formatRow->setVisible(pixel != nullptr);
    for (int i = 0; pixel && i < format->count(); ++i) {
        const QString name = format->itemData(i).toString();
        if (findPixelFormat(std::string_view(name.toStdString()))) continue;
        for (const gtw::EnumEntry& e : pixel->entries)
            if (QString::fromStdString(e.name) == name) format->setItemText(i, tr("%1 (no display)").arg(entryText(e)));
    }

    const FeatureValue* mode = state.get(Role::triggerMode);
    triggerBox->setVisible(mode != nullptr);
    const bool on = mode && mode->text == "On";
    {
        const QSignalBlocker blocker(triggerBox);
        triggerBox->setChecked(on);
    }
    // Manche Kameras erlauben nur eines von beiden. Ohne Hinweis sucht man lange.
    const bool blocked = mode && !mode->info.available();
    triggerBox->setEnabled(!blocked);
    triggerBox->setTitle(!blocked ? tr("Trigger") : enable && enable->flag ? tr("Trigger (locked by \"Set frame rate\")") : tr("Trigger (currently locked)"));
    auto* form = static_cast<QFormLayout*>(triggerBox->layout());
    showRow(form, triggerSelector, state.get(Role::triggerSelector));
    showRow(form, triggerSource, state.get(Role::triggerSource));
    showRow(form, triggerActivation, state.get(Role::triggerActivation));
    const FeatureValue* source = state.get(Role::triggerSource);
    const FeatureValue* command = state.get(Role::triggerSoftware);
    const bool software = on && command && command->info.writable() && (!source || source->text == "Software");
    triggerButton->setEnabled(software);
    triggerCyclic->setEnabled(software);
    triggerInterval->setEnabled(software);

    const Roi before = roi.current();
    roi.setCamera(state.limits, state.roi);
    // Während der Neuaufnahme der Miniatur bleiben Bearbeiten und Zoom, wie sie sind.
    const bool previewing = previewReturn.has_value();
    if (previewReturn && !previewWaiting && roi.current() == *previewReturn) {
        previewReturn.reset();
        if (previewDraft) roi.setDraft(*previewDraft);
        previewDraft.reset();
        showPreviewButton();
    }
    if (!previewing && !(before == roi.current())) {
        roiEdit->setChecked(false);
        view.fit();
    }
    // Den Hintergrund für die Miniatur gibt es nur, solange der ganze Sensor zu sehen ist.
    if (roi.sensorImage().isNull()) roi.rememberSensor(view.frame());
    showRoi();
}

void QuickPanel::showRoi() {
    const RoiLimits& l = roi.limits();
    roiBox->setVisible(l.valid());
    showPreviewButton();
    if (!l.valid()) return;
    const Roi& d = roi.draft();
    const int values[] = {d.x, d.y, d.width, d.height};
    const int steps[] = {l.horizontal.posStep, l.vertical.posStep, l.horizontal.sizeStep, l.vertical.sizeStep};
    const int totals[] = {l.horizontal.total, l.vertical.total, l.horizontal.total, l.vertical.total};
    for (int i = 0; i < 4; ++i) {
        const QSignalBlocker blocker(roiNumbers[i]);
        roiNumbers[i]->setRange(0, totals[i]);
        roiNumbers[i]->setSingleStep(steps[i]);
        roiNumbers[i]->setValue(values[i]);
    }
    roiApply->setEnabled(roi.isModified());
    roiReset->setEnabled(roi.isModified());
}

void QuickPanel::applyRoi() {
    if (!control) return;
    roi.rememberSensor(view.frame());
    control->setRoi(roi.draft());
}

void QuickPanel::editRoi(bool on) {
    if (on) roi.rememberSensor(view.frame());
    roi.setEditing(on);
    if (!on) {
        view.fit();
        return;
    }
    // Den ganzen Sensor zeigen, damit sich der Ausschnitt auch vergrößern lässt.
    const double w = roi.limits().horizontal.total;
    const double h = roi.limits().vertical.total;
    view.showArea(QRectF(-roi.current().x - w * 0.03, -roi.current().y - h * 0.05, w * 1.06, h * 1.1));
}

void QuickPanel::refreshPreview() {
    if (!control || previewReturn || !roi.limits().valid()) return;
    const Roi full = roi.limits().full();
    if (roi.current() == full) {
        roi.rememberSensor(view.frame());
        return;
    }
    if (recording && recording()) {
        message->setText(tr("The preview cannot be refreshed while recording, because the image size would change."));
        message->show();
        return;
    }
    previewReturn = roi.current();
    if (roi.isModified()) previewDraft = roi.draft();
    previewWaiting = true;
    previewTimer.start(5000);
    showPreviewButton();
    control->setRoi(full);
}

// Zurück zum alten Ausschnitt. Abgeschlossen ist die Neuaufnahme erst, wenn die Kamera ihn meldet, siehe show().
void QuickPanel::finishPreview(bool received) {
    if (!previewWaiting) return;
    previewWaiting = false;
    previewTimer.stop();
    if (!received) {
        message->setText(tr("No image of the full sensor received, the preview is unchanged."));
        message->show();
    }
    if (control) control->setRoi(*previewReturn);
}

void QuickPanel::showPreviewButton() {
    const bool busy = previewReturn.has_value();
    roiRefresh->setEnabled(control && running && roi.limits().valid() && !busy);
    roiRefresh->setText(busy ? tr("Refreshing preview ...") : tr("Refresh preview"));
}
