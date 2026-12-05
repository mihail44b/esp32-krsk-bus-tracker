#include "device_settings.h"

#include <Preferences.h>
#include <esp_system.h>

namespace {
const char* const SETTINGS_NAMESPACE = "krsk-bus";
const char* const PASSWORD_ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

String makeSetupPassword() {
    String password;
    password.reserve(12);
    const size_t alphabetLength = strlen(PASSWORD_ALPHABET);

    for (size_t i = 0; i < 12; ++i) {
        password += PASSWORD_ALPHABET[esp_random() % alphabetLength];
    }

    return password;
}
} // namespace

bool DeviceSettingsStore::load(DeviceSettings& settings, const String& defaultStopId) {
    settings.stopId = defaultStopId;
    settings.setupPassword = makeSetupPassword();

    Preferences preferences;
    if (!preferences.begin(SETTINGS_NAMESPACE, false)) {
        return false;
    }

    settings.wifiSsid = preferences.getString("wifi_ssid", "");
    settings.wifiPassword = preferences.getString("wifi_password", "");
    settings.stopId = preferences.getString("stop_id", defaultStopId);
    settings.setupPassword = preferences.getString("setup_password", "");

    if (settings.setupPassword.length() == 0) {
        settings.setupPassword = makeSetupPassword();
        preferences.putString("setup_password", settings.setupPassword);
    }

    preferences.end();
    return true;
}

bool DeviceSettingsStore::save(const DeviceSettings& settings) {
    Preferences preferences;
    if (!preferences.begin(SETTINGS_NAMESPACE, false)) {
        return false;
    }

    bool success = true;
    success &= preferences.putString("wifi_ssid", settings.wifiSsid) > 0;
    success &= preferences.putString("wifi_password", settings.wifiPassword) > 0 || settings.wifiPassword.length() == 0;
    success &= preferences.putString("stop_id", settings.stopId) > 0;

    preferences.end();
    return success;
}
