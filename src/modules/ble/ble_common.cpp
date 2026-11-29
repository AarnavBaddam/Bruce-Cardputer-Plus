#include "ble_common.h"
#include "core/device_id.h"
#include "core/mykeyboard.h"
#include "core/radio_mem.h"
#include "core/ram_profile.h"
#include "core/utils.h"
#include "core/wifi/wifi_common.h"
#include "esp_mac.h"
#include "modules/badusb_ble/ducky_typer.h"
#include "modules/others/audio.h"
#include <math.h>
#if !defined(LITE_VERSION)
#include "BLE_Suite.h"
#endif

#define SERVICE_UUID "1bc68b2a-f3e3-11e9-81b4-2a2ae2dbcce4"
#define CHARACTERISTIC_RX_UUID "1bc68da0-f3e3-11e9-81b4-2a2ae2dbcce4"
#define CHARACTERISTIC_TX_UUID "1bc68efe-f3e3-11e9-81b4-2a2ae2dbcce4"

BLEScan *pBLEScan = nullptr;
int scanTime = SCANTIME;

bool bleNotifyRetry(NimBLECharacteristic *chr, const uint8_t *value, size_t length, uint8_t retries) {
    if (chr == nullptr) return false;
    if (chr->notify(value, length)) return true;
    for (uint8_t i = 0; i < retries; i++) {
        vTaskDelay(1);
        if (chr->notify(value, length)) return true;
    }
    return false;
}

bool bleNotifyRetry(NimBLECharacteristic *chr, uint8_t retries) {
    if (chr == nullptr) return false;
    if (chr->notify()) return true;
    for (uint8_t i = 0; i < retries; i++) {
        vTaskDelay(1);
        if (chr->notify()) return true;
    }
    return false;
}

#define ENDIAN_CHANGE_U16(x) ((((x) & 0xFF00) >> 8) + (((x) & 0xFF) << 8))

BLEServer *pServer = NULL;
BLEService *pService = NULL;
BLECharacteristic *pTxCharacteristic;
BLECharacteristic *pRxCharacteristic;
bool bleDataTransferEnabled = false;

bool deviceConnected = false;
bool oldDeviceConnected = false;

class MyServerCallbacks : public BLEServerCallbacks {
    void onConnect(BLEServer *pServer) { deviceConnected = true; };

    void onDisconnect(BLEServer *pServer) { deviceConnected = false; }
};

class MyCallbacks : public BLECharacteristicCallbacks {
    NimBLEAttValue data;
    void onWrite(NimBLECharacteristic *pCharacteristic) { data = pCharacteristic->getValue(); }
};

uint8_t sta_mac[6];
char strID[18];
char strAddl[200];

void ble_info(const String &name, const String &address, const String &signal) {
    drawMainBorder();
    tft.setTextColor(bruceConfig.priColor);
    int rowStep = LH * FP + 10;
    int row1Y = BORDER_PAD_Y + FM * LH + 4;
    tft.drawCentreString("-=Information=-", tftWidth / 2, BORDER_PAD_Y, SMOOTH_FONT);
    tft.drawString("Name: " + name, BORDER_PAD_X, row1Y);
    tft.drawString("Adresse: " + address, BORDER_PAD_X, row1Y + rowStep);
    tft.drawString("Signal: " + String(signal) + " dBm", BORDER_PAD_X, row1Y + 2 * rowStep);
    tft.drawCentreString(
        "   Press " + String(BTN_ALIAS) + " to act", tftWidth / 2, tftHeight - BORDER_PAD_X - LH * FP, 1
    );

    delay(300);
    while (!check(SelPress)) {
        while (!check(SelPress)) { yield(); }
        returnToMenu = true;
        break;
    }
}

class AdvertisedDeviceCallbacks : public NimBLEScanCallbacks {};

static AdvertisedDeviceCallbacks g_scanCallbacks;

static bool is_ble_inited = false;

