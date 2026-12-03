#ifndef _BLUEPAD32_XINPUT_BRIDGE_H_
#define _BLUEPAD32_XINPUT_BRIDGE_H_

#include <stdint.h>
#include <stdbool.h>
#include <uni.h>
#include "xinput_device.h"

#ifdef __cplusplus
extern "C" {
#endif

// Bytes mágicos opcionales en reserved[0..2] del reporte XInput de 20 bytes
// (ignorados por Windows y Wgc nativo, leídos por Pico4XInputPlugin.xex para HUD popups)
#define PICO_REPORT_MAGIC_BYTE0     0xB3
#define PICO_BT_KIND_NONE           0
#define PICO_BT_KIND_XBOX           1
#define PICO_BT_KIND_PLAYSTATION    2
#define PICO_BT_KIND_NINTENDO       3
#define PICO_BT_KIND_GENERIC        4

// Inicializa estructuras compartidas multicore entre Bluepad32 (Core 0) y TinyUSB (Core 1)
void bp32_xinput_bridge_init(void);

// Obtiene la plataforma custom de Bluepad32 para pasar a uni_platform_set_custom()
struct uni_platform* bp32_xinput_get_platform(void);

// Copia de forma thread-safe el último paquete XInput de 20 bytes del jugador (0..3)
void bp32_xinput_get_report(uint8_t player_idx, xinput_report_t* out_report);

// Envía de inmediato el reporte pendiente si hubo un cambio reciente mientras USB estaba ocupado
void bp32_xinput_flush_dirty_slot(uint8_t player_idx);

// Devuelve cuántos mandos Bluetooth están actualmente listos (0..4)
uint8_t bp32_xinput_get_connected_count(void);

// Encola desde USB Core 1 un paquete OUT recibido del Host Xbox 360 / PC (Rumble o LED)
void bp32_xinput_on_usb_out_packet(uint8_t player_idx, const uint8_t* buffer, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif // _BLUEPAD32_XINPUT_BRIDGE_H_
