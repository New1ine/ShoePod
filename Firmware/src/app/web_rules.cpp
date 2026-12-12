#include "app/web_rules.h"

#include <Preferences.h>
#include "app/control_config.h"

namespace {
constexpr char RulesNamespace[] = "shoepod";
constexpr char RulesKey[] = "auto-rules";
constexpr uint32_t RulesVersion = 1;
constexpr webRules::Rules Defaults{
    config::HUMIDITY_ON, config::HUMIDITY_OFF, config::TVOC_ON_PPB, config::TVOC_OFF_PPB};

struct StoredRules {
    uint32_t version;
    webRules::Rules rules;
};

webRules::Rules activeRules = Defaults;
}

namespace webRules {
bool valid(const Rules& rules) {
    return rules.humidityOff >= 0.0f && rules.humidityOn <= 100.0f &&
           rules.humidityOn > rules.humidityOff && rules.tvocOn <= MaxTvocPpb &&
           rules.tvocOn > rules.tvocOff;
}

void begin() {
    activeRules = Defaults;
    Preferences preferences;
    if (!preferences.begin(RulesNamespace)) {
        return;
    }

    StoredRules stored{};
    if (preferences.isKey(RulesKey) &&
        preferences.getBytesLength(RulesKey) == sizeof(stored) &&
        preferences.getBytes(RulesKey, &stored, sizeof(stored)) == sizeof(stored) &&
        stored.version == RulesVersion && valid(stored.rules)) {
        activeRules = stored.rules;
    }
}

const Rules& current() {
    return activeRules;
}

bool save(const Rules& rules) {
    if (!valid(rules)) {
        return false;
    }

    Preferences preferences;
    if (!preferences.begin(RulesNamespace)) {
        return false;
    }

    const StoredRules stored{RulesVersion, rules};
    if (preferences.putBytes(RulesKey, &stored, sizeof(stored)) != sizeof(stored)) {
        return false;
    }

    activeRules = rules;
    return true;
}

bool reset() {
    return save(Defaults);
}
}
