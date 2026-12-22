/**
 * @file featurepanel.cpp
 * @brief Umsetzung von FeaturePanel.
 */
#include "featurepanel.h"

#include "valuescale.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QTreeView>
#include <QVBoxLayout>

namespace {

enum ItemRole {
    nameRole = Qt::UserRole + 1,  // Name des Features, bei Kategorien leer
    levelRole,                    // Stufe
    accessRole,                   // gtw_feature_access
    searchRole,                   // Text, in dem gesucht wird
    dataRole                      // FeatureSnapshot
};

struct Snapshot {
    FeatureSnapshot f;
    std::vector<std::string> selectors;
};

bool isCommand(const FeatureSnapshot& f) { return f.info.type == GTW_TYPE_COMMAND; }

// Während der Aufnahme Gesperrtes ist erlaubt, dafür hält die Steuerung kurz an. Nur lesbare Typen und Register nicht.
bool isEditable(const FeatureSnapshot& f) {
    if (!f.info.available() || f.info.name == "TLParamsLocked") return false;
    if (f.info.type == GTW_TYPE_UNKNOWN || f.info.type == GTW_TYPE_REGISTER || f.info.type == GTW_TYPE_COMMAND) return false;
    return f.info.writable() || f.pausable;
}

bool hasSlider(const FeatureSnapshot& f) { return isEditable(f) && !f.value.empty() && ValueScale::suits(f.info); }

QString typeText(gtw_feature_type t) {
    switch (t) {
    case GTW_TYPE_INT: return FeaturePanel::tr("Integer");
    case GTW_TYPE_FLOAT: return FeaturePanel::tr("Float");
    case GTW_TYPE_BOOL: return FeaturePanel::tr("Boolean");
    case GTW_TYPE_ENUM: return FeaturePanel::tr("Enumeration");
    case GTW_TYPE_STRING: return FeaturePanel::tr("String");
    case GTW_TYPE_COMMAND: return FeaturePanel::tr("Command");
    case GTW_TYPE_REGISTER: return FeaturePanel::tr("Register");
    default: return FeaturePanel::tr("not supported");
    }
}

QString accessText(gtw_feature_access a) {
    switch (a) {
    case GTW_FEATURE_NOT_AVAILABLE: return FeaturePanel::tr("currently not available");
    case GTW_FEATURE_WRITE_ONLY: return FeaturePanel::tr("write only");
    case GTW_FEATURE_READ_ONLY: return FeaturePanel::tr("read only");
    case GTW_FEATURE_READ_WRITE: return FeaturePanel::tr("read and write");
    default: return FeaturePanel::tr("not implemented");
    }
}

QString shownText(const FeatureSnapshot& f) {
    if (isCommand(f)) return FeaturePanel::tr("Execute");
    if (!f.info.available()) return QStringLiteral("\u2013");
    if (f.info.type == GTW_TYPE_BOOL) return f.value.empty() ? QString() : f.value == "true" ? FeaturePanel::tr("on") : FeaturePanel::tr("off");
    const QString text = featureText(f);
    if (text.isEmpty() || f.info.unit.empty()) return text;
    return text + " " + (f.info.unit == "us" ? QStringLiteral("\u00B5s") : QString::fromStdString(f.info.unit));
}

}

Q_DECLARE_METATYPE(Snapshot)

FeatureFilter::FeatureFilter(QObject* parent) : QSortFilterProxyModel(parent) { setRecursiveFilteringEnabled(true); }

void FeatureFilter::setText(const QString& t) {
    text = t.trimmed();
    invalidate();
}

void FeatureFilter::setLevel(int l) {
    level = l;
    invalidate();
}

// Kategorien erscheinen durch die rekursive Filterung, sobald ein Feature darin passt.
bool FeatureFilter::filterAcceptsRow(int row, const QModelIndex& parent) const {
    const QModelIndex index = sourceModel()->index(row, 0, parent);
    if (index.data(nameRole).toString().isEmpty()) return false;
    if (index.data(levelRole).toInt() > level || index.data(accessRole).toInt() == GTW_FEATURE_NOT_IMPLEMENTED) return false;
    if (text.isEmpty()) return true;
    for (QModelIndex i = index; i.isValid(); i = i.parent())
        if (i.data(searchRole).toString().contains(text, Qt::CaseInsensitive)) return true;
    return false;
}

