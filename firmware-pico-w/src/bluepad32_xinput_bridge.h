#ifndef _BLUEPAD32_XINPUT_BRIDGE_H_
#define _BLUEPAD32_XINPUT_BRIDGE_H_

#include <stdint.h>
#include <stdbool.h>
#include <uni.h>
#include "xinput_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PICO_BT_KIND_NONE           0
#define PICO_BT_KIND_XBOX           1
#define PICO_BT_KIND_PLAYSTATION    2
#define PICO_BT_KIND_NINTENDO       3
#define PICO_BT_KIND_GENERIC        4

void bp32_xinput_bridge_init(void);
struct uni_platform* bp32_xinput_get_platform(void);

// Construye la trama atómica de 64 bytes con el estado de los 4 slots (0..3)
void bp32_xinput_get_hub_report(pico_hub_report64_t* out_report);

// Envía de inmediato la trama de 64 bytes si hubo cambios pendientes en cualquier mando
void bp32_xinput_flush_dirty_hub(void);
bool bp32_xinput_is_dirty(void);

// Devuelve cuántos mandos Bluetooth están conectados (0..4)
uint8_t bp32_xinput_get_connected_count(void);

// Obtiene la dirección MAC Bluetooth local de 6 bytes de la Pico W (para vincular mandos PS3 por USB)
bool bp32_xinput_get_local_bdaddr(uint8_t out_mac[6]);

// Procesa comandos OUT de 8 bytes desde Xbox 360 (LED de jugador real asignado por XAM o Rumble)
void bp32_xinput_on_usb_out_packet(const uint8_t* buffer, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif // _BLUEPAD32_XINPUT_BRIDGE_H_
