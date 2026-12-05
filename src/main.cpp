#include <Arduino.h>
#include <memory>

#if __has_include("config.h")
    #include "config.h"
#elif __has_include("config.example.h")
    #warning "Используется config.example.h; Wi-Fi и ID остановки настраиваются через веб-портал."
    #include "config.example.h"
#else
    #error "Файл конфигурации не найден! Добавьте include/config.h или include/config.example.h"
#endif

#include "network/wifi_manager.h"
#include "network/setup_portal.h"
#include "api/kgt_api_client.h"
#include "settings/device_settings.h"
#include "display/serial_display.h"
#include "display/lcd1602_display.h"
#include "display/st7789_display.h"

// Сервисные компоненты
static DeviceSettingsStore settingsStore;
static DeviceSettings settings;
static WiFiManager wifiManager(WIFI_RECONNECT_DELAY);
static SetupPortal setupPortal(settings, settingsStore);
static KgtApiClient apiClient(KGT_API_URL, KGT_API_SID, HTTP_TIMEOUT_MS);
static std::unique_ptr<DisplayBase> display;

// Таймеры
static unsigned long lastUpdateMillis = 0;
static unsigned long disconnectedSinceMillis = 0;
static unsigned long lastSetupApAttemptMillis = 0;
static const unsigned long updateInterval = UPDATE_INTERVAL_MS;

static void startSetupAccessPoint() {
    if (setupPortal.isAccessPointActive()) return;
    lastSetupApAttemptMillis = millis();

    if (setupPortal.startAccessPoint()) {
        display->showSetupPortal(
            setupPortal.getAccessPointName(),
            settings.setupPassword,
            "http://192.168.4.1"
        );
    } else {
        display->showError("Setup AP failed");
    }
}

void setup() {
    Serial.begin(SERIAL_BAUD_RATE);
    delay(500);

    Serial.println("\n========================================================");
    Serial.println("   ESP32 Krasnoyarsk Bus Tracker — Инициализация");
    Serial.println("========================================================");

    // Инициализация интерфейса вывода
#if defined(USE_ST7789) && (USE_ST7789 == 1)
    Serial.println("[MAIN] Выбран цветной IPS дисплей ST7789 (SPI)");
    display = std::unique_ptr<DisplayBase>(new St7789Display(
        TFT_CS_PIN, TFT_DC_PIN, TFT_RST_PIN, TFT_MOSI_PIN, TFT_SCLK_PIN, TFT_PAGE_ROTATE_MS
    ));
#elif defined(USE_LCD1602) && (USE_LCD1602 == 1)
    Serial.println("[MAIN] Выбран аппаратный дисплей LCD 1602 (I2C)");
    display = std::unique_ptr<DisplayBase>(new Lcd1602Display(
        LCD_I2C_ADDR, LCD_COLS, LCD_ROWS, LCD_SDA_PIN, LCD_SCL_PIN, LCD_PAGE_ROTATE_MS
    ));
#else
    Serial.println("[MAIN] Выбран режим вывода Serial Monitor");
    display = std::unique_ptr<DisplayBase>(new SerialDisplay(SERIAL_BAUD_RATE));
#endif


    display->init();

    if (!settingsStore.load(settings, KGT_STOP_ID)) {
        Serial.println("[MAIN] Не удалось прочитать NVS; используется режим первичной настройки.");
        settings.stopId = KGT_STOP_ID;
    }

    // Подключение к Wi-Fi
    bool connected = false;
    if (settings.hasWifi()) {
        display->showConnecting(settings.wifiSsid);
        connected = wifiManager.begin(settings.wifiSsid, settings.wifiPassword, WIFI_CONNECT_TIMEOUT);
    } else {
        Serial.println("[MAIN] Wi-Fi ещё не настроен — запускается портал настройки.");
    }

    if (connected) {
        display->showConnected(wifiManager.getIP());
        setupPortal.startOnStation();
    } else {
        startSetupAccessPoint();
        if (settings.hasWifi()) {
            display->showError("Wi-Fi unavailable; setup portal is active");
            display->showSetupPortal(
                setupPortal.getAccessPointName(),
                settings.setupPassword,
                "http://192.168.4.1"
            );
        }
    }
}

void loop() {
    // Фоновое поддержание Wi-Fi соединения (авто-реконнект)
    wifiManager.update();

    // Если сохранённая сеть пропала, через таймаут поднимаем резервный портал.
    if (!wifiManager.isConnected()) {
        if (disconnectedSinceMillis == 0) disconnectedSinceMillis = millis();
        if (!setupPortal.isAccessPointActive() &&
            millis() - disconnectedSinceMillis >= WIFI_CONNECT_TIMEOUT &&
            (lastSetupApAttemptMillis == 0 ||
             millis() - lastSetupApAttemptMillis >= WIFI_RECONNECT_DELAY)) {
            startSetupAccessPoint();
        }
    } else {
        disconnectedSinceMillis = 0;
    }

    // Фоновое обновление экрана (прокрутка страниц автобусов)
    display->update();
    setupPortal.handleClient();

    if (!wifiManager.isConnected()) {
        delay(100);
        return;
    }

    // Проверка интервала обновления данных
    unsigned long now = millis();
    if (lastUpdateMillis == 0 || (now - lastUpdateMillis >= updateInterval)) {
        lastUpdateMillis = now;

        display->showLoading();

        StopArrivalsResult result = apiClient.getStopArrivals(settings.stopId);

        if (result.success) {
            if (result.predictions.empty()) {
                display->showEmpty(settings.stopId, result.systemTime);
            } else {
                display->showArrivals(settings.stopId, result.systemTime, result.predictions);
            }
        } else {
            display->showError(result.errorMessage);
        }
    }

    delay(50); // Небольшая задержка для FreeRTOS и плавности loop
}