QWidget* FeatureDelegate::createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const {
    const FeatureSnapshot f = index.data(dataRole).value<Snapshot>().f;
    if (index.column() != 1 || !isEditable(f)) return nullptr;
    current = QString::fromStdString(f.info.name);
    if (f.info.type != GTW_TYPE_ENUM && f.info.type != GTW_TYPE_BOOL) {
        auto* line = new QLineEdit(parent);
        line->setFrame(false);
        return line;
    }
    auto* box = new QComboBox(parent);
    if (f.info.type == GTW_TYPE_BOOL) {
        box->addItem(FeaturePanel::tr("on"), "true");
        box->addItem(FeaturePanel::tr("off"), "false");
    }
    for (const gtw::EnumEntry& e : f.entries)
        if (e.available || e.name == f.value) box->addItem(entryText(e), QString::fromStdString(e.name));
    connect(box, &QComboBox::activated, this, [this, box] {
        auto* self = const_cast<FeatureDelegate*>(this);
        emit self->commitData(box);
        emit self->closeEditor(box);
    });
    box->view()->setMinimumWidth(box->view()->sizeHintForColumn(0) + 30);  // die Liste darf breiter sein als die Spalte
    QTimer::singleShot(0, box, &QComboBox::showPopup);
    return box;
}

void FeatureDelegate::destroyEditor(QWidget* editor, const QModelIndex& index) const {
    current.clear();
    QStyledItemDelegate::destroyEditor(editor, index);
}

void FeatureDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const {
    const FeatureSnapshot f = index.data(dataRole).value<Snapshot>().f;
    if (auto* box = qobject_cast<QComboBox*>(editor)) {
        box->setCurrentIndex(box->findData(QString::fromStdString(f.value)));
    } else if (auto* line = qobject_cast<QLineEdit*>(editor)) {
        line->setText(featureText(f));
        line->selectAll();
    }
}

void FeatureDelegate::setModelData(QWidget* editor, QAbstractItemModel*, const QModelIndex& index) const {
    // Das Modell ändert erst die nächste Abfrage, sonst stünde dort kurz etwas, das die Kamera vielleicht ablehnt.
    const FeatureSnapshot f = index.data(dataRole).value<Snapshot>().f;
    const QString name = QString::fromStdString(f.info.name);
    if (const auto* box = qobject_cast<QComboBox*>(editor)) {
        if (box->currentIndex() >= 0 && box->currentData().toString().toStdString() != f.value) emit entered(name, box->currentData().toString());
    } else if (const auto* line = qobject_cast<QLineEdit*>(editor)) {
        if (line->text() != featureText(f)) emit entered(name, line->text());
    }
}

void FeatureDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const FeatureSnapshot f = index.column() == 1 ? index.data(dataRole).value<Snapshot>().f : FeatureSnapshot{};
    if (hasSlider(f)) {
        QStyleOptionViewItem rest = option;
        initStyleOption(&rest, index);
        QStyle* style = option.widget->style();
        // Erst der Hintergrund der ganzen Zelle, dann Regler und Text nebeneinander
        style->drawPrimitive(QStyle::PE_PanelItemViewItem, &rest, painter, option.widget);
        QStyleOptionSlider slider;
        slider.initFrom(option.widget);
        slider.rect = sliderRect(option.rect);
        slider.orientation = Qt::Horizontal;
        slider.minimum = 0;
        slider.maximum = 1000;
        slider.sliderPosition = slider.sliderValue = static_cast<int>(1000 * ValueScale::of(f.info).position(std::strtod(f.value.c_str(), nullptr)));
        slider.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
        slider.state = QStyle::State_Enabled | QStyle::State_Horizontal;
        style->drawComplexControl(QStyle::CC_Slider, &slider, painter, option.widget);
        const QRect text = option.rect.adjusted(sliderRect(option.rect).right() - option.rect.left() + 6, 0, -4, 0);
        painter->save();
        painter->setPen(rest.palette.color(option.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignRight, option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, text.width()));
        painter->restore();
        return;
    }
    if (!isCommand(f)) {
        QStyledItemDelegate::paint(painter, option, index);
        if (index.column() == 0) paintName(painter, option, index);
        return;
    }
    QStyleOptionButton button;
    button.initFrom(option.widget);
    button.rect = option.rect.adjusted(2, 1, -2, -1);
    button.text = index.data().toString();
    button.state = QStyle::State_Raised;
    if (f.info.available()) button.state |= QStyle::State_Enabled;
    else button.palette.setCurrentColorGroup(QPalette::Disabled);
    if (option.state & QStyle::State_MouseOver) button.state |= QStyle::State_MouseOver;
    option.widget->style()->drawControl(QStyle::CE_PushButton, &button, painter, option.widget);
}

