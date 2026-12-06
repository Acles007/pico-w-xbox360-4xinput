#include "tusb.h"
#include "xinput_device.h"
#include "bluepad32_xinput_bridge.h"
#include <stdio.h>
#include <string.h>

//--------------------------------------------------------------------+
// Device Descriptor (HID Hub 4P dedicado: evita por completo Wgc en Xbox 360)
//--------------------------------------------------------------------+
tusb_desc_device_t const desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0x00, // Definido por interfaz (estándar USB HID)
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = PICO_HUB_USB_VID,
    .idProduct          = PICO_HUB_USB_PID,
    .bcdDevice          = PICO_HUB_USB_BCD,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

uint8_t const * tud_descriptor_device_cb(void) {
    tud_pico_note_bus_enumeration();
    return (uint8_t const *) &desc_device;
}

//--------------------------------------------------------------------+
// HID Report Descriptor (64B Input + 32B Output Vendor/Gamepad Hub)
//--------------------------------------------------------------------+
static uint8_t const desc_hid_report[] = {
    0x06, 0x00, 0xFF,       // Usage Page (Vendor Defined 0xFF00)
    0x09, 0x01,             // Usage (0x01)
    0xA1, 0x01,             // Collection (Application)
    0x09, 0x02,             //   Usage (0x02 - 64B 4-Player State Frame)
    0x15, 0x00,             //   Logical Minimum (0)
    0x26, 0xFF, 0x00,       //   Logical Maximum (255)
    0x75, 0x08,             //   Report Size (8 bits)
    0x95, 0x40,             //   Report Count (64 bytes)
    0x81, 0x02,             //   Input (Data, Var, Abs)
    0x09, 0x03,             //   Usage (0x03 - 32B Rumble/LED Command)
    0x75, 0x08,             //   Report Size (8 bits)
    0x95, 0x20,             //   Report Count (32 bytes)
    0x91, 0x02,             //   Output (Data, Var, Abs)
    0xC0                    // End Collection
};

uint8_t const* tud_pico_get_hid_report_desc(uint16_t* out_len) {
    if (out_len) {
        *out_len = (uint16_t)sizeof(desc_hid_report);
    }
    return desc_hid_report;
}

//--------------------------------------------------------------------+
// Configuration Descriptor (1 Interfaz HID de 64B: cero asimetría de slots)
//--------------------------------------------------------------------+
// Longitud total:
//   9 bytes (Configuration Descriptor)
// + 9 bytes (Interface Descriptor: Class 0x03 HID, SubClass 0x00, Protocol 0x00)
// + 9 bytes (HID Descriptor 0x21)
// + 7 bytes (Endpoint IN 0x81: 64 bytes, 4 ms / 250 Hz)
// + 7 bytes (Endpoint OUT 0x01: 32 bytes, 8 ms)
// = 41 bytes.
#define PICO_HID_ITF_DESC_LEN   (9 + 9 + 7 + 7)
#define CONFIG_TOTAL_LEN        (TUD_CONFIG_DESC_LEN + PICO_HID_ITF_DESC_LEN)

uint8_t const desc_configuration[] = {
    // Config number, interface count (1), string index, total length, attribute, power in mA
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, CONFIG_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 500),

    // Interface 0 Descriptor (9 bytes) - USB HID Gamepad Hub
    9, TUSB_DESC_INTERFACE, 0x00, 0x00, 0x02, TUSB_CLASS_HID, 0x00, 0x00, 0x00,

    // HID Descriptor (9 bytes, bDescriptorType = 0x21)
    9, 0x21, U16_TO_U8S_LE(0x0111), 0x00, 0x01, 0x22, U16_TO_U8S_LE(sizeof(desc_hid_report)),

    // Endpoint IN Descriptor (7 bytes) - Interrupt IN 0x81, 64 bytes, 1 ms (1000 Hz ultra baja latencia)
    7, TUSB_DESC_ENDPOINT, 0x81, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(64), 1,

    // Endpoint OUT Descriptor (7 bytes) - Interrupt OUT 0x01, 32 bytes, 2 ms (500 Hz feedback LED/Rumble)
    7, TUSB_DESC_ENDPOINT, 0x01, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(32), 2
};

_Static_assert(sizeof(desc_configuration) == 41, "El descriptor de configuracion HID Hub debe medir 41 bytes");

uint8_t const * tud_descriptor_configuration_cb(uint8_t index) {
    (void) index;
    tud_pico_note_bus_enumeration();
    return desc_configuration;
}

//--------------------------------------------------------------------+
// String Descriptors
//--------------------------------------------------------------------+
char const* string_desc_arr [] = {
    (const char[]) { 0x09, 0x04 },            // 0: Inglés (0x0409)
    "Bluepad32 / Pico4XInput",                // 1: Manufacturer
    "Pico W 4-Player Bluetooth Hub (Xbox360)", // 2: Product
    "BP32HUB4P121"                            // 3: Serial (reemplazado dinámicamente con MAC BT cuando está lista)
};

static uint16_t _desc_str[32];

uint16_t const* tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void) langid;
    uint8_t chr_count;
    char mac_serial[28];

    if (index == 0) {
        memcpy(&_desc_str[1], string_desc_arr[0], 2);
        chr_count = 1;
    } else {
        if (!(index < sizeof(string_desc_arr) / sizeof(string_desc_arr[0]))) return NULL;

        const char* str = string_desc_arr[index];
        uint8_t mac[6];
        if (index == 3 && bp32_xinput_get_local_bdaddr(mac)) {
            snprintf(mac_serial, sizeof(mac_serial), "BP32-%02X:%02X:%02X:%02X:%02X:%02X",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            str = mac_serial;
        }

        chr_count = (uint8_t) strlen(str);
        if (chr_count > 31) chr_count = 31;

        for (uint8_t i = 0; i < chr_count; i++) {
            _desc_str[1 + i] = str[i];
        }
    }

    _desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));
    return _desc_str;
}