void stopBLEStack() {
    if (pBLEScan) {
        pBLEScan->stop();
        pBLEScan->clearResults();
        pBLEScan = nullptr;
    }

    if (is_ble_inited) {
#if !defined(LITE_VERSION)
        if (BLEStateManager::isBLEActive() || BLEStateManager::getActiveClientCount() > 0) {
            BLEStateManager::deinitBLE(true);
        } else
#endif
            if (BLEDevice::getScan() != nullptr || BLEDevice::getAdvertising() != nullptr ||
                BLEDevice::getServer() != nullptr || BLEConnected) {
            BLEDevice::deinit();
        }
    }

    pServer = nullptr;
    pService = nullptr;
    pTxCharacteristic = nullptr;
    pRxCharacteristic = nullptr;
    deviceConnected = false;
    oldDeviceConnected = false;
    bleDataTransferEnabled = false;
    is_ble_inited = false;
    BLEConnected = false;
#if !defined(LITE_VERSION)
    if (hid_ble) {
        delete hid_ble;
        hid_ble = nullptr;
    }
#endif
}

bool ble_scan_setup() {
    if (FORCE_RADIO_TEARDOWN_ON_SWITCH) {
        if (WiFi.getMode() != WIFI_MODE_NULL || wifiConnected) {
            wifiDisconnect();
            delay(200);
        }

        stopBLEStack();
        delay(100);
    }

    RAM_LOG("ble-scan pre-init");

    // FIX: Always try to init - if already init'd, it's a no-op
    if (!radioHasMemForBle()) {
        displayError("Low RAM: free WiFi/SD first", true);
        returnToMenu = true;
        return false;
    }

    BLEDevice::init("");
    is_ble_inited = true;

    RAM_LOG("ble-scan post-init");
    pBLEScan = BLEDevice::getScan();
    if (!pBLEScan) {
        displayError("Failed to get scan object", true);
        return false;
    }

    pBLEScan->setScanCallbacks(&g_scanCallbacks);
    pBLEScan->setActiveScan(true);
    pBLEScan->setInterval(SCAN_INT);
    pBLEScan->setWindow(SCAN_WINDOW);
    pBLEScan->setDuplicateFilter(false);

    esp_read_mac(sta_mac, ESP_MAC_BT);

    sprintf(
        strID,
        "%02X:%02X:%02X:%02X:%02X:%02X",
        sta_mac[0],
        sta_mac[1],
        sta_mac[2],
        sta_mac[3],
        sta_mac[4],
        sta_mac[5]
    );
    vTaskDelay(100 / portTICK_PERIOD_MS);
    return true;
}

