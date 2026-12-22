/**
 * @file discovery.cpp
 * @brief Umsetzung der Kamerasuche.
 */
#include "discovery.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

// Producer schreiben selbst nach stdout, deshalb steht das Ergebnis in einer eigenen, markierten Zeile.
constexpr char marker[] = "\n@gtw_viewer_scan@";

QString text(const std::string& s) { return QString::fromStdString(s); }
QString text(const char* s) { return QString::fromUtf8(s); }

QString explain(const QProcess& process) {
    if (process.error() == QProcess::FailedToStart) return QObject::tr("Search process does not start: %1").arg(process.errorString());
    if (process.exitStatus() == QProcess::CrashExit) return QObject::tr("Producer crashed");
    return QObject::tr("Producer terminated the process (code %1)").arg(process.exitCode());
}

}

QJsonObject CameraRoute::toJson() const {
    return {{"producer", text(info.producer)}, {"id", text(info.id)}, {"interface", text(info.interfaceId)}, {"vendor", text(info.vendor)},
            {"model", text(info.model)}, {"serial", text(info.serial)}, {"version", text(info.version)}, {"name", text(info.userName)},
            {"type", text(info.tlType)}, {"status", info.status}};
}

CameraRoute CameraRoute::fromJson(const QJsonObject& json) {
    const auto get = [&](const char* key) { return json[QLatin1String(key)].toString().toStdString(); };
    CameraRoute r;
    r.info.producer = get("producer");
    r.info.id = get("id");
    r.info.interfaceId = get("interface");
    r.info.vendor = get("vendor");
    r.info.model = get("model");
    r.info.serial = get("serial");
    r.info.version = get("version");
    r.info.userName = get("name");
    r.info.tlType = get("type");
    r.info.status = json["status"].toInt();
    return r;
}

QString CameraRoute::producerName() const { return QFileInfo(text(info.producer)).fileName(); }

std::vector<FoundCamera> groupCameras(const std::vector<CameraRoute>& routes) {
    std::vector<FoundCamera> result;
    for (const CameraRoute& r : routes) {
        const auto same = [&](const FoundCamera& c) {
            const gtw::CameraInfo& a = c.routes.front().info;
            // Zwei Treffer desselben Producers sind zwei Wege im Netz, auch die gehören zusammen.
            return !r.info.serial.empty() && a.serial == r.info.serial && text(a.model).compare(text(r.info.model), Qt::CaseInsensitive) == 0;
        };
        const auto it = std::find_if(result.begin(), result.end(), same);
        if (it != result.end()) it->routes.push_back(r);
        else result.push_back({{r}});
    }
    // Vorgewählt ist der erste Weg, der frei ist.
    for (FoundCamera& c : result)
        for (size_t i = c.routes.size(); i-- > 0;)
            if (c.routes[i].info.status == GTW_STATUS_READ_WRITE) c.selected = i;
    return result;
}

Discovery::Discovery(QString p, const QStringList& paths, const QStringList& disabled, QObject* parent) : QObject(parent), program(std::move(p)) {
    for (const QString& path : paths) {
        Producer entry;
        entry.path = path;
        entry.enabled = !disabled.contains(path, Qt::CaseInsensitive);
        list.push_back(entry);
    }
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, [this] { complete(tr("No response after %1 s").arg(limit / 1000.0)); });
}

Discovery::~Discovery() { cancel(); }

QStringList Discovery::installedProducers() {
    QStringList result;
    for (const QString& dir : qEnvironmentVariable("GENICAM_GENTL64_PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts))
        for (const QFileInfo& file : QDir(dir.trimmed()).entryInfoList({"*.cti"}, QDir::Files, QDir::Name)) {
            const QString path = QDir::toNativeSeparators(file.absoluteFilePath());
            if (!result.contains(path, Qt::CaseInsensitive)) result << path;
        }
    return result;
}

void Discovery::setEnabled(size_t index, bool on) {
    Producer& p = list[index];
    if (p.enabled == on) return;
    p.enabled = on;
    if (on) {
        p.state = Producer::State::waiting;
    } else {
        p.state = Producer::State::idle;
        p.cameras.clear();
        p.message.clear();
    }
    if (!on && current == static_cast<int>(index)) return complete({});
    emit changed(static_cast<int>(index));
    if (on && current < 0) next();
}

bool Discovery::add(const QString& path) {
    for (const Producer& p : list)
        if (p.path.compare(path, Qt::CaseInsensitive) == 0) return false;
    Producer p;
    p.path = path;
    p.state = Producer::State::waiting;
    list.push_back(p);
    emit changed(static_cast<int>(list.size()) - 1);
    if (current < 0) next();
    return true;
}

void Discovery::scan() {
    cancel();
    for (size_t i = 0; i < list.size(); ++i) {
        if (!list[i].enabled) continue;
        list[i].state = Producer::State::waiting;
        list[i].cameras.clear();
        list[i].message.clear();
        emit changed(static_cast<int>(i));
    }
    next();
}

void Discovery::cancel() {
    timer.stop();
    current = -1;
    for (Producer& p : list)
        if (p.state == Producer::State::waiting || p.state == Producer::State::scanning) p.state = Producer::State::idle;
    if (!process) return;
    process->disconnect(this);
    process->kill();
    process->waitForFinished(2000);
    process->deleteLater();
    process = nullptr;
}

void Discovery::next() {
    current = -1;
    for (size_t i = 0; i < list.size() && current < 0; ++i)
        if (list[i].enabled && list[i].state == Producer::State::waiting) current = static_cast<int>(i);
    if (current < 0) {
        emit finished();
        return;
    }
    Producer& p = list[static_cast<size_t>(current)];
    p.state = Producer::State::scanning;
    output.clear();
    process = new QProcess(this);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::readyReadStandardOutput, this, &Discovery::receive);
    connect(process, &QProcess::finished, this, [this] {
        receive();
        if (process) complete(explain(*process));
    });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) complete(explain(*process));
    });
    emit changed(current);
    timer.start(limit);
    process->start(program, {"--scan", p.path});
}

