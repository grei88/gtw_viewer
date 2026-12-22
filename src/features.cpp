/**
 * @file features.cpp
 * @brief Umsetzung der Funktionen für alle Features.
 */
#include "features.h"

#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace {

constexpr size_t shownRegisterBytes = 64;

bool isConnectionProblem(const gtw::Error& e) { return e.status() == GTW_ERR_IO || e.status() == GTW_ERR_TIMEOUT; }

std::map<std::string, std::vector<std::string>> selectorMap(gtw::Camera& camera, const std::vector<gtw::FeatureInfo>& features) {
    std::map<std::string, std::vector<std::string>> result;
    for (const gtw::FeatureInfo& f : features)
        if (f.isSelector)
            for (const std::string& name : camera.selected(f.name)) result[name].push_back(f.name);
    return result;
}

std::string registerText(gtw::Camera& camera, const std::string& name) {
    size_t size = 0;
    if (gtw_get_data(camera.get(), name.c_str(), nullptr, &size) != GTW_OK || size == 0) return {};
    std::vector<unsigned char> data(size);
    if (gtw_get_data(camera.get(), name.c_str(), data.data(), &size) != GTW_OK) return {};
    std::string text;
    static const char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < std::min(size, shownRegisterBytes); ++i) {
        if (i) text += ' ';
        text += digits[data[i] >> 4];
        text += digits[data[i] & 15];
    }
    return size > shownRegisterBytes ? text + " ..." : text;
}

bool sameValue(const gtw::FeatureInfo& info, const std::string& a, const std::string& b) {
    if (info.type != GTW_TYPE_FLOAT) return a == b;
    const double x = std::strtod(a.c_str(), nullptr);
    const double y = std::strtod(b.c_str(), nullptr);
    return std::abs(x - y) <= 1e-6 * std::max(std::abs(x), std::abs(y));
}

}

FeatureCatalog loadCatalog(gtw::Camera& camera, gtw_module module) {
    FeatureCatalog result;
    result.module = module;
    try {
        result.categories = camera.categories(module);
        const std::vector<gtw::FeatureInfo> features = camera.features(module);
        const auto selectors = selectorMap(camera, features);
        for (const gtw::FeatureInfo& f : features) {
            const auto it = selectors.find(f.name);
            result.features.push_back({f, it == selectors.end() ? std::vector<std::string>{} : it->second});
        }
    } catch (const gtw::Error& e) {
        result.error = QString::fromUtf8(e.what());
    }
    return result;
}

FeatureSnapshot readFeature(gtw::Camera& camera, const std::string& name) {
    FeatureSnapshot f;
    f.info = camera.info(name);
    if (!f.info.available()) return f;
    if (f.info.type == GTW_TYPE_ENUM) f.entries = camera.entries(name);
    if (!f.info.readable() || f.info.type == GTW_TYPE_COMMAND || f.info.type == GTW_TYPE_UNKNOWN) return f;
    f.value = f.info.type == GTW_TYPE_REGISTER ? registerText(camera, name) : camera.get<std::string>(name);
    return f;
}

void writeFeature(gtw::Camera& camera, const std::string& name, const QVariant& value) {
    switch (value.typeId()) {
    case QMetaType::Bool: camera.set(name, value.toBool()); break;
    case QMetaType::Int:
    case QMetaType::LongLong: camera.set(name, static_cast<int64_t>(value.toLongLong())); break;
    case QMetaType::Double: camera.set(name, value.toDouble()); break;
    default: camera.set(name, value.toString().toStdString()); break;
    }
}

QString entryText(const gtw::EnumEntry& e) {
    const QString name = QString::fromStdString(e.name);
    const QString shown = QString::fromStdString(e.displayName);
    return shown.isEmpty() || shown == name ? name : QStringLiteral("%1 (%2)").arg(shown, name);
}

QString featureText(const FeatureSnapshot& f) {
    const QString raw = QString::fromStdString(f.value);
    if (raw.isEmpty()) return raw;
    if (f.info.type == GTW_TYPE_ENUM) {
        for (const gtw::EnumEntry& e : f.entries)
            if (e.name == f.value) return entryText(e);
        return raw;
    }
    if (f.info.type == GTW_TYPE_FLOAT) {
        QLocale locale;
        locale.setNumberOptions(QLocale::OmitGroupSeparator);
        return locale.toString(raw.toDouble(), 'g', 10);
    }
    if (f.info.type != GTW_TYPE_INT) return raw;
    const auto v = static_cast<uint64_t>(raw.toLongLong());
    switch (f.info.representation) {
    case GTW_REPRESENTATION_HEX: return "0x" + QString::number(v, 16).toUpper();
    case GTW_REPRESENTATION_IPV4: return QStringLiteral("%1.%2.%3.%4").arg(v >> 24 & 255).arg(v >> 16 & 255).arg(v >> 8 & 255).arg(v & 255);
    case GTW_REPRESENTATION_MAC: {
        QStringList parts;
        for (int shift = 40; shift >= 0; shift -= 8) parts << QStringLiteral("%1").arg(v >> shift & 255, 2, 16, QLatin1Char('0')).toUpper();
        return parts.join(':');
    }
    default: return raw;
    }
}