void ble_scan() {
    displayTextLine("Scanning..");

    options = {};
    options.reserve(MAX_DISPLAY_DEVICES);

    bool bleWasActiveBefore = BLEConnected || (BLEDevice::getServer() != nullptr);
#if !defined(LITE_VERSION)
    bleWasActiveBefore =
        bleWasActiveBefore || BLEStateManager::isBLEActive() || BLEStateManager::getActiveClientCount() > 0;
#endif

    if (!ble_scan_setup() || pBLEScan == nullptr) {
        displayError("Failed to init BLE scan");
        return;
    }

    pBLEScan->clearResults();

    try {
        BLEScanResults foundDevices = pBLEScan->getResults(scanTime * 1000, false);
        int deviceCount = foundDevices.getCount();
        int processedCount = 0;
        int maxToProcess = min(deviceCount, MAX_DISPLAY_DEVICES);

        for (int i = 0; i < maxToProcess && processedCount < MAX_DISPLAY_DEVICES; i++) {
            const NimBLEAdvertisedDevice *advertisedDevice = foundDevices.getDevice(i);
            if (!advertisedDevice) continue;

            String bt_title = "";
            String bt_name;
            String bt_address;
            String bt_signal;

            bt_name = advertisedDevice->getName().c_str();
            bt_address = advertisedDevice->getAddress().toString().c_str();
            bt_signal = String(advertisedDevice->getRSSI());

            String bt_type = bleDeviceType(advertisedDevice);
            if (bt_name.isEmpty()) bt_name = "<no name>";
            else bt_title = bt_name;
            if (!bt_type.isEmpty()) bt_title = bt_title.isEmpty() ? bt_type : bt_title + " | " + bt_type;
            // Nothing identifies it: say so instead of showing the raw address (Info still shows it).
            if (bt_title.isEmpty()) bt_title = "Unknown (" + bt_address.substring(12) + ")";

            if (options.size() < MAX_DISPLAY_DEVICES) {
                options.emplace_back(bt_title.c_str(), [=]() {
                    // Park the scan list (moving keeps this running lambda alive), show Info/Track, restore.
                    std::vector<Option> scanList = std::move(options);
                    options = {
                        {"Info",  [=]() { ble_info(bt_name, bt_address, bt_signal); }},
                        {"Track", [=]() { ble_track(bt_title, bt_address); }         },
                    };
                    loopOptions(options);
                    options = std::move(scanList);
                });
                processedCount++;
            }
        }

        if (options.size() >= MAX_DISPLAY_DEVICES) { options.emplace_back("... and more devices", nullptr); }
    } catch (...) {
        displayError("BLE scan error");
        pBLEScan->clearResults();
        return;
    }

    if (pBLEScan) { pBLEScan->stop(); }

    if (!bleWasActiveBefore) {
#if !defined(LITE_VERSION)
        if (!BLEStateManager::isBLEActive()) { stopBLEStack(); }
#else
        stopBLEStack();
#endif
    }

    if (!options.empty()) {
        addOptionToMainMenu();
        // Re-show the list after Track returns; Info/Main Menu set returnToMenu or pick the last item.
        int listIndex = 0;
        while (true) {
            listIndex = loopOptions(options, listIndex);
            if (listIndex < 0 || returnToMenu || listIndex == (int)options.size() - 1) break;
        }
        options.clear();
    } else {
        displayError("No devices found");
        delay(1000);
    }
}

// Track mode: callback runs on the BLE host task, so only store two values here.
static uint8_t trackTarget[6];
static volatile int trackRssi = 0;
static volatile unsigned long trackLastSeen = 0;
static volatile bool trackSeen = false;

class TrackScanCallbacks : public NimBLEScanCallbacks {
    void onResult(const NimBLEAdvertisedDevice *dev) override {
        // Compare address bytes only: the scan list string has no address type.
        if (memcmp(dev->getAddress().getVal(), trackTarget, 6) != 0) return;
        trackRssi = dev->getRSSI();
        trackLastSeen = millis();
        trackSeen = true;
    }
};

static TrackScanCallbacks g_trackCallbacks;