// Hinter dem Anzeigenamen blasser der technische Name, sofern er abweicht.
void FeatureDelegate::paintName(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QString name = index.data(nameRole).toString();
    const QString shown = index.data().toString();
    if (name.isEmpty() || name == shown) return;
    const int start = option.fontMetrics.horizontalAdvance(shown) + 16;
    const QRect rest = option.rect.adjusted(start, 0, -4, 0);
    if (rest.width() < 30) return;
    painter->save();
    QColor color = option.palette.color(option.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text);
    color.setAlphaF(0.5f);
    painter->setPen(color);
    painter->drawText(rest, Qt::AlignVCenter | Qt::AlignLeft, option.fontMetrics.elidedText(name, Qt::ElideRight, rest.width()));
    painter->restore();
}

QSize FeatureDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    return QStyledItemDelegate::sizeHint(option, index).expandedTo(QSize(0, option.fontMetrics.height() + 8));
}

FeaturePanel::FeaturePanel(QWidget* parent) : QWidget(parent), search(new QLineEdit), level(new QComboBox), module(new QComboBox), tree(new QTreeView), message(new QLabel), details(new QLabel) {
    search->setPlaceholderText(tr("Search"));
    search->setClearButtonEnabled(true);
    search->setAccessibleName(tr("Search features"));
    const QString levels[] = {tr("Beginner"), tr("Expert"), tr("Guru"), tr("All")};
    for (const QString& l : levels) level->addItem(l);
    level->setToolTip(tr("Visibility: who the camera intends a feature for"));
    level->setAccessibleName(tr("Visibility"));
    const std::pair<QString, gtw_module> modules[] = {{tr("Camera"), GTW_MODULE_CAMERA}, {tr("Producer"), GTW_MODULE_SYSTEM}, {tr("Interface"), GTW_MODULE_INTERFACE}, {tr("Device"), GTW_MODULE_DEVICE}, {tr("Stream"), GTW_MODULE_STREAM}};
    for (const auto& [text, m] : modules) module->addItem(text, m);
    module->setToolTip(tr("Camera or one of the producer's modules on the PC side"));
    module->setAccessibleName(tr("Module"));

    filter.setSourceModel(&model);
    tree->setModel(&filter);
    tree->setItemDelegate(&delegate);
    tree->setUniformRowHeights(true);
    tree->setAlternatingRowColors(true);
    QPalette palette = tree->palette();
    palette.setColor(QPalette::AlternateBase, palette.color(QPalette::Base).lighter(112));
    tree->setPalette(palette);
    tree->setEditTriggers(QAbstractItemView::EditKeyPressed);
    tree->setMouseTracking(true);
    tree->viewport()->installEventFilter(this);

    message->setWordWrap(true);
    message->setStyleSheet("background: #6e2b26; color: white; padding: 6px; border-radius: 3px;");
    message->hide();
    details->setWordWrap(true);
    details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    details->setMargin(6);
    auto* detailArea = new QScrollArea;
    detailArea->setWidget(details);
    detailArea->setWidgetResizable(true);

    auto* top = new QHBoxLayout;
    top->addWidget(search, 1);
    top->addWidget(level);
    top->addWidget(module);
    auto* splitter = new QSplitter(Qt::Vertical);
    splitter->addWidget(tree);
    splitter->addWidget(detailArea);
    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({600, 170});
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(message);
    layout->addWidget(splitter, 1);

    level->setCurrentIndex(std::clamp(QSettings().value("features/level", 0).toInt(), 0, 3));
    filter.setLevel(level->currentIndex());
    connect(level, &QComboBox::currentIndexChanged, this, [this](int l) {
        QSettings().setValue("features/level", l);
        filter.setLevel(l);
        refresh();
    });
    connect(module, &QComboBox::currentIndexChanged, this, [this] {
        loaded = false;
        load();
    });
    connect(search, &QLineEdit::textChanged, this, [this](const QString& text) {
        filter.setText(text);
        if (text.trimmed().isEmpty()) tree->collapseAll();
        else tree->expandAll();
        refresh();
    });
    connect(tree, &QTreeView::clicked, this, &FeaturePanel::activate);
    connect(tree, &QTreeView::activated, this, [this](const QModelIndex& index) {
        if (!tree->selectionModel()->currentIndex().data(nameRole).toString().isEmpty()) activate(index.siblingAtColumn(1));
    });
    connect(tree, &QTreeView::expanded, this, &FeaturePanel::refresh);
    connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, this, &FeaturePanel::describe);
    connect(&delegate, &FeatureDelegate::entered, this, &FeaturePanel::enter);
    connect(&refreshTimer, &QTimer::timeout, this, &FeaturePanel::refresh);
    refreshTimer.start(1000);
}

