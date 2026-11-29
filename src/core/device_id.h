#pragma once
#include <Arduino.h>

class NimBLEAdvertisedDevice;

// Brand for a MAC like "AA:BB:CC:DD:EE:FF" (any case, ':' or '-').
// Returns "Private MAC" for randomized addresses and "" when unknown.
String macVendor(const String &mac);

// Best-effort device type from a BLE advertisement, e.g. "Apple AirPods Pro 2nd Gen",
// "Samsung Galaxy", "Microsoft Windows PC". Returns "" when nothing identifies it.
String bleDeviceType(const NimBLEAdvertisedDevice *dev);
