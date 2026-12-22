/**
 * @file cameracontrol.cpp
 * @brief Umsetzung von CameraControl.
 */
#include "cameracontrol.h"

#include "camerasource.h"

#include <algorithm>
#include <utility>

namespace {

struct RoleNames {
    Role role;
    std::vector<const char*> names;  // der erste vorhandene gilt
};

// Zuerst der Name nach SFNC, danach ältere Bezeichnungen.
const std::vector<RoleNames>& roleNames() {
    static const std::vector<RoleNames> list = {
        {Role::exposure, {"ExposureTime", "ExposureTimeAbs", "ExposureTimeRaw"}},
        {Role::exposureAuto, {"ExposureAuto"}},
        {Role::frameRate, {"AcquisitionFrameRate", "AcquisitionFrameRateAbs"}},
        {Role::frameRateEnable, {"AcquisitionFrameRateEnable", "AcquisitionFrameRateEnabled"}},
        {Role::gainSelector, {"GainSelector"}},
        {Role::gain, {"Gain", "GainAbs", "GainRaw"}},
        {Role::gainAuto, {"GainAuto"}},
        {Role::triggerSelector, {"TriggerSelector"}},
        {Role::triggerMode, {"TriggerMode"}},
        {Role::triggerSource, {"TriggerSource"}},
        {Role::triggerActivation, {"TriggerActivation"}},
        {Role::triggerSoftware, {"TriggerSoftware"}},
        {Role::pixelFormat, {"PixelFormat"}},
    };
    return list;
}

// Ein fehlendes Feature ist normal, eine gestörte Verbindung nicht.
bool isMissing(const gtw::Error& e) { return e.status() != GTW_ERR_IO && e.status() != GTW_ERR_TIMEOUT && e.status() != GTW_ERR_ACCESS_DENIED; }

bool describe(gtw::Camera& camera, const char* name, gtw::FeatureInfo& info) {
    try {
        info = camera.info(name);
        return info.available();
    } catch (const gtw::Error& e) {
        if (!isMissing(e)) throw;
        return false;
    }
}

std::string nameOf(gtw::Camera& camera, Role role) {
    gtw::FeatureInfo info;
    for (const RoleNames& r : roleNames())
        if (r.role == role)
            for (const char* name : r.names)
                if (describe(camera, name, info)) return name;
    throw gtw::Error(GTW_ERR_NOT_AVAILABLE, "The camera currently does not offer this setting");
}

FeatureValue readValue(gtw::Camera& camera, const gtw::FeatureInfo& info) {
    FeatureValue v;
    v.info = info;
    if (!info.available()) return v;
    if (info.type == GTW_TYPE_ENUM) v.entries = camera.entries(info.name);
    if (!info.readable()) return v;
    if (info.type == GTW_TYPE_INT || info.type == GTW_TYPE_FLOAT) v.number = camera.get<double>(info.name);
    if (info.type == GTW_TYPE_BOOL) v.flag = camera.get<bool>(info.name);
    if (info.type == GTW_TYPE_ENUM) v.text = camera.get<std::string>(info.name);
    return v;
}

int toInt(int64_t v) { return static_cast<int>(std::clamp<int64_t>(v, 0, 1 << 30)); }

RoiAxis readAxis(gtw::Camera& camera, const char* size, const char* offset, std::initializer_list<const char*> totals) {
    RoiAxis a;
    gtw::FeatureInfo info;
    if (!describe(camera, size, info) || info.type != GTW_TYPE_INT) return a;
    a.minSize = std::max(1, toInt(info.intMin));
    a.sizeStep = std::max(1, toInt(info.intInc));
    a.total = toInt(info.intMax);
    gtw::FeatureInfo position;
    const bool movable = describe(camera, offset, position) && position.type == GTW_TYPE_INT;
    if (movable) a.posStep = std::max(1, toInt(position.intInc));
    // Der Höchstwert der Größe hängt meist vom Offset ab, WidthMax nicht.
    bool known = false;
    for (const char* name : totals)
        if (!known && describe(camera, name, info) && info.readable()) {
            const int total = toInt(camera.get<int64_t>(name));
            known = total >= a.minSize;
            if (known) a.total = total;
        }
    if (!known && movable) a.total += toInt(camera.get<int64_t>(offset));
    return a;
}

RoiLimits readLimits(gtw::Camera& camera) {
    return {readAxis(camera, "Width", "OffsetX", {"WidthMax", "SensorWidth"}), readAxis(camera, "Height", "OffsetY", {"HeightMax", "SensorHeight"})};
}

int readOffset(gtw::Camera& camera, const char* name) {
    gtw::FeatureInfo info;
    return describe(camera, name, info) && info.readable() ? toInt(camera.get<int64_t>(name)) : 0;
}

Roi readRoi(gtw::Camera& camera) {
    return {readOffset(camera, "OffsetX"), readOffset(camera, "OffsetY"), toInt(camera.get<int64_t>("Width")), toInt(camera.get<int64_t>("Height"))};
}

void setIfPresent(gtw::Camera& camera, const char* name, int value) {
    gtw::FeatureInfo info;
    if (describe(camera, name, info) && (info.writable() || value != readOffset(camera, name))) camera.set(name, value);
}

/// @brief Register während einer Abfrage nur einmal lesen. Danach wieder aus, sonst bliebe ein Verbindungsverlust unbemerkt.
struct CacheScope {
    explicit CacheScope(gtw::Camera& c) : camera(c) { camera.cache(GTW_INFINITE); }
    ~CacheScope() { gtw_set_cache(camera.get(), 0); }
    CacheScope(const CacheScope&) = delete;
    CacheScope& operator=(const CacheScope&) = delete;
    gtw::Camera& camera;
};

}

