#include "tusb.h"
#include "xinput_device.h"
#include <string.h>

//--------------------------------------------------------------------+
// Device Descriptor
//--------------------------------------------------------------------+
tusb_desc_device_t const desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0xFF, // Vendor Specific (Composite XInput)
    .bDeviceSubClass    = 0xFF,
    .bDeviceProtocol    = 0xFF,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    // Microsoft Corp. / Xbox 360 Controller VID/PID estándar para carga automática de xusb22.sys
    // bcdDevice 0x0490 identifica de forma única la Pico W frente a mandos cableados originales (0x0114)
    .idVendor           = 0x045E,
    .idProduct          = 0x028E,
    .bcdDevice          = 0x0490,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

uint8_t const * tud_descriptor_device_cb(void) {
    return (uint8_t const *) &desc_device;
}

//--------------------------------------------------------------------+
// Configuration Descriptor (4 Interfaces XInput Independientes)
//--------------------------------------------------------------------+
// Longitud por cada interfaz XInput:
//   9 bytes (Interface Descriptor)
// + 17 bytes (Descriptor específico XInput 0x21)
// + 7 bytes (Endpoint IN Descriptor)
// + 7 bytes (Endpoint OUT Descriptor)
// = 40 bytes por interfaz.
// Total: 9 (Config) + 4 * 40 = 169 bytes.

#define XINPUT_ITF_DESC_LEN  (9 + 17 + 7 + 7)
#define CONFIG_TOTAL_LEN     (TUD_CONFIG_DESC_LEN + (CFG_TUD_XINPUT * XINPUT_ITF_DESC_LEN))

// Macro para generar cada una de las 4 interfaces XInput con su descriptor 0x21 de 17 bytes
// y sus pares de Endpoints exclusivos:
// - Interfaz 0 (Mando 1): EP IN 0x81, EP OUT 0x01
// - Interfaz 1 (Mando 2): EP IN 0x82, EP OUT 0x02
// - Interfaz 2 (Mando 3): EP IN 0x83, EP OUT 0x03
// - Interfaz 3 (Mando 4): EP IN 0x84, EP OUT 0x04
#define TUD_XINPUT_ITF_DESCRIPTOR(_itf_num, _ep_in, _ep_out) \
    /* Interface Descriptor (9 bytes) */ \
    9, TUSB_DESC_INTERFACE, _itf_num, 0x00, 0x02, 0xFF, 0x5D, 0x01, 0x00, \
    /* XInput Specific Descriptor (17 bytes, bDescriptorType = 0x21) */ \
    17, 0x21, 0x00, 0x01, 0x01, 0x25, _ep_in, 0x14, 0x00, 0x00, 0x00, 0x00, 0x13, _ep_out, 0x08, 0x00, 0x00, \
    /* Endpoint IN Descriptor (7 bytes) - Interrupt IN, 32 bytes, 4 ms (250 Hz estándar Xbox 360) */ \
    7, TUSB_DESC_ENDPOINT, _ep_in, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(32), 4, \
    /* Endpoint OUT Descriptor (7 bytes) - Interrupt OUT, 32 bytes, 8 ms */ \
    7, TUSB_DESC_ENDPOINT, _ep_out, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(32), 8

uint8_t const desc_configuration[] = {
    // Config number, interface count (4), string index, total length, attribute, power in mA
    TUD_CONFIG_DESCRIPTOR(1, 4, 0, CONFIG_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 500),

    // Interfaz 0 (Player 1): EP IN 0x81, EP OUT 0x01
    TUD_XINPUT_ITF_DESCRIPTOR(0, 0x81, 0x01),

    // Interfaz 1 (Player 2): EP IN 0x82, EP OUT 0x02
    TUD_XINPUT_ITF_DESCRIPTOR(1, 0x82, 0x02),

    // Interfaz 2 (Player 3): EP IN 0x83, EP OUT 0x03
    TUD_XINPUT_ITF_DESCRIPTOR(2, 0x83, 0x03),

    // Interfaz 3 (Player 4): EP IN 0x84, EP OUT 0x04
    TUD_XINPUT_ITF_DESCRIPTOR(3, 0x84, 0x04)
};

_Static_assert(sizeof(desc_configuration) == 169, "El descriptor de configuracion compuesto debe medir 169 bytes");

uint8_t const * tud_descriptor_configuration_cb(uint8_t index) {
    (void) index;
    return desc_configuration;
}

//--------------------------------------------------------------------+
// String Descriptors
//--------------------------------------------------------------------+
char const* string_desc_arr [] = {
    (const char[]) { 0x09, 0x04 },            // 0: Inglés (0x0409)
    "Bluepad32 / TinyUSB",                    // 1: Manufacturer
    "Pico W 4-Player XInput Composite Hub",   // 2: Product
    "BP32XINPUT4P"                            // 3: Serials
};

static uint16_t _desc_str[32];

uint16_t const* tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void) langid;
    uint8_t chr_count;

    if (index == 0) {
        memcpy(&_desc_str[1], string_desc_arr[0], 2);
        chr_count = 1;
    } else {
        if (!(index < sizeof(string_desc_arr) / sizeof(string_desc_arr[0]))) return NULL;

        const char* str = string_desc_arr[index];
        chr_count = (uint8_t) strlen(str);
        if (chr_count > 31) chr_count = 31;

        for (uint8_t i = 0; i < chr_count; i++) {
            _desc_str[1 + i] = str[i];
        }
    }

    // Primer byte es longitud (incluyendo header), segundo byte es TUSB_DESC_STRING (0x03)
    _desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));
    return _desc_str;
}
