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

// Máscaras de botones digitales XInput (Byte 2)
#define XINPUT_GAMEPAD_DPAD_UP          0x01
#define XINPUT_GAMEPAD_DPAD_DOWN        0x02
#define XINPUT_GAMEPAD_DPAD_LEFT        0x04
#define XINPUT_GAMEPAD_DPAD_RIGHT       0x08
#define XINPUT_GAMEPAD_START            0x10
#define XINPUT_GAMEPAD_BACK             0x20
#define XINPUT_GAMEPAD_LEFT_THUMB       0x40
#define XINPUT_GAMEPAD_RIGHT_THUMB      0x80

// Máscaras de botones digitales XInput (Byte 3)
#define XINPUT_GAMEPAD_LEFT_SHOULDER    0x01
#define XINPUT_GAMEPAD_RIGHT_SHOULDER   0x02
#define XINPUT_GAMEPAD_GUIDE            0x04
#define XINPUT_GAMEPAD_A                0x10
#define XINPUT_GAMEPAD_B                0x20
#define XINPUT_GAMEPAD_X                0x40
#define XINPUT_GAMEPAD_Y                0x80

// Estructura oficial de paquete XInput de 20 bytes (Report ID 0x00, Size 0x14)
typedef struct __attribute__((packed)) {
    uint8_t  report_id;      // Siempre 0x00
    uint8_t  report_size;    // Siempre 0x14 (20 bytes)
    uint8_t  buttons_0;      // DPAD, Start, Back, L3, R3
    uint8_t  buttons_1;      // LB, RB, Guide, A, B, X, Y
    uint8_t  lt;             // Gatillo izquierdo (0..255)
    uint8_t  rt;             // Gatillo derecho (0..255)
    int16_t  lx;             // Stick izquierdo X (-32768..32767)
    int16_t  ly;             // Stick izquierdo Y (-32768..32767)
    int16_t  rx;             // Stick derecho X (-32768..32767)
    int16_t  ry;             // Stick derecho Y (-32768..32767)
    uint8_t  reserved[6];    // 6 bytes reservados (0x00)
} xinput_report_t;

_Static_assert(sizeof(xinput_report_t) == 20, "xinput_report_t debe medir exactamente 20 bytes");

// API Pública del Driver Custom Multi-Interfaz (Player 1 a Player 4: index 0 a 3)
bool     tud_xinput_n_ready(uint8_t instance);
bool     tud_xinput_n_report(uint8_t instance, const void* report, uint16_t len);
bool     tud_xinput_host_active(void);
uint32_t tud_xinput_last_host_activity_ms(void);

// Callbacks opcionales cuando el host lee IN o envía paquetes OUT (rumble / LEDs)
void tud_xinput_n_tx_complete_cb(uint8_t instance);
void tud_xinput_n_receive_cb(uint8_t instance, const uint8_t* buffer, uint16_t len);

// Exportación del driver de clase custom para usbd_app_driver_get_cb
extern const usbd_class_driver_t tud_xinput_driver;

#ifdef __cplusplus
}
#endif

#endif /* _XINPUT_DEVICE_H_ */