void Discovery::receive() {
    if (!process) return;
    output += process->readAllStandardOutput();
    const qsizetype begin = output.indexOf(marker);
    if (begin < 0) return;
    const qsizetype start = begin + static_cast<qsizetype>(sizeof marker) - 1;
    const qsizetype end = output.indexOf('\n', start);
    if (end < 0) return;
    const QJsonObject json = QJsonDocument::fromJson(output.mid(start, end - start)).object();
    Producer& p = list[static_cast<size_t>(current)];
    p.type = json["type"].toString();
    p.version = json["version"].toString();
    p.cameras.clear();
    for (const QJsonValue& c : json["cameras"].toArray()) p.cameras.push_back(CameraRoute::fromJson(c.toObject()));
    complete(json["error"].toString());
}

// Beendet die laufende Suche. Ein Text ist ein Fehler.
void Discovery::complete(const QString& problem) {
    const int index = current;
    timer.stop();
    QProcess* old = std::exchange(process, nullptr);
    if (old) {
        // Das Ergebnis ist da oder kommt nicht mehr. Manche Producer hängen beim Entladen, deshalb nicht warten.
        old->disconnect(this);
        connect(old, &QProcess::finished, old, &QObject::deleteLater);
        if (old->state() == QProcess::NotRunning) old->deleteLater();
        else old->kill();
        old->waitForFinished(2000);  // der nächste Producer soll die Kamera nicht mehr belegt finden
    }
    if (index < 0) return;
    Producer& p = list[static_cast<size_t>(index)];
    if (p.enabled) {
        p.state = problem.isEmpty() ? Producer::State::done : Producer::State::failed;
        p.message = problem;
    }
    emit changed(index);
    next();
}

std::vector<FoundCamera> Discovery::cameras() const {
    std::vector<CameraRoute> routes;
    for (const Producer& p : list)
        if (p.enabled) routes.insert(routes.end(), p.cameras.begin(), p.cameras.end());
    return groupCameras(routes);
}

void scanProducer(const QString& cti) {
#ifdef _WIN32
    // Keine Dialoge bei fehlenden DLLs oder Abstürzen.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
    QJsonObject result;
    gtw_system* system = nullptr;
    const std::string path = cti.toStdString();
    if (gtw_system_open(path.c_str(), &system) != GTW_OK) {
        result["error"] = text(gtw_last_error());
    } else {
        gtw_system_info tl{};
        tl.struct_size = sizeof tl;
        if (gtw_system_get_info(system, &tl) == GTW_OK) {
            result["type"] = text(tl.tl_type);
            result["version"] = text(tl.version);
        }
        size_t count = 0;
        if (gtw_system_refresh(system, 1000, &count) != GTW_OK) result["error"] = text(gtw_last_error());
        QJsonArray cameras;
        for (size_t i = 0; i < count; ++i) {
            gtw_camera_info c{};
            c.struct_size = sizeof c;
            if (gtw_system_camera_info(system, i, &c) != GTW_OK) continue;
            CameraRoute r;
            r.info = {path, c.id, c.interface_id, c.vendor, c.model, c.serial, c.version, c.user_name, c.tl_type, c.access_status, {}, {}, {}};
            cameras.append(r.toJson());
        }
        result["cameras"] = cameras;
    }
    const QByteArray line = marker + QJsonDocument(result).toJson(QJsonDocument::Compact) + "\n";
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
    gtw_system_close(system);
    std::_Exit(0);  // ohne die Aufräumarbeiten des Producers beim Entladen
}
