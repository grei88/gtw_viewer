/**
 * @file discoverydialog.cpp
 * @brief Umsetzung von DiscoveryDialog.
 */
#include "discoverydialog.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

const QColor good(110, 200, 130);
const QColor bad(235, 120, 105);

QString statusText(gtw_access_status s) {
    switch (s) {
    case GTW_STATUS_READ_WRITE: return DiscoveryDialog::tr("available");
    case GTW_STATUS_READ_ONLY: return DiscoveryDialog::tr("read only");
    case GTW_STATUS_NO_ACCESS: return DiscoveryDialog::tr("not reachable");
    case GTW_STATUS_BUSY: return DiscoveryDialog::tr("in use");
    case GTW_STATUS_OPEN_READ_WRITE:
    case GTW_STATUS_OPEN_READ_ONLY: return DiscoveryDialog::tr("already open");
    default: return DiscoveryDialog::tr("unknown");
    }
}

QTreeWidget* makeList(const QStringList& columns) {
    auto* list = new QTreeWidget;
    list->setHeaderLabels(columns);
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setAlternatingRowColors(true);
    QPalette palette = list->palette();  // Fusion leitet die Farbe sonst aus der Akzentfarbe ab
    palette.setColor(QPalette::AlternateBase, palette.color(QPalette::Base).lighter(118));
    list->setPalette(palette);
    return list;
}

QWidget* titled(const QString& title, QWidget* content) {
    auto* box = new QWidget;
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(title)));
    layout->addWidget(content);
    return box;
}

}

DiscoveryDialog::DiscoveryDialog(Discovery* d, QWidget* parent)
    : QDialog(parent), discovery(d), producerList(makeList({tr("Producer"), tr("Technology"), tr("Version"), tr("Result")})),
      cameraList(makeList({tr("Model"), tr("Serial number"), tr("Name"), tr("Technology"), tr("Status"), tr("Producer")})), status(new QLabel) {
    discovery->setParent(this);
    setWindowTitle(tr("Find camera"));
    resize(1000, 560);

    auto* splitter = new QSplitter(Qt::Vertical);
    splitter->addWidget(titled(tr("Cameras"), cameraList));
    splitter->addWidget(titled(tr("Producers (unchecked ones are never loaded)"), producerList));
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);

    auto* buttons = new QDialogButtonBox;
    buttons->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    searchButton = buttons->addButton(tr("Search again"), QDialogButtonBox::ActionRole);
    QPushButton* addButton = buttons->addButton(tr("Add producer …"), QDialogButtonBox::ActionRole);
    openButton = buttons->addButton(tr("Open"), QDialogButtonBox::AcceptRole);
    for (QAbstractButton* b : buttons->buttons()) static_cast<QPushButton*>(b)->setAutoDefault(b == openButton);
    openButton->setDefault(true);
    cameraList->setFocus();
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(status);
    layout->addWidget(buttons);

    for (size_t i = 0; i < discovery->producers().size(); ++i) updateProducer(static_cast<int>(i));
    connect(discovery, &Discovery::changed, this, [this](int index) {
        updateProducer(index);
        updateCameras();
    });
    connect(discovery, &Discovery::finished, this, &DiscoveryDialog::updateState);
    connect(producerList, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (updating || column != 0) return;
        discovery->setEnabled(static_cast<size_t>(producerList->indexOfTopLevelItem(item)), item->checkState(0) == Qt::Checked);
        save();
    });
    connect(cameraList, &QTreeWidget::itemSelectionChanged, this, &DiscoveryDialog::updateState);
    connect(cameraList, &QTreeWidget::itemDoubleClicked, this, &DiscoveryDialog::accept);
    connect(searchButton, &QPushButton::clicked, discovery, &Discovery::scan);
    connect(addButton, &QPushButton::clicked, this, &DiscoveryDialog::addProducer);
    connect(buttons, &QDialogButtonBox::accepted, this, &DiscoveryDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(this, &QDialog::finished, discovery, &Discovery::cancel);

    producerList->header()->setSectionResizeMode(QHeaderView::Interactive);
    const int producerWidths[] = {260, 80, 130};
    const int cameraWidths[] = {200, 130, 150, 80, 110};
    for (int i = 0; i < 3; ++i) producerList->setColumnWidth(i, producerWidths[i]);
    for (int i = 0; i < 5; ++i) cameraList->setColumnWidth(i, cameraWidths[i]);
    discovery->scan();
    updateState();
}

Discovery* DiscoveryDialog::savedDiscovery() {
    const QSettings settings;
    QStringList paths = Discovery::installedProducers();
    for (const QString& extra : settings.value("producers/extra").toStringList())
        if (!paths.contains(extra, Qt::CaseInsensitive) && QFileInfo::exists(extra)) paths << extra;
    return new Discovery(QCoreApplication::applicationFilePath(), paths, settings.value("producers/disabled").toStringList());
}

void DiscoveryDialog::save() const {
    QStringList disabled;
    for (const Producer& p : discovery->producers())
        if (!p.enabled) disabled << p.path;
    QSettings().setValue("producers/disabled", disabled);
}