void FeaturePanel::setControl(CameraControl* next) {
    if (control) control->disconnect(this);
    control = next;
    loaded = false;
    values.clear();
    model.clear();
    message->hide();
    details->clear();
    setEnabled(control != nullptr);
    if (!control) return;
    connect(control, &CameraControl::catalogLoaded, this, [this](const std::shared_ptr<const FeatureCatalog>& c) {
        if (c->module == module->currentData().toInt()) fill(*c);
    });
    connect(control, &CameraControl::featuresRead, this, [this](const std::shared_ptr<const std::vector<FeatureSnapshot>>& list) {
        for (const FeatureSnapshot& f : *list) update(f);
        describe();
    });
    connect(control, &CameraControl::failed, this, &FeaturePanel::showMessage);
    connect(control, &CameraControl::succeeded, this, [this] {
        message->hide();
        refresh();
    });
    load();
}

void FeaturePanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    load();
    refresh();
}

// Erst laden, wenn jemand den Baum ansieht: Bei manchen Modulen kostet das Zeit.
void FeaturePanel::load() {
    if (!control || loaded || !isVisible()) return;
    loaded = true;
    values.clear();
    model.clear();
    details->clear();
    control->loadCatalog(module->currentData().toInt());
}

void FeaturePanel::fill(const FeatureCatalog& catalog) {
    values.clear();
    model.clear();
    // Erst fertig füllen, dann filtern: Zeile für Zeile verliert der rekursive Filter Kategorien.
    filter.setSourceModel(nullptr);
    model.setHorizontalHeaderLabels({tr("Feature"), tr("Value")});
    if (!catalog.error.isEmpty()) {
        filter.setSourceModel(&model);
        details->setText(tr("The producer offers no features for this module.") + "<br><br><small>" + catalog.error.toHtmlEscaped() + "</small>");
        return;
    }
    QHash<QString, QStandardItem*> categories;
    const auto addRow = [](QStandardItem* parent, const QString& text) {
        auto* name = new QStandardItem(text);
        auto* value = new QStandardItem;
        name->setEditable(false);
        value->setEditable(false);
        parent->appendRow({name, value});
        return std::pair(name, value);
    };
    const auto parentOf = [&](const std::string& name) {
        return categories.value(QString::fromStdString(name), model.invisibleRootItem());
    };
    for (const gtw::CategoryInfo& c : catalog.categories) {
        const auto [item, value] = addRow(parentOf(c.parent), QString::fromStdString(c.displayName));
        item->setData(QString::fromStdString(c.name + " " + c.displayName), searchRole);
        item->setToolTip(QString::fromStdString(c.description));
        QFont font = tree->font();
        font.setBold(true);
        item->setFont(font);
        categories[QString::fromStdString(c.name)] = item;
    }
    for (const FeatureNode& node : catalog.features) {
        const auto [item, value] = addRow(parentOf(node.info.category), QString::fromStdString(node.info.displayName));
        item->setData(QString::fromStdString(node.info.name), nameRole);
        item->setData(QString::fromStdString(node.info.name + " " + node.info.displayName), searchRole);
        item->setData(node.info.visibility, levelRole);
        item->setToolTip(QString::fromStdString(node.info.displayName + "\n" + node.info.name));
        values[QString::fromStdString(node.info.name)] = value;
        value->setData(QVariant::fromValue(Snapshot{{node.info, {}, {}, node.info.writable()}, node.selectors}), dataRole);
        update({node.info, {}, {}, node.info.writable()});
    }
    filter.setSourceModel(&model);
    // Der Wert bleibt so bei jeder Breite sichtbar.
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    tree->header()->resizeSection(1, 175);
    if (!search->text().trimmed().isEmpty()) tree->expandAll();
    refresh();
}