void ble_track(const String &label, const String &address) {
    bool bleWasActiveBefore = BLEConnected || (BLEDevice::getServer() != nullptr);
#if !defined(LITE_VERSION)
    bleWasActiveBefore =
        bleWasActiveBefore || BLEStateManager::isBLEActive() || BLEStateManager::getActiveClientCount() > 0;
#endif

    if (!ble_scan_setup() || pBLEScan == nullptr) return;

    NimBLEAddress target(std::string(address.c_str()), 0);
    memcpy(trackTarget, target.getVal(), 6);
    trackSeen = false;
    trackLastSeen = millis();

    pBLEScan->clearResults();
    pBLEScan->setScanCallbacks(&g_trackCallbacks, true);
    pBLEScan->setDuplicateFilter(false);
    pBLEScan->start(0, false);

    drawMainBorder();
    int areaX = BORDER_PAD_X;
    int areaY = BORDER_PAD_Y + FM * LH + 4;
    int areaW = tftWidth - 2 * BORDER_PAD_X;
    int areaH = tftHeight - areaY - BORDER_PAD_X;
    int rowStep = LH * FM + 6;

    float smoothed = 0;
    bool haveSmoothed = false;
    bool muted = false;
    unsigned long lastDraw = 0;
    unsigned long lastBeep = 0;

    while (!check(EscPress)) {
        if (check(SelPress)) muted = !muted;

        unsigned long now = millis();
        if (trackSeen) {
            trackSeen = false;
            int rssi = trackRssi;
            smoothed = haveSmoothed ? 0.7f * smoothed + 0.3f * rssi : rssi;
            haveSmoothed = true;
        }
        bool lost = !haveSmoothed || (now - trackLastSeen > 5000);
        int clamped = constrain((int)smoothed, -100, -40);

        if (now - lastDraw >= 250) {
            lastDraw = now;
            tft.fillRect(areaX, areaY, areaW, areaH, bruceConfig.bgColor);
            tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
            tft.setTextSize(FP);
            tft.drawString(label.substring(0, 28), areaX, areaY);

            // Rough distance from RSSI (log-distance path loss): -59 dBm at 1 m, exponent 2.5.
            // Order-of-magnitude only; walls and bodies shift it a lot.
            float feet = powf(10.0f, (-59.0f - smoothed) / 25.0f) * 3.28084f;
            String feetStr = feet < 1.5f ? String("<2 ft") : "~" + String((int)(feet + 0.5f)) + " ft";

            tft.setTextSize(FG); // big: feet
            tft.drawString(lost ? String("-- ft") : feetStr, areaX, areaY + rowStep);
            tft.setTextSize(FP); // small: raw dBm underneath
            tft.setTextColor(getColorVariation(bruceConfig.priColor, 8, -1), bruceConfig.bgColor);
            tft.drawString(
                lost ? String("no signal") : String((int)smoothed) + " dBm",
                areaX,
                areaY + rowStep + LH * FG + 2
            );
            tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
            tft.setTextSize(FM);

            int barY = areaY + rowStep + LH * FG + 2 + LH * FP + 8;
            int barH = LH * FM;
            tft.drawRect(areaX, barY, areaW, barH, bruceConfig.priColor);
            if (!lost) {
                int fillW = map(clamped, -100, -40, 0, areaW - 4);
                tft.fillRect(areaX + 2, barY + 2, fillW, barH - 4, bruceConfig.priColor);
            }

            const char *word = lost                ? "Lost"
                               : smoothed >= -50 ? "Very close"
                               : smoothed >= -65 ? "Close"
                               : smoothed >= -80 ? "Near"
                                                   : "Far";
            tft.drawString(String(word) + (muted ? " [muted]" : ""), areaX, barY + barH + 6);
        }

        if (!muted && !lost) {
            long interval = map(clamped, -100, -40, 1500, 120);
            if (now - lastBeep >= (unsigned long)interval) {
                lastBeep = now;
                _tone(2000, 30);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    pBLEScan->stop();
    pBLEScan->setScanCallbacks(&g_scanCallbacks);
    pBLEScan->clearResults();

    if (!bleWasActiveBefore) {
#if !defined(LITE_VERSION)
        if (!BLEStateManager::isBLEActive()) { stopBLEStack(); }
#else
        stopBLEStack();
#endif
    }
}

bool initBLEServer() {
    uint64_t chipid = ESP.getEfuseMac();
    String blename = "Bruce-" + String((uint8_t)(chipid >> 32), HEX);

    if (!is_ble_inited) {
        BLEDevice::init(blename.c_str());
        is_ble_inited = true;
    }

    pServer = BLEDevice::createServer();
    if (!pServer) {
        displayError("Failed to create BLE server");
        return false;
    }

    pServer->setCallbacks(new MyServerCallbacks());
    pService = pServer->createService(SERVICE_UUID);
    if (!pService) {
        displayError("Failed to create BLE service");
        return false;
    }

    pTxCharacteristic = pService->createCharacteristic(CHARACTERISTIC_RX_UUID, NIMBLE_PROPERTY::NOTIFY);
    if (!pTxCharacteristic) {
        displayError("Failed to create TX characteristic");
        return false;
    }

    pTxCharacteristic->addDescriptor(new NimBLE2904());
    pRxCharacteristic = pService->createCharacteristic(
        CHARACTERISTIC_TX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
    );
    if (!pRxCharacteristic) {
        displayError("Failed to create RX characteristic");
        return false;
    }
    pRxCharacteristic->setCallbacks(new MyCallbacks());

    return true;
}

void disPlayBLESend() {
    uint8_t senddata[2] = {0};
    tft.fillScreen(bruceConfig.bgColor);
    drawMainBorder();
    tft.setTextSize(FP);
    int contentY = STATUS_BAR_HEIGHT - 4;
    int contentH = tftHeight - contentY - 10;
    int textX = BORDER_PAD_X + 2;
    int rowStep = FM * LH + 9;
    int row1Y = contentY + FM * LH + 8;

    if (!pServer) {
        if (!initBLEServer()) {
            displayError("Failed to init BLE server");
            return;
        }
    }

    pServer->getAdvertising()->start();

    uint64_t chipid = ESP.getEfuseMac();
    String blename = "Bruce-" + String((uint8_t)(chipid >> 32), HEX);

    BLEConnected = true;

    bool wasConnected = false;
    bool first_run = true;
    while (!check(EscPress)) {
        if (deviceConnected) {
            if (!wasConnected) {
                tft.fillRect(BORDER_PAD_X, contentY, tftWidth - 2 * BORDER_PAD_X, contentH, TFT_BLACK);
                drawBLE_beacon(180, contentY + 2, TFT_BLUE);
                tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
                tft.setTextSize(FM);
                tft.setCursor(textX, row1Y);
                tft.printf("BLE Send\n");
                tft.setTextSize(FM);
            }
            tft.fillRect(BORDER_PAD_X, row1Y + 2 * rowStep, tftWidth - 2 * BORDER_PAD_X, LH * FM + 12, TFT_BLACK);
            tft.setCursor(textX, row1Y + 2 * rowStep);
            if (senddata[0] % 4 == 0) {
                tft.printf("0x%02X>    ", senddata[0]);
            } else if (senddata[0] % 4 == 1) {
                tft.printf("0x%02X>>   ", senddata[0]);
            } else if (senddata[0] % 4 == 2) {
                tft.printf("0x%02X >>  ", senddata[0]);
            } else if (senddata[0] % 4 == 3) {
                tft.printf("0x%02X  >  ", senddata[0]);
            }

            senddata[1]++;
            if (senddata[1] > 3) {
                senddata[1] = 0;
                senddata[0]++;
                pTxCharacteristic->setValue(senddata, 1);
                pTxCharacteristic->notify();
            }
            wasConnected = true;
        } else {
            if (wasConnected or first_run) {
                first_run = false;
                tft.fillRect(BORDER_PAD_X, contentY, tftWidth - 2 * BORDER_PAD_X, contentH, TFT_BLACK);
                tft.setTextSize(FM);
                tft.setCursor(textX, row1Y);
                tft.setTextColor(TFT_RED);
                tft.printf("BLE disconnect\n");
                tft.setCursor(textX, row1Y + rowStep);
                tft.setTextColor(tft.color565(18, 150, 219));

                tft.printf(String("Name:" + blename + "\n").c_str());
                tft.setCursor(textX, row1Y + 2 * rowStep);
                tft.printf("UUID:1bc68b2a\n");
                drawBLE_beacon(180, 40, TFT_DARKGREY);
            }
            wasConnected = false;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    tft.setTextColor(TFT_WHITE);
    pServer->getAdvertising()->stop();
    BLEConnected = false;
}

void ble_test() {
    printf("ble test\n");

    if (!is_ble_inited) {
        printf("Init ble server\n");
        if (!initBLEServer()) {
            displayError("Failed to init BLE server");
            return;
        }
        delay(100);
    }

    disPlayBLESend();

    if (pServer) { pServer->getAdvertising()->stop(); }
    stopBLEStack();

    printf("Quit ble test\n");
}