CameraState readCameraState(gtw::Camera& camera) {
    const CacheScope cache(camera);
    CameraState state;
    for (const RoleNames& r : roleNames())
        for (const char* name : r.names) {
            gtw::FeatureInfo info;
            if (!describe(camera, name, info)) {
                if (info.access == GTW_FEATURE_NOT_AVAILABLE) state.features.try_emplace(r.role, readValue(camera, info));
                continue;
            }
            try {
                state.features.insert_or_assign(r.role, readValue(camera, info));
            } catch (const gtw::Error& e) {
                if (!isMissing(e)) throw;
            }
            break;
        }
    gtw::FeatureInfo info;
    if (!describe(camera, "Width", info) || !describe(camera, "Height", info)) return state;
    state.limits = readLimits(camera);
    state.roi = readRoi(camera);
    return state;
}

void applyRoi(gtw::Camera& camera, const Roi& wanted) {
    const Roi before = readRoi(camera);
    Roi roi = snapRoi(wanted, readLimits(camera));
    if (before.width != roi.width || before.height != roi.height) {
        setIfPresent(camera, "OffsetX", 0);
        setIfPresent(camera, "OffsetY", 0);
        camera.set("Width", roi.width);
        camera.set("Height", roi.height);
        // Manche Kameras ändern mit der Größe auch die Schrittweite der Lage.
        const Roi moved = snapRoi(roi, readLimits(camera));
        roi.x = moved.x;
        roi.y = moved.y;
    }
    setIfPresent(camera, "OffsetX", roi.x);
    setIfPresent(camera, "OffsetY", roi.y);
}

CameraControl::CameraControl(Session& s, QObject* parent) : QObject(parent), session(s) {
    session.setPrepareAction([this](FrameSource& source, bool again) {
        auto* camera = dynamic_cast<CameraSource*>(&source);
        if (!camera) return;
        if (again) restore(camera->camera());
        // Während der Aufnahme sieht Gesperrtes genauso aus wie nur Lesbares. Deshalb vorher nachsehen.
        const CacheScope cache(camera->camera());
        writableIdle.clear();
        for (const gtw::FeatureInfo& f : camera->camera().features())
            if (f.writable()) writableIdle.insert(f.name);
    });
}

// Führt action im Thread der Sitzung aus und liest danach neu.
void CameraControl::post(std::function<void(gtw::Camera&)> action) {
    const int version = ++writes;
    session.run([this, version, action = std::move(action)](FrameSource* source) {
        auto* camera = dynamic_cast<CameraSource*>(source);
        if (!camera) return;
        try {
            action(camera->camera());
            emit succeeded();
        } catch (const std::exception& e) {
            emit failed(QString::fromUtf8(e.what()));
        }
        publish(camera->camera(), version);
    });
}

// Die Kamera kann danach geschlossen sein.
void CameraControl::publish(gtw::Camera& camera, int version) {
    std::shared_ptr<const CameraState> state;
    try {
        state = std::make_shared<const CameraState>(readCameraState(camera));
        // Mitten im Abriss können einzelne Features fehlen. So ein Stand darf nicht der gemerkte werden.
        camera.get<int64_t>("Width");
        last = std::chrono::steady_clock::now() < forgetUntil ? CameraState{} : *state;
    } catch (const std::exception&) {
        session.checkConnection();
        return;
    }
    // Inzwischen kann die Oberfläche schon wieder etwas geändert haben, dann käme hier ein alter Wert zurück.
    QMetaObject::invokeMethod(this, [this, state, version] {
        if (version == writes) emit changed(state);
    }, Qt::QueuedConnection);
}