void FeaturePanel::update(const FeatureSnapshot& f) {
    const QString name = QString::fromStdString(f.info.name);
    QStandardItem* value = values.value(name);
    // Ein offenes Eingabefeld bekäme sonst mitten im Tippen einen neuen Text.
    if (!value || delegate.editing() == name) return;
    if (sliding.isValid() && QModelIndex(sliding).siblingAtColumn(0).data(nameRole).toString() == name) return;
    Snapshot s = value->data(dataRole).value<Snapshot>();
    s.f = f;
    value->setData(QVariant::fromValue(s), dataRole);
    const QString text = shownText(f);
    if (value->text() != text) value->setText(text);
    const bool editable = isEditable(f);
    if (value->isEditable() != editable) value->setEditable(editable);
    QStandardItem* item = value->parent() ? value->parent()->child(value->row(), 0) : model.item(value->row(), 0);
    if (item->data(accessRole).toInt() != f.info.access || !item->data(accessRole).isValid()) item->setData(f.info.access, accessRole);
    const QBrush brush = this->palette().brush(f.info.available() ? QPalette::Active : QPalette::Disabled, QPalette::Text);
    if (item->foreground() != brush) item->setForeground(brush);
    const QBrush valueBrush = this->palette().brush(editable ? QPalette::Active : QPalette::Disabled, QPalette::Text);
    if (value->foreground() != valueBrush) value->setForeground(valueBrush);
}

// Der Regler ist nur gezeichnet, die Maus bedient ihn hier. Der übrige Teil des Felds öffnet wie sonst die Eingabe.
bool FeaturePanel::eventFilter(QObject* object, QEvent* event) {
    const bool press = event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick;
    if (!press && !sliding.isValid()) return QWidget::eventFilter(object, event);
    if (press) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QModelIndex index = tree->indexAt(mouse->position().toPoint());
        if (mouse->button() != Qt::LeftButton || index.column() != 1 || !hasSlider(index.data(dataRole).value<Snapshot>().f)) return false;
        if (!FeatureDelegate::sliderRect(tree->visualRect(index)).adjusted(-3, -2, 3, 2).contains(mouse->position().toPoint())) return false;
        tree->setFocus();  // beendet eine offene Eingabe
        tree->setCurrentIndex(index);
        sliding = index;
        slide(mouse->position(), false);
        return true;
    }
    if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease) {
        const bool finished = event->type() == QEvent::MouseButtonRelease;
        slide(static_cast<QMouseEvent*>(event)->position(), finished);
        if (finished) sliding = QModelIndex();
        return true;
    }
    return QWidget::eventFilter(object, event);
}

void FeaturePanel::slide(QPointF pos, bool finished) {
    Snapshot s = sliding.data(dataRole).value<Snapshot>();
    const QString name = QString::fromStdString(s.f.info.name);
    QStandardItem* item = values.value(name);
    if (!item || !control) return;
    // Rand des Griffs abziehen, damit sich beide Enden erreichen lassen
    const QRectF r = QRectF(FeatureDelegate::sliderRect(tree->visualRect(sliding))).adjusted(7, 0, -7, 0);
    const double v = ValueScale::of(s.f.info).value((pos.x() - r.left()) / std::max(1.0, r.width()));
    const bool isInt = s.f.info.type == GTW_TYPE_INT;
    const std::string text = isInt ? std::to_string(static_cast<int64_t>(std::llround(v))) : QString::number(v, 'g', 12).toStdString();
    const bool different = text != s.f.value;
    if (different) {
        s.f.value = text;
        item->setData(QVariant::fromValue(s), dataRole);
        item->setText(shownText(s.f));
    }
    // Wofür die Aufnahme anhalten muss, erst beim Loslassen schreiben.
    const bool live = s.f.info.writable();
    if (live ? different : finished) control->setFeature(name, isInt ? QVariant(static_cast<qlonglong>(std::llround(v))) : QVariant(v));
}

