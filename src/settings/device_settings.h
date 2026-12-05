#pragma once

#include <Arduino.h>

struct DeviceSettings {
    String wifiSsid;
    String wifiPassword;
    String stopId;
    String setupPassword;

    bool hasWifi() const { return wifiSsid.length() > 0; }
};

class DeviceSettingsStore {
public:
    bool load(DeviceSettings& settings, const String& defaultStopId);
    bool save(const DeviceSettings& settings);
};
