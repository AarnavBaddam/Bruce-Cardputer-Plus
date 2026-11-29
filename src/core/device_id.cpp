#include "device_id.h"
#include "ble_ids_table.h"
#include "oui_table.h"
#include <NimBLEDevice.h>

String macVendor(const String &mac) {
    uint8_t b[3];
    int n = 0;
    for (unsigned i = 0; i + 1 < mac.length() && n < 3;) {
        if (!isxdigit(mac[i])) {
            i++;
            continue;
        }
        b[n++] = strtoul(mac.substring(i, i + 2).c_str(), nullptr, 16);
        i += 2;
    }
    if (n < 3) return "";
    // Locally administered bit: phones/laptops randomize their MAC per network, so no vendor exists.
    if (b[0] & 0x02) return "Private MAC";

    uint32_t oui = ((uint32_t)b[0] << 16) | (b[1] << 8) | b[2];
    int lo = 0, hi = sizeof(OUI_TABLE) / sizeof(OUI_TABLE[0]) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t e = pgm_read_dword(&OUI_TABLE[mid]);
        uint32_t key = e & 0xFFFFFF;
        if (key == oui) return OUI_BRANDS[e >> 24];
        if (key < oui) lo = mid + 1;
        else hi = mid - 1;
    }
    return "";
}

struct IdName {
    uint16_t id;
    const char *name;
};

// Apple ProximityPair model IDs (same values Bruce's BLE spam sends).
static const IdName APPLE_MODELS[] = {
    {0x0220, "AirPods"            },
    {0x0F20, "AirPods 2nd Gen"    },
    {0x1320, "AirPods 3rd Gen"    },
    {0x2920, "AirPods 4"          },
    {0x2820, "AirPods 4 ANC"      },
    {0x0E20, "AirPods Pro"        },
    {0x1420, "AirPods Pro 2nd Gen"},
    {0x2420, "AirPods Pro 2 USB-C"},
    {0x0A20, "AirPods Max"        },
    {0x2B20, "AirPods Max USB-C"  },
    {0x0320, "Powerbeats 3"       },
    {0x0B20, "Powerbeats Pro"     },
    {0x2C20, "Powerbeats Pro 2"   },
    {0x2F20, "Powerbeats Fit"     },
    {0x0520, "Beats X"            },
    {0x0620, "Beats Solo 3"       },
    {0x0C20, "Beats Solo Pro"     },
    {0x2520, "Beats Solo 4"       },
    {0x2620, "Beats Solo Buds"    },
    {0x0920, "Beats Studio 3"     },
    {0x1720, "Beats Studio Pro"   },
    {0x1120, "Beats Studio Buds"  },
    {0x1620, "Beats Studio Buds+" },
    {0x1020, "Beats Flex"         },
    {0x1220, "Beats Fit Pro"      },
};

// 16-bit service UUIDs that name a product family.
static const IdName SERVICES[] = {
    {0xFD5A, "Samsung SmartTag"     },
    {0xFEED, "Tile tracker"         },
    {0xFEEC, "Tile tracker"         },
    {0xFE2C, "Google Fast Pair dev."},
    {0xFE9F, "Google device"        },
    {0xFE95, "Xiaomi device"        },
    {0xFE07, "Sonos speaker"        },
    {0xFEAA, "Eddystone beacon"     },
    {0xFD6F, "Phone (COVID notif.)" },
    {0x180D, "Heart rate monitor"   },
    {0x1812, "Keyboard/Mouse/HID"   },
};

static const char *lookup(const IdName *t, size_t n, uint16_t id) {
    for (size_t i = 0; i < n; i++)
        if (t[i].id == id) return t[i].name;
    return nullptr;
}
#define LOOKUP(t, id) lookup(t, sizeof(t) / sizeof(t[0]), id)

// Binary search in a generated Bluetooth SIG table (ids sorted ascending).
static const char *sigLookup(const uint16_t *ids, const char *const *names, size_t n, uint16_t id) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (ids[mid] == id) return names[mid];
        if (ids[mid] < id) lo = mid + 1;
        else hi = mid;
    }
    return nullptr;
}
#define SIG_LOOKUP(t, id) sigLookup(t##_IDS, t##_NAMES, sizeof(t##_IDS) / sizeof(t##_IDS[0]), id)