void CameraControl::refresh() {
    if (refreshing.exchange(true)) return;
    session.run([this, version = writes](FrameSource* source) {
        if (auto* camera = dynamic_cast<CameraSource*>(source)) publish(camera->camera(), version);
        refreshing = false;
    });
}

void CameraControl::set(Role role, const QVariant& value) {
    bool first = false;
    {
        const std::lock_guard lock(mutex);
        first = !pending.contains(static_cast<int>(role));
        pending[static_cast<int>(role)] = value;
    }
    if (!first) return;  // ein wartender Auftrag schreibt gleich diesen Wert
    post([this, role](gtw::Camera& camera) {
        QVariant latest;
        {
            const std::lock_guard lock(mutex);
            latest = pending.take(static_cast<int>(role));
        }
        const std::string name = nameOf(camera, role);
        write(camera, name, [&] {
            // Regler und Kamera runden verschieden, deshalb auf den nächsten zulässigen Wert.
            const gtw::FeatureInfo info = camera.info(name);
            if (info.type == GTW_TYPE_FLOAT) return camera.set(name, std::clamp(latest.toDouble(), info.floatMin, info.floatMax));
            if (info.type == GTW_TYPE_INT) {
                const int64_t step = std::max<int64_t>(1, info.intInc);
                const int64_t v = std::clamp(static_cast<int64_t>(latest.toDouble() + 0.5), info.intMin, info.intMax);
                return camera.set(name, info.intMin + (v - info.intMin) / step * step);
            }
            writeFeature(camera, name, latest);
        });
    });
}

// Führt change aus und hält dafür die Aufnahme an, wenn die Kamera es verlangt.
void CameraControl::write(gtw::Camera& camera, const std::string& name, const std::function<void()>& change) {
    if (name == "PixelFormat") {
        // Manche Kameras (eco285MVGE_r4) setzen dabei den Ausschnitt zurück.
        session.whilePaused([&] {
            const Roi roi = readRoi(camera);
            change();
            applyRoi(camera, roi);
        });
    } else if (camera.info(name).writable()) {
        change();
    } else {
        session.whilePaused(change);
    }
    memory.record(camera, name);
}

void CameraControl::setFeature(const QString& name, const QVariant& value) {
    {
        const std::lock_guard lock(mutex);
        const bool waiting = pendingFeatures.contains(name);
        pendingFeatures[name] = value;
        if (waiting) return;  // ein wartender Auftrag schreibt gleich diesen Wert
    }
    post([this, name](gtw::Camera& camera) {
        QVariant latest;
        {
            const std::lock_guard lock(mutex);
            latest = pendingFeatures.take(name);
        }
        const std::string n = name.toStdString();
        write(camera, n, [&] { writeFeature(camera, n, latest); });
    });
}

void CameraControl::execute(const QString& name) {
    if (name == "AcquisitionStart") return session.start();
    if (name == "AcquisitionStop" || name == "AcquisitionAbort") return session.stop();
    post([this, n = name.toStdString()](gtw::Camera& camera) {
        // Danach gelten andere Werte, und zwar gewollt. Die alten dann nicht wiederherstellen.
        const bool forget = n.find("UserSetLoad") != std::string::npos || n.find("Reset") != std::string::npos || n.find("Factory") != std::string::npos;
        const bool restarts = n.find("DeviceReset") != std::string::npos;
        const auto run = [&] {
            try {
                camera.execute(n, restarts ? 0 : 5000);
            } catch (const gtw::Error&) {
                if (!restarts) throw;  // beim Neustart bleibt die Antwort oft aus
            }
        };
        if (camera.info(n).writable()) run();
        else session.whilePaused(run);
        if (forget) memory.clear();
        // Bis die Kamera wirklich neu startet, liest die regelmäßige Abfrage noch die alten Werte.
        if (restarts) forgetUntil = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    });
}

void CameraControl::loadCatalog(gtw_module module) {
    session.run([this, module](FrameSource* source) {
        auto* camera = dynamic_cast<CameraSource*>(source);
        if (!camera) return;
        const CacheScope cache(camera->camera());
        emit catalogLoaded(std::make_shared<const FeatureCatalog>(::loadCatalog(camera->camera(), module)));
    });
}

