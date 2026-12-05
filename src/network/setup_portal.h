#pragma once

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>

#include "settings/device_settings.h"

class SetupPortal {
public:
    SetupPortal(DeviceSettings& settings, DeviceSettingsStore& settingsStore);

    bool startOnStation();
    bool startAccessPoint();
    void handleClient();

    bool isAccessPointActive() const { return _accessPointActive; }
    String getAccessPointName() const { return _accessPointName; }

private:
    DeviceSettings& _settings;
    DeviceSettingsStore& _settingsStore;
    WebServer _server;
    DNSServer _dnsServer;
    String _accessPointName;
    bool _accessPointActive;
    bool _serverStarted;
    bool _restartPending;
    unsigned long _restartAt;

    void configureRoutes();
    bool requireAuthentication();
    void handleRoot();
    void handleScan();
    void handleState();
    void handleSave();
    void handleNotFound();
    String makeAccessPointName() const;
};