// Walks Apple Continuity TLVs (type, len, payload...) after the 0x004C company ID.
static String appleType(const uint8_t *d, size_t len) {
    for (size_t i = 0; i + 1 < len;) {
        uint8_t type = d[i], l = d[i + 1];
        const uint8_t *p = d + i + 2;
        size_t avail = len - i - 2;
        switch (type) {
            case 0x07: // ProximityPair: prefix, model id (big-endian)
                if (avail >= 3) {
                    const char *m = LOOKUP(APPLE_MODELS, (uint16_t)((p[1] << 8) | p[2]));
                    return m ? String("Apple ") + m : "Apple headphones";
                }
                return "Apple headphones";
            case 0x12: return "Apple AirTag/Find My";
            case 0x02: return "Apple iBeacon";
            case 0x05: return "Apple AirDrop (iPhone/Mac)";
            case 0x09: return "Apple TV/AirPlay";
            case 0x0A: return "Apple AirPlay source";
            case 0x0B: return "Apple Watch";
            case 0x0C: return "Apple iPhone/Mac (Handoff)";
            case 0x0D: return "Apple iPhone (Hotspot)";
            case 0x0F: return "Apple iPhone/iPad";
            case 0x10: return "Apple iPhone/iPad/Mac";
        }
        i += 2 + l;
    }
    return "Apple device";
}

static const char *appearanceType(uint16_t a) {
    switch (a) {
        case 0x03C1: return "Keyboard";
        case 0x03C2: return "Mouse";
        case 0x03C3: return "Joystick";
        case 0x03C4: return "Gamepad";
        case 0x0941: return "Earbuds";
        case 0x0942: return "Headset";
        case 0x0943: return "Headphones";
        case 0x0841: return "Speaker";
    }
    switch (a >> 6) {
        case 1: return "Phone";
        case 2: return "Computer";
        case 3: return "Watch";
        case 5: return "Display/TV";
        case 6: return "Remote";
        case 7: return "Glasses";
        case 8: return "Tag";
        case 9: return "Keyring";
        case 10: return "Media player";
        case 12: return "Thermometer";
        case 13: return "Heart rate sensor";
        case 15: return "HID device";
        case 17: return "Running sensor";
        case 18: return "Cycling sensor";
    }
    return nullptr;
}

String bleDeviceType(const NimBLEAdvertisedDevice *dev) {
    if (!dev) return "";

    String brand;
    for (uint8_t i = 0; i < dev->getManufacturerDataCount(); i++) {
        std::string md = dev->getManufacturerData(i);
        if (md.size() < 2) continue;
        const uint8_t *d = (const uint8_t *)md.data();
        uint16_t company = d[0] | (d[1] << 8);
        if (company == 0x004C) return appleType(d + 2, md.size() - 2);
        if (company == 0x0006 && md.size() >= 3 && d[2] == 0x01) return "Microsoft Windows PC";
        if (company == 0x0006 && md.size() >= 3 && d[2] == 0x03) return "Microsoft Swift Pair dev.";
        if (company == 0x0075) brand = "Samsung Galaxy";
        else if (brand.isEmpty()) {
            const char *c = SIG_LOOKUP(BLE_COMPANY, company);
            if (c) brand = c;
        }
    }

    // 16-bit UUIDs: known product families first, then the owning company, then the standard service.
    const char *service = nullptr;
    for (int pass = 0; pass < 2; pass++) {
        uint8_t n = pass == 0 ? dev->getServiceDataCount() : dev->getServiceUUIDCount();
        for (uint8_t i = 0; i < n; i++) {
            const NimBLEUUID u = pass == 0 ? dev->getServiceDataUUID(i) : dev->getServiceUUID(i);
            if (u.bitSize() != 16) continue;
            uint16_t id = *(const uint16_t *)u.getValue();
            const char *s = LOOKUP(SERVICES, id);
            if (s) return brand.isEmpty() || pass == 0 ? String(s) : brand + " " + s;
            if (brand.isEmpty()) {
                const char *m = SIG_LOOKUP(BLE_MEMBER, id);
                if (m) brand = m;
            }
            if (!service) service = SIG_LOOKUP(BLE_SERVICE, id);
        }
    }

    const char *kind = dev->haveAppearance() ? appearanceType(dev->getAppearance()) : nullptr;
    // Public addresses carry a real OUI; random ones (most phones) do not.
    if (brand.isEmpty() && dev->getAddress().getType() == BLE_ADDR_PUBLIC) {
        brand = macVendor(dev->getAddress().toString().c_str());
    }
    if (!kind) kind = service;
    if (kind) return brand.isEmpty() ? String(kind) : brand + " " + kind;
    return brand.isEmpty() ? brand : brand + " device";
}