void DiscoveryDialog::updateProducer(int index) {
    const Producer& p = discovery->producers()[static_cast<size_t>(index)];
    updating = true;
    while (producerList->topLevelItemCount() <= index) producerList->addTopLevelItem(new QTreeWidgetItem);
    QTreeWidgetItem* item = producerList->topLevelItem(index);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    item->setCheckState(0, p.enabled ? Qt::Checked : Qt::Unchecked);
    item->setText(0, QFileInfo(p.path).fileName());
    item->setToolTip(0, p.path);
    item->setText(1, p.type);
    item->setText(2, p.version);
    QString text;
    QBrush color = palette().text();
    switch (p.state) {
    case Producer::State::idle: text = p.enabled ? QString() : tr("disabled"); break;
    case Producer::State::waiting: text = tr("waiting"); break;
    case Producer::State::scanning: text = tr("searching …"); break;
    case Producer::State::done:
        text = p.cameras.empty() ? tr("no camera") : p.cameras.size() == 1 ? tr("1 camera") : tr("%1 cameras").arg(p.cameras.size());
        if (!p.cameras.empty()) color = good;
        break;
    case Producer::State::failed:
        text = p.message;
        text.remove("LoadLibrary " + p.path + ": ");  // der Pfad steht schon im Tooltip
        color = bad;
        break;
    }
    item->setText(3, text);
    item->setToolTip(3, text);
    item->setForeground(3, color);
    updating = false;
}

void DiscoveryDialog::updateCameras() {
    const QTreeWidgetItem* selected = cameraList->currentItem();
    const QString previous = selected ? selected->data(0, Qt::UserRole).toString() : QString();
    // Eine von Hand getroffene Wahl des Producers bleibt, wenn die Liste neu aufgebaut wird.
    QHash<QString, QString> routes;
    for (const FoundCamera& c : cameras) routes[QString::fromStdString(c.routes.front().info.model + c.routes.front().info.serial)] = QString::fromStdString(c.routes[c.selected].info.producer + c.routes[c.selected].info.interfaceId);
    cameras = discovery->cameras();
    cameraList->clear();
    for (size_t i = 0; i < cameras.size(); ++i) {
        FoundCamera& c = cameras[i];
        const QString key = QString::fromStdString(c.routes.front().info.model + c.routes.front().info.serial);
        for (size_t r = 0; r < c.routes.size(); ++r)
            if (routes.value(key) == QString::fromStdString(c.routes[r].info.producer + c.routes[r].info.interfaceId)) c.selected = r;
        auto* item = new QTreeWidgetItem(cameraList);
        item->setData(0, Qt::UserRole, key);
        const auto show = [this, i, item] {
            const gtw::CameraInfo& info = cameras[i].routes[cameras[i].selected].info;
            const std::string columns[] = {info.model, info.serial, info.userName, info.tlType};
            for (int k = 0; k < 4; ++k) item->setText(k, QString::fromStdString(columns[k]));
            item->setText(4, statusText(info.status));
            item->setForeground(4, info.status == GTW_STATUS_READ_WRITE ? good : bad);
            item->setToolTip(0, QString::fromStdString(info.vendor + "\n" + info.id + "\n" + info.interfaceId));
        };
        show();
        if (c.routes.size() == 1) {
            item->setText(5, c.routes.front().producerName());
        } else {
            auto* box = new QComboBox;
            for (const CameraRoute& r : c.routes) {
                box->addItem(r.producerName());
                box->setItemData(box->count() - 1, QString::fromStdString(r.info.interfaceId), Qt::ToolTipRole);
            }
            box->setCurrentIndex(static_cast<int>(c.selected));
            connect(box, &QComboBox::currentIndexChanged, this, [this, i, show](int index) {
                cameras[i].selected = static_cast<size_t>(index);
                show();
            });
            cameraList->setItemWidget(item, 5, box);
        }
        if (key == previous || (previous.isEmpty() && i == 0)) cameraList->setCurrentItem(item);
    }
    updateState();
}

void DiscoveryDialog::updateState() {
    const bool running = discovery->isRunning();
    if (running) status->setText(tr("Searching: %1").arg(QFileInfo(discovery->producers()[static_cast<size_t>(std::max(0, discovery->currentIndex()))].path).fileName()));
    else if (discovery->producers().empty()) status->setText(tr("No producer found. Check GENICAM_GENTL64_PATH or add a .cti file."));
    else status->setText(cameras.empty() ? tr("No camera found") : tr("Search finished"));
    searchButton->setEnabled(!running);
    openButton->setEnabled(cameraList->currentItem() != nullptr);
}

void DiscoveryDialog::accept() {
    const int row = cameraList->indexOfTopLevelItem(cameraList->currentItem());
    if (row < 0) return;
    const FoundCamera camera = cameras[static_cast<size_t>(row)];
    // Erst die Suche beenden: Ein Suchprozess darf die Kamera beim Öffnen nicht mehr belegen.
    QDialog::accept();
    emit chosen(camera);
}

void DiscoveryDialog::addProducer() {
    const QString path = QDir::toNativeSeparators(QFileDialog::getOpenFileName(this, tr("Add producer"), {}, tr("GenTL producers (*.cti)")));
    if (path.isEmpty() || !discovery->add(path)) return;
    QSettings settings;
    settings.setValue("producers/extra", settings.value("producers/extra").toStringList() << path);
}
