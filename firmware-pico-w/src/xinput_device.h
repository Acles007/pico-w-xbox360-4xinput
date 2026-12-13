#ifndef _XINPUT_DEVICE_H_
#define _XINPUT_DEVICE_H_

#include <stdint.h>
#include <stdbool.h>
#include "tusb.h"
#include "device/usbd_pvt.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CFG_TUD_XINPUT
#define CFG_TUD_XINPUT 4
#endif

// Identificadores USB dedicados para el Hub 4P (clase HID 0x03 para evitar Wgc en Xbox 360)
#define PICO_HUB_USB_VID                0x1209
#define PICO_HUB_USB_PID                0x3604
#define PICO_HUB_USB_BCD                0x0121

#define PICO_HUB_MAGIC0                 0xB3
#define PICO_HUB_MAGIC1                 0x34 // '4'
#define PICO_HUB_OUT_MAGIC1             0x4F // 'O'

#define PICO_HUB_OUT_CMD_LED            0x01
#define PICO_HUB_OUT_CMD_RUMBLE         0x02

// Máscaras de botones digitales XInput (buttons_0)
#define XINPUT_GAMEPAD_DPAD_UP          0x01
#define XINPUT_GAMEPAD_DPAD_DOWN        0x02
#define XINPUT_GAMEPAD_DPAD_LEFT        0x04
#define XINPUT_GAMEPAD_DPAD_RIGHT       0x08
#define XINPUT_GAMEPAD_START            0x10
#define XINPUT_GAMEPAD_BACK             0x20
#define XINPUT_GAMEPAD_LEFT_THUMB       0x40
#define XINPUT_GAMEPAD_RIGHT_THUMB      0x80

// Máscaras de botones digitales XInput (buttons_1)
#define XINPUT_GAMEPAD_LEFT_SHOULDER    0x01
#define XINPUT_GAMEPAD_RIGHT_SHOULDER   0x02
#define XINPUT_GAMEPAD_GUIDE            0x04
#define XINPUT_GAMEPAD_A                0x10
#define XINPUT_GAMEPAD_B                0x20
#define XINPUT_GAMEPAD_X                0x40
#define XINPUT_GAMEPAD_Y                0x80

// Estado compacto por cada slot Bluetooth (14 bytes * 4 = 56 bytes)
typedef struct __attribute__((packed)) {
    uint8_t  buttons_0;      // DPAD, Start, Back, L3, R3
    uint8_t  buttons_1;      // LB, RB, Guide(0x04), A, B, X, Y
    uint8_t  lt;             // Gatillo izquierdo (0..255)
    uint8_t  rt;             // Gatillo derecho (0..255)
    int16_t  lx;             // Stick izquierdo X (-32768..32767 LE)
    int16_t  ly;             // Stick izquierdo Y (-32768..32767 LE)
    int16_t  rx;             // Stick derecho X (-32768..32767 LE)
    int16_t  ry;             // Stick derecho Y (-32768..32767 LE)
    uint8_t  bt_kind;        // 0=None, 1=Xbox, 2=PS, 3=Nintendo, 4=Generico
    uint8_t  seq;            // Contador de secuencia por slot
} pico_slot_state14_t;

_Static_assert(sizeof(pico_slot_state14_t) == 14, "pico_slot_state14_t debe medir 14 bytes");

// Trama USB atómica de 64 bytes (EP IN 0x81) con los 4 slots simultáneos
typedef struct __attribute__((packed)) {
    uint8_t             magic0;          // 0xB3
    uint8_t             magic1;          // 0x34 ('4')
    uint8_t             connected_mask;  // bit 0..3: mandos Bluetooth activos en Slots 1..4
    uint8_t             reserved_hdr;    // 0x00
    pico_slot_state14_t slots[CFG_TUD_XINPUT]; // 56 bytes (Slots 0..3 idénticos)
    uint8_t             reserved_tail[4]; // Relleno hasta 64 bytes exactos
} pico_hub_report64_t;

_Static_assert(sizeof(pico_hub_report64_t) == 64, "pico_hub_report64_t debe medir exactamente 64 bytes");

// Comando de salida Host -> Pico W por EP OUT 0x01 (8 bytes)
typedef struct __attribute__((packed)) {
    uint8_t magic0;      // 0xB3
    uint8_t magic1;      // 0x4F ('O')
    uint8_t slot_idx;    // 0..3
    uint8_t cmd_type;    // 0x01 = LED jugador Xbox (arg0=0..3), 0x02 = Rumble (arg0=strong, arg1=weak)
    uint8_t arg0;
    uint8_t arg1;
    uint8_t reserved[2];
} pico_hub_out_cmd8_t;

_Static_assert(sizeof(pico_hub_out_cmd8_t) == 8, "pico_hub_out_cmd8_t debe medir 8 bytes");

// API Pública del Driver USB Hub 4P (1000 Hz / 1 ms)
bool     tud_pico_hub_ready(void);
bool     tud_pico_hub_send(const pico_hub_report64_t* report);
bool     tud_pico_hub_configured(void);
bool     tud_pico_host_polled_ep_in(void);
bool     tud_xinput_host_active(void);
bool     tud_pico_bus_enumerated(void);
uint32_t tud_pico_last_enum_ms(void);
void     tud_pico_note_bus_enumeration(void);
void     tud_pico_service_usb_nonblocking(void);
uint32_t tud_xinput_last_host_activity_ms(void);
uint8_t const* tud_pico_get_hid_report_desc(uint16_t* out_len);

// Callbacks cuando el host completa lectura IN o envía comando OUT (LED / Rumble)
void tud_xinput_n_tx_complete_cb(uint8_t instance);
void tud_xinput_n_receive_cb(uint8_t instance, const uint8_t* buffer, uint16_t len);

// Exportación del driver de clase custom para usbd_app_driver_get_cb
extern const usbd_class_driver_t tud_xinput_driver;

#ifdef __cplusplus
}
#endif

#endif /* _XINPUT_DEVICE_H_ */