QVariant parseFeature(const gtw::FeatureInfo& info, const QString& input) {
    const QString text = input.trimmed();
    bool ok = false;
    if (info.type == GTW_TYPE_FLOAT) {
        const double v = QString(text).replace(',', '.').toDouble(&ok);
        return ok && std::isfinite(v) ? QVariant(v) : QVariant();
    }
    if (info.type != GTW_TYPE_INT) return input;

    static const QRegularExpression ip("^(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})$");
    static const QRegularExpression mac("^[0-9a-fA-F]{2}([:-][0-9a-fA-F]{2}){5}$");
    if (info.representation == GTW_REPRESENTATION_IPV4) {
        const auto m = ip.match(text);
        if (m.hasMatch()) {
            qlonglong v = 0;
            for (int i = 1; i <= 4; ++i) {
                const int part = m.captured(i).toInt();
                if (part > 255) return {};
                v = v << 8 | part;
            }
            return v;
        }
    }
    if (info.representation == GTW_REPRESENTATION_MAC && mac.match(text).hasMatch()) return QString(text).remove(':').remove('-').toLongLong(&ok, 16);
    if (text.startsWith("0x", Qt::CaseInsensitive)) {
        const qulonglong v = text.mid(2).toULongLong(&ok, 16);
        return ok ? QVariant(static_cast<qlonglong>(v)) : QVariant();
    }
    const qlonglong v = text.toLongLong(&ok);
    return ok ? QVariant(v) : QVariant();
}

bool isDangerousCommand(const QString& name) {
    static const QRegularExpression words("DeviceReset|Factory|UserSet|Firmware|FileOperation|Save|Delete|Erase", QRegularExpression::CaseInsensitiveOption);
    return name.contains(words);
}

std::vector<std::string> SettingsMemory::selectorsOf(gtw::Camera& camera, const std::string& name) {
    if (!known) {
        selectors = selectorMap(camera, camera.features());
        known = true;
    }
    const auto it = selectors.find(name);
    return it == selectors.end() ? std::vector<std::string>{} : it->second;
}

void SettingsMemory::record(gtw::Camera& camera, const std::string& name) {
    // Der Ausschnitt hängt zusammen und wird als Ganzes behandelt, Features des Producers überstehen einen Stromausfall der Kamera.
    for (const char* skipped : {"Width", "Height", "OffsetX", "OffsetY", "PixelFormat", "TLParamsLocked"})
        if (name == skipped) return;
    if (name.find(':') != std::string::npos) return;
    const gtw::FeatureInfo info = camera.info(name);
    if (!info.readable() || info.type == GTW_TYPE_COMMAND || info.type == GTW_TYPE_REGISTER || info.type == GTW_TYPE_UNKNOWN) return;
    Item item{{}, name, camera.get<std::string>(name)};
    if (info.isSelector) {
        chosen[name] = item.value;
        return;
    }
    for (const std::string& s : selectorsOf(camera, name))
        if (camera.info(s).readable()) item.selectors.emplace_back(s, camera.get<std::string>(s));
    std::erase_if(items, [&](const Item& i) { return i.name == item.name && i.selectors == item.selectors; });
    items.push_back(std::move(item));
}

void SettingsMemory::clear() {
    items.clear();
    chosen.clear();
}

SettingsMemory::Result SettingsMemory::restore(gtw::Camera& camera, const std::vector<Item>& latest) {
    std::vector<Item> open;
    for (const Item& i : items) {
        const bool newer = std::any_of(latest.begin(), latest.end(), [&](const Item& l) { return l.name == i.name && l.selectors == i.selectors; });
        if (!newer) open.push_back(i);
    }
    open.insert(open.end(), latest.begin(), latest.end());

    Result result;
    // true, wenn der Wert danach stimmt
    const auto apply = [&](const Item& i) {
        try {
            for (const auto& [name, entry] : i.selectors)
                if (camera.get<std::string>(name) != entry) camera.set(name, entry);
            const gtw::FeatureInfo info = camera.info(i.name);
            if (!info.available()) return false;
            if (info.readable() && sameValue(info, camera.get<std::string>(i.name), i.value)) return true;
            camera.set(i.name, i.value);
            ++result.restored;
            return true;
        } catch (const gtw::Error& e) {
            if (isConnectionProblem(e)) throw;
            return false;
        }
    };
    // Einstellungen hängen voneinander ab, zum Beispiel die Bildrate von der Belichtung. Deshalb mehrere Durchgänge.
    for (int pass = 0; pass < 3 && !open.empty(); ++pass) {
        std::vector<Item> left;
        for (const Item& i : open)
            if (!apply(i)) left.push_back(i);
        open = std::move(left);
    }
    for (const Item& i : open) result.failed << QString::fromStdString(i.name);
    const int before = result.restored;
    for (const auto& [name, entry] : chosen) apply({{}, name, entry});
    result.restored = before;  // Auswahl-Features sind keine Einstellungen der Kamera
    return result;
}