void CameraControl::readFeatures(const QStringList& names) {
    if (reading.exchange(true)) return;
    session.run([this, names](FrameSource* source) {
        reading = false;
        auto* camera = dynamic_cast<CameraSource*>(source);
        if (!camera) return;
        auto result = std::make_shared<std::vector<FeatureSnapshot>>();
        {
            const CacheScope cache(camera->camera());
            for (const QString& name : names) {
                try {
                    result->push_back(readFeature(camera->camera(), name.toStdString()));
                    result->back().pausable = writableIdle.contains(name.toStdString());
                } catch (const gtw::Error& e) {
                    if (!isMissing(e)) break;
                }
            }
        }
        emit featuresRead(result);
    });
}

// Nach einem Stromausfall hat die Kamera ihre Startwerte, nach einem gezogenen Kabel stimmt noch alles. Geschrieben wird nur,
// was abweicht. Läuft vor dem Start der Aufnahme.
void CameraControl::restore(gtw::Camera& camera) {
    forgetUntil = {};
    if (last.features.empty()) return;
    const auto text = [&](Role role) -> const FeatureValue* {
        const FeatureValue* v = last.get(role);
        return v && v->info.available() && v->info.readable() ? v : nullptr;
    };
    int extra = 0;
    if (const FeatureValue* format = text(Role::pixelFormat); format && camera.get<std::string>(format->info.name) != format->text) {
        camera.set(format->info.name, format->text);
        ++extra;
    }
    if (last.limits.valid() && !(readRoi(camera) == last.roi)) {
        applyRoi(camera, last.roi);
        ++extra;
    }
    std::vector<SettingsMemory::Item> items;
    const auto add = [&](Role role, std::initializer_list<Role> selectors = {}) {
        const FeatureValue* v = text(role);
        if (!v) return;
        SettingsMemory::Item item{{}, v->info.name, v->text};
        if (v->info.type == GTW_TYPE_BOOL) item.value = v->flag ? "true" : "false";
        if (v->info.type == GTW_TYPE_INT) item.value = std::to_string(static_cast<int64_t>(v->number));
        if (v->info.type == GTW_TYPE_FLOAT) item.value = QString::number(v->number, 'g', 17).toStdString();
        for (const Role s : selectors)
            if (const FeatureValue* selector = text(s)) item.selectors.emplace_back(selector->info.name, selector->text);
        items.push_back(std::move(item));
    };
    const auto isOff = [&](Role automatic) {
        const FeatureValue* v = text(automatic);
        return !v || v->text == "Off";
    };
    add(Role::exposureAuto);
    if (isOff(Role::exposureAuto)) add(Role::exposure);
    add(Role::frameRateEnable);
    if (const FeatureValue* rate = text(Role::frameRate); rate && rate->info.writable()) add(Role::frameRate);
    add(Role::gainAuto, {Role::gainSelector});
    if (isOff(Role::gainAuto)) add(Role::gain, {Role::gainSelector});
    add(Role::triggerSource, {Role::triggerSelector});
    add(Role::triggerActivation, {Role::triggerSelector});
    add(Role::triggerMode, {Role::triggerSelector});
    const SettingsMemory::Result result = memory.restore(camera, items);
    if (result.restored + extra || !result.failed.isEmpty()) emit restored(result.restored + extra, result.failed);
}

void CameraControl::trigger() {
    if (triggering.exchange(true)) return;
    session.run([this](FrameSource* source) {
        if (auto* camera = dynamic_cast<CameraSource*>(source)) {
            try {
                camera->camera().execute(nameOf(camera->camera(), Role::triggerSoftware), 0);
                emit succeeded();
            } catch (const std::exception& e) {
                emit failed(QString::fromUtf8(e.what()));
            }
        }
        triggering = false;
    });
}

void CameraControl::setRoi(const Roi& roi) {
    post([this, roi](gtw::Camera& camera) {
        const Roi before = readRoi(camera);
        gtw::FeatureInfo x;
        gtw::FeatureInfo y;
        const bool movable = describe(camera, "OffsetX", x) && describe(camera, "OffsetY", y) && x.writable() && y.writable();
        if (movable && before.width == roi.width && before.height == roi.height) applyRoi(camera, roi);  // geht im laufenden Betrieb
        else session.whilePaused([&] { applyRoi(camera, roi); });
    });
}