// Nur die sichtbaren Zeilen lesen, bei Kameras mit hunderten Features wäre alles zu langsam.
void FeaturePanel::refresh() {
    if (!control || !isVisible() || values.isEmpty()) return;
    QStringList names;
    const int bottom = tree->viewport()->height();
    for (QModelIndex i = tree->indexAt(QPoint(0, 0)); i.isValid() && tree->visualRect(i).top() <= bottom; i = tree->indexBelow(i)) {
        const QString name = i.siblingAtColumn(0).data(nameRole).toString();
        if (!name.isEmpty()) names << name;
    }
    const QString selected = tree->currentIndex().siblingAtColumn(0).data(nameRole).toString();
    if (!selected.isEmpty() && !names.contains(selected)) names << selected;
    if (!names.isEmpty()) control->readFeatures(names);
}

void FeaturePanel::activate(const QModelIndex& index) {
    if (index.column() != 1 || !control) return;
    const FeatureSnapshot f = index.data(dataRole).value<Snapshot>().f;
    if (!isCommand(f)) {
        if (isEditable(f)) tree->edit(index);
        return;
    }
    if (!f.info.available()) return;
    const QString name = QString::fromStdString(f.info.name);
    if (!isDangerousCommand(name)) return control->execute(name);
    auto* box = new QMessageBox(QMessageBox::Question, tr("Execute command"), tr("Really execute %1?").arg(name), QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setInformativeText(QString::fromStdString(f.info.description));
    const QPushButton* yes = box->addButton(tr("Execute"), QMessageBox::AcceptRole);
    box->setDefaultButton(box->addButton(tr("Cancel"), QMessageBox::RejectRole));
    connect(box, &QMessageBox::buttonClicked, this, [this, yes, name](const QAbstractButton* clicked) {
        if (static_cast<const void*>(clicked) == yes && control) control->execute(name);
    });
    box->open();
}

void FeaturePanel::enter(const QString& name, const QString& text) {
    const QStandardItem* item = values.value(name);
    if (!item || !control) return;
    const gtw::FeatureInfo info = item->data(dataRole).value<Snapshot>().f.info;
    const QVariant value = info.type == GTW_TYPE_BOOL ? QVariant(text == "true") : info.type == GTW_TYPE_ENUM ? QVariant(text) : parseFeature(info, text);
    if (!value.isValid()) return showMessage(tr("%1: \"%2\" is not a valid input.").arg(name, text));
    control->setFeature(name, value);
}

void FeaturePanel::describe() {
    const QModelIndex index = tree->currentIndex().siblingAtColumn(1);
    const Snapshot s = index.data(dataRole).value<Snapshot>();
    const gtw::FeatureInfo& i = s.f.info;
    if (i.name.empty()) return;
    const auto html = [](const std::string& text) { return QString::fromStdString(text).toHtmlEscaped(); };
    QStringList facts{typeText(i.type), s.f.pausable && !i.writable() && i.available() ? tr("writable, briefly pauses acquisition") : accessText(i.access)};
    if (i.hasRange && i.type == GTW_TYPE_INT) {
        const auto number = [&](int64_t v) { return featureText({i, std::to_string(v), {}, false}); };
        facts << tr("%1 to %2").arg(number(i.intMin), number(i.intMax));
        if (i.intInc > 1) facts << tr("increment %1").arg(i.intInc);
    }
    if (i.hasRange && i.type == GTW_TYPE_FLOAT) facts << tr("%1 to %2 %3").arg(i.floatMin, 0, 'g', 8).arg(i.floatMax, 0, 'g', 8).arg(html(i.unit));
    QString text = "<b>" + html(i.name) + "</b><br><small>" + facts.join(QStringLiteral(" \u00B7 ")) + "</small><br>" + html(i.description);
    if (!s.selectors.empty()) {
        QStringList names;
        for (const std::string& n : s.selectors) names << html(n) + (values.contains(QString::fromStdString(n)) ? " = " + values[QString::fromStdString(n)]->text().toHtmlEscaped() : QString());
        text += "<br><i>" + tr("Applies to %1").arg(names.join(", ")) + "</i>";
    }
    if (details->text() != text) details->setText(text);
}

void FeaturePanel::showMessage(const QString& text) {
    message->setText(text);
    message->show();
}
