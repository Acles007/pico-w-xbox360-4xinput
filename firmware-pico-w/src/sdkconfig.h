#ifndef SDKCONFIG_H
#define SDKCONFIG_H

// Configuración de Bluepad32 para 4 mandos Bluetooth simultáneos en Raspberry Pi Pico W
#define CONFIG_BLUEPAD32_MAX_DEVICES            4
#define CONFIG_BLUEPAD32_MAX_ALLOWLIST          4
#define CONFIG_BLUEPAD32_GAP_SECURITY           1
#define CONFIG_BLUEPAD32_ENABLE_BLE_BY_DEFAULT  1

// No habilitar virtual child devices (touchpad mouse de PS4/PS5) para reservar
// los 4 slots exclusivamente a 4 mandos físicos Bluetooth.
// #define CONFIG_BLUEPAD32_ENABLE_VIRTUAL_DEVICE_BY_DEFAULT 1

#define CONFIG_BLUEPAD32_PLATFORM_CUSTOM
#define CONFIG_TARGET_PICO_W

// 1 == Error only (evita bloqueos por UART a 115200 baudios durante polling BT/USB)
#define CONFIG_BLUEPAD32_LOG_LEVEL              1

#endif // SDKCONFIG_H
