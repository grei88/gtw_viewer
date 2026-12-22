/**
 * @file test_features.cpp
 * @brief Darstellung und Eingabe von Feature-Werten.
 */
#include "check.h"
#include "features.h"
#include "valuescale.h"

#include <QLocale>

namespace {

FeatureSnapshot make(gtw_feature_type type, gtw_representation representation, const char* value) {
    FeatureSnapshot f;
    f.info.type = type;
    f.info.representation = representation;
    f.value = value;
    return f;
}

QVariant parse(gtw_feature_type type, const char* text, gtw_representation representation = GTW_REPRESENTATION_PURE_NUMBER) {
    return parseFeature(make(type, representation, "").info, QString::fromUtf8(text));
}

}

int main() {
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    CHECK(featureText(make(GTW_TYPE_INT, GTW_REPRESENTATION_PURE_NUMBER, "-1234567")) == "-1234567");
    CHECK(featureText(make(GTW_TYPE_INT, GTW_REPRESENTATION_HEX, "255")) == "0xFF");
    CHECK(featureText(make(GTW_TYPE_INT, GTW_REPRESENTATION_IPV4, "3232235786")) == "192.168.1.10");
    CHECK(featureText(make(GTW_TYPE_FLOAT, GTW_REPRESENTATION_LINEAR, "30000.25")) == "30000,25");
    CHECK(featureText(make(GTW_TYPE_STRING, 0, "1.5")) == "1.5" && featureText(make(GTW_TYPE_INT, 0, "")).isEmpty());

    CHECK(parse(GTW_TYPE_INT, " 42 ") == QVariant(42ll) && parse(GTW_TYPE_INT, "-7") == QVariant(-7ll) && parse(GTW_TYPE_INT, "0xfF") == QVariant(255ll));
    CHECK(!parse(GTW_TYPE_INT, "12,5").isValid() && !parse(GTW_TYPE_INT, "").isValid() && !parse(GTW_TYPE_INT, "0x").isValid() && !parse(GTW_TYPE_INT, "12 px").isValid());
    CHECK(parse(GTW_TYPE_FLOAT, "1234,5") == QVariant(1234.5) && parse(GTW_TYPE_FLOAT, "1234.5") == QVariant(1234.5) && parse(GTW_TYPE_FLOAT, "1e3") == QVariant(1000.0));
    CHECK(!parse(GTW_TYPE_FLOAT, "abc").isValid() && !parse(GTW_TYPE_FLOAT, "nan").isValid() && !parse(GTW_TYPE_FLOAT, "inf").isValid());
    CHECK(parse(GTW_TYPE_STRING, " mit Rand ") == QVariant(" mit Rand "));
    CHECK(parse(GTW_TYPE_INT, "192.168.1.10", GTW_REPRESENTATION_IPV4) == QVariant(3232235786ll) && !parse(GTW_TYPE_INT, "192.168.1.300", GTW_REPRESENTATION_IPV4).isValid());
    CHECK(parse(GTW_TYPE_INT, "3232235786", GTW_REPRESENTATION_IPV4) == QVariant(3232235786ll));
    CHECK(!parse(GTW_TYPE_INT, "00:11:22:33:44", GTW_REPRESENTATION_MAC).isValid());

    // Dieselbe Zahl mit englischer Schreibweise, Eingabe weiter mit Punkt oder Komma
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    CHECK(featureText(make(GTW_TYPE_FLOAT, GTW_REPRESENTATION_LINEAR, "30000.25")) == "30000.25");
    CHECK(parse(GTW_TYPE_FLOAT, "12,5") == QVariant(12.5) && parse(GTW_TYPE_FLOAT, "12.5") == QVariant(12.5) && !parse(GTW_TYPE_FLOAT, "1,234.5").isValid());

    // Auswahl: beide Namen, wenn sie sich unterscheiden
    FeatureSnapshot mode = make(GTW_TYPE_ENUM, 0, "RisingEdge");
    mode.entries = {{"RisingEdge", "Rising Edge", 0, true}, {"Off", "Off", 1, true}, {"Bare", "", 2, true}};
    CHECK(featureText(mode) == "Rising Edge (RisingEdge)");
    mode.value = "Off";
    CHECK(featureText(mode) == "Off" && entryText(mode.entries[2]) == "Bare");
    mode.value = "Unlisted";
    CHECK(featureText(mode) == "Unlisted");

    // Hin und zurück, auch an den Grenzen. 64 Bit dürfen nicht über Gleitkommazahlen laufen.
    for (const gtw_representation r : {GTW_REPRESENTATION_PURE_NUMBER, GTW_REPRESENTATION_HEX, GTW_REPRESENTATION_IPV4, GTW_REPRESENTATION_MAC})
        for (const qlonglong v : {0ll, 1ll, 0xFFFFFFFFll, 0x7F000001ll}) {
            const FeatureSnapshot f = make(GTW_TYPE_INT, r, std::to_string(v).c_str());
            CHECK(parseFeature(f.info, featureText(f)) == QVariant(v));
        }
    const FeatureSnapshot mac = make(GTW_TYPE_INT, GTW_REPRESENTATION_MAC, std::to_string(0xAC4FFC000004ll).c_str());
    CHECK(featureText(mac) == "AC:4F:FC:00:00:04" && parseFeature(mac.info, "ac-4f-fc-00-00-04") == QVariant(0xAC4FFC000004ll));
    for (const gtw_representation r : {GTW_REPRESENTATION_PURE_NUMBER, GTW_REPRESENTATION_HEX}) {
        const FeatureSnapshot big = make(GTW_TYPE_INT, r, "9223372036854775807");
        CHECK(parseFeature(big.info, featureText(big)) == QVariant(9223372036854775807ll));
        const FeatureSnapshot negative = make(GTW_TYPE_INT, r, "-9223372036854775807");
        CHECK(parseFeature(negative.info, featureText(negative)) == QVariant(-9223372036854775807ll));
    }

    // Regler: Endanschläge genau, Zwischenwerte zulässig, hin und zurück
    for (const ValueScale& s : {ValueScale::between(12, 60000000), ValueScale::between(0, 18), ValueScale::between(-5, 5), ValueScale::between(16, 1393, 4), ValueScale::between(1, 100000, 7)}) {
        CHECK(s.value(0) == s.low && s.value(-1) == s.low && s.position(s.low) == 0 && std::abs(s.position(s.high) - 1) < 1e-12);
        CHECK(s.step > 0 ? s.high - s.value(1) < s.step : s.value(1) == s.high);
        double before = s.low;
        for (int i = 0; i <= 1000; ++i) {
            const double v = s.value(i / 1000.0);
            CHECK(v >= before && v <= s.high && (s.step == 0 || std::abs(std::remainder(v - s.low, s.step)) < 1e-9));
            before = v;
        }
    }
    CHECK(ValueScale::between(12, 60000000).logarithmic && !ValueScale::between(0, 60000000).logarithmic);
    gtw::FeatureInfo range;
    range.type = GTW_TYPE_INT;
    range.intMax = 1023;
    CHECK(!ValueScale::suits(range));
    range.hasRange = true;
    CHECK(ValueScale::suits(range));
    range.representation = GTW_REPRESENTATION_HEX;
    CHECK(!ValueScale::suits(range));
    range.representation = GTW_REPRESENTATION_PURE_NUMBER;
    range.intMax = 4294967295ll;
    CHECK(!ValueScale::suits(range));

    CHECK(isDangerousCommand("DeviceReset") && isDangerousCommand("UserSetSave") && isDangerousCommand("FactoryDefaults"));
    CHECK(!isDangerousCommand("TriggerSoftware") && !isDangerousCommand("GevTimestampControlReset"));
    if (failures) std::printf("%d Fehler\n", failures);
    return failures ? 1 : 0;
}
