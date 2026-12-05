#include "setup_portal.h"

#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <WiFi.h>

namespace {
const char* const MDNS_HOSTNAME = "krsk-bus";

const char SETUP_PAGE[] PROGMEM = R"HTML(
<!doctype html>
<html lang="ru">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>Настройка табло</title>
  <style>
    :root{font-family:system-ui,sans-serif;color:#172033;background:#f1f4f8}
    body{max-width:520px;margin:24px auto;padding:0 16px}
    main{background:white;padding:22px;border-radius:14px;box-shadow:0 4px 20px #15243a18}
    h1{font-size:1.45rem;margin-top:0} label{display:block;margin:16px 0 6px;font-weight:600}
    input,select,button{box-sizing:border-box;width:100%;padding:12px;border:1px solid #cbd3df;border-radius:8px;font:inherit}
    button{margin-top:12px;background:#1769aa;color:white;border:0;font-weight:700;cursor:pointer}
    button.secondary{background:#e8eef5;color:#172033}
    small,#status{color:#5b6574}.hint{font-size:.9rem;line-height:1.4}
  </style>
</head>
<body><main>
  <h1>Настройка автобусного табло</h1>
  <p class="hint">Выберите домашнюю Wi-Fi сеть и укажите ID остановки. После сохранения устройство перезапустится.</p>
  <form id="settings">
    <label for="networks">Найденные сети</label>
    <select id="networks"><option value="">Выберите сеть или введите имя ниже</option></select>
    <button class="secondary" type="button" id="scan">Обновить список сетей</button>
    <label for="ssid">Имя Wi-Fi сети (SSID)</label>
    <input id="ssid" name="ssid" maxlength="32" autocomplete="off" required>
    <label for="password">Пароль Wi-Fi</label>
    <input id="password" name="password" type="password" maxlength="63" autocomplete="new-password">
    <small>При настройке текущей сети пустое поле сохраняет прежний пароль.</small>
    <label><input style="width:auto" type="checkbox" name="open_network"> Использовать открытую сеть (без пароля)</label>
    <label for="stop_id">ID остановки</label>
    <input id="stop_id" name="stop_id" inputmode="numeric" pattern="[0-9]+" maxlength="12" required>
    <button type="submit">Сохранить настройки</button>
  </form>
  <p id="status" role="status"></p>
</main>
<script>
const statusText=document.getElementById('status');
async function scan(){
  statusText.textContent='Сканирую доступные сети…';
  try{
    const response=await fetch('/scan');
    const networks=await response.json();
    const select=document.getElementById('networks');
    select.replaceChildren(new Option('Выберите сеть или введите имя ниже',''));
    for(const network of networks) select.add(new Option(`${network.ssid} (${network.rssi} dBm)`,network.ssid));
    statusText.textContent=networks.length?'Выберите сеть из списка или введите SSID вручную.':'Сети не найдены; введите SSID вручную.';
  }catch(e){statusText.textContent='Не удалось просканировать сети.';}
}
document.getElementById('scan').addEventListener('click',scan);
document.getElementById('networks').addEventListener('change',e=>{if(e.target.value)document.getElementById('ssid').value=e.target.value;});
fetch('/state').then(r=>r.json()).then(s=>{
  document.getElementById('stop_id').value=s.stop_id||'';
  document.getElementById('ssid').value=s.ssid||'';
}).catch(()=>{});
document.getElementById('settings').addEventListener('submit',async e=>{
  e.preventDefault();statusText.textContent='Сохраняю…';
  try{
    const response=await fetch('/save',{method:'POST',body:new URLSearchParams(new FormData(e.target))});
    const result=await response.json();statusText.textContent=result.message;
  }catch(e){statusText.textContent='Нет ответа от устройства. Проверьте подключение к точке доступа.';}
});
</script></body></html>
)HTML";

bool isNumeric(const String& value) {
    if (value.length() == 0 || value.length() > 12) return false;
    for (size_t i = 0; i < value.length(); ++i) {
        if (value[i] < '0' || value[i] > '9') return false;
    }
    return true;
}
} // namespace

SetupPortal::SetupPortal(DeviceSettings& settings, DeviceSettingsStore& settingsStore)
    : _settings(settings),
      _settingsStore(settingsStore),
      _server(80),
      _accessPointActive(false),
      _serverStarted(false),
      _restartPending(false),
      _restartAt(0) {}

bool SetupPortal::startOnStation() {
    configureRoutes();
    _server.begin();
    _serverStarted = true;

    if (WiFi.status() == WL_CONNECTED) {
        if (MDNS.begin(MDNS_HOSTNAME)) {
            MDNS.addService("http", "tcp", 80);
        }
        Serial.printf("[SETUP] Страница настроек: http://%s.local/\n", MDNS_HOSTNAME);
        Serial.printf("[SETUP] Или откройте IP-адрес устройства: %s\n", WiFi.localIP().toString().c_str());
    }
    return true;
}

bool SetupPortal::startAccessPoint() {
    if (!_serverStarted) {
        configureRoutes();
    }

    _accessPointName = makeAccessPointName();
    WiFi.mode(WIFI_AP_STA);

    if (!WiFi.softAP(_accessPointName.c_str(), _settings.setupPassword.c_str())) {
        Serial.println("[SETUP] Не удалось запустить точку доступа настройки.");
        return false;
    }

    _accessPointActive = true;
    _dnsServer.start(53, "*", WiFi.softAPIP());

    if (!_serverStarted) {
        _server.begin();
        _serverStarted = true;
    }

    Serial.println("\n[SETUP] Режим настройки Wi-Fi активен.");
    Serial.printf("[SETUP] Сеть: %s\n", _accessPointName.c_str());
    Serial.printf("[SETUP] Пароль: %s\n", _settings.setupPassword.c_str());
    Serial.printf("[SETUP] Страница: http://%s/\n", WiFi.softAPIP().toString().c_str());
    return true;
}

void SetupPortal::configureRoutes() {
    _server.on("/", HTTP_GET, [this]() { handleRoot(); });
    _server.on("/scan", HTTP_GET, [this]() { handleScan(); });
    _server.on("/state", HTTP_GET, [this]() { handleState(); });
    _server.on("/save", HTTP_POST, [this]() { handleSave(); });
    _server.onNotFound([this]() { handleNotFound(); });
}

bool SetupPortal::requireAuthentication() {
    IPAddress remoteAddress = _server.client().remoteIP();
    if (_accessPointActive && remoteAddress[0] == 192 &&
        remoteAddress[1] == 168 && remoteAddress[2] == 4) {
        // Доступ со стороны защищённой setup-сети уже ограничен паролем точки доступа.
        return true;
    }

    if (_server.authenticate("admin", _settings.setupPassword.c_str())) {
        return true;
    }

    _server.requestAuthentication(BASIC_AUTH, "KRSK Bus Tracker Setup");
    return false;
}

void SetupPortal::handleRoot() {
    if (!requireAuthentication()) return;
    _server.send_P(200, "text/html; charset=utf-8", SETUP_PAGE);
}

void SetupPortal::handleScan() {
    if (!requireAuthentication()) return;

    int networkCount = WiFi.scanNetworks(false, true);
    JsonDocument document;
    JsonArray networks = document.to<JsonArray>();

    for (int i = 0; i < networkCount; ++i) {
        JsonObject network = networks.add<JsonObject>();
        network["ssid"] = WiFi.SSID(i);
        network["rssi"] = WiFi.RSSI(i);
    }

    String response;
    serializeJson(document, response);
    _server.send(200, "application/json; charset=utf-8", response);
    WiFi.scanDelete();
}

void SetupPortal::handleState() {
    if (!requireAuthentication()) return;

    JsonDocument document;
    document["ssid"] = _settings.wifiSsid;
    document["stop_id"] = _settings.stopId;
    String response;
    serializeJson(document, response);
    _server.send(200, "application/json; charset=utf-8", response);
}

void SetupPortal::handleSave() {
    if (!requireAuthentication()) return;

    DeviceSettings updated = _settings;
    updated.wifiSsid = _server.arg("ssid");
    updated.wifiSsid.trim();
    String submittedPassword = _server.arg("password");
    bool openNetwork = _server.hasArg("open_network");
    if (openNetwork) {
        updated.wifiPassword = "";
    } else if (submittedPassword.length() == 0 && updated.wifiSsid == _settings.wifiSsid) {
        updated.wifiPassword = _settings.wifiPassword;
    } else {
        updated.wifiPassword = submittedPassword;
    }
    updated.stopId = _server.arg("stop_id");
    updated.stopId.trim();

    if (updated.wifiSsid.length() == 0 || updated.wifiSsid.length() > 32) {
        _server.send(400, "application/json; charset=utf-8", "{\"message\":\"Укажите имя Wi-Fi сети (до 32 символов).\"}");
        return;
    }
    if (updated.wifiPassword.length() > 63) {
        _server.send(400, "application/json; charset=utf-8", "{\"message\":\"Пароль Wi-Fi слишком длинный.\"}");
        return;
    }
    if (!isNumeric(updated.stopId)) {
        _server.send(400, "application/json; charset=utf-8", "{\"message\":\"ID остановки должен содержать только цифры.\"}");
        return;
    }
    if (!_settingsStore.save(updated)) {
        _server.send(500, "application/json; charset=utf-8", "{\"message\":\"Не удалось сохранить настройки во flash.\"}");
        return;
    }

    _settings = updated;
    _server.send(200, "application/json; charset=utf-8", "{\"message\":\"Сохранено. Устройство перезапускается и подключается к выбранной сети…\"}");
    _restartPending = true;
    _restartAt = millis();
}

void SetupPortal::handleNotFound() {
    if (!requireAuthentication()) return;

    if (_accessPointActive) {
        _server.sendHeader("Location", "http://192.168.4.1/", true);
        _server.send(302, "text/plain", "");
    } else {
        _server.send(404, "text/plain; charset=utf-8", "Страница не найдена");
    }
}

String SetupPortal::makeAccessPointName() const {
    String mac = WiFi.macAddress();
    mac.replace(":", "");
    mac.toUpperCase();
    return "KRSK-Setup-" + mac.substring(mac.length() > 4 ? mac.length() - 4 : 0);
}

void SetupPortal::handleClient() {
    if (_accessPointActive) {
        _dnsServer.processNextRequest();
    }
    if (_serverStarted) {
        _server.handleClient();
    }
    if (_restartPending && millis() - _restartAt >= 800) {
        ESP.restart();
    }
}
