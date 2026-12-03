# Changelog

Todas las novedades relevantes de este proyecto se documentan aquí siguiendo versionado semántico.

## [v0.9.0] - 2026-12-02

### Añadido / Implementado
- **Firmware Raspberry Pi Pico W (`firmware-pico-w/`):**
  - Dispositivo USB compuesto TinyUSB con **4 interfaces XInput independientes** (Player 1 a Player 4) con `bInterfaceClass = 0xFF`, `bInterfaceSubClass = 0x5D`, `bInterfaceProtocol = 0x01` y descriptor específico de 17 bytes (`0x21`).
  - Asignación de pares de endpoints exclusivos por jugador:
    - Interfaz 0 (Player 1): `EP IN 0x81`, `EP OUT 0x01`
    - Interfaz 1 (Player 2): `EP IN 0x82`, `EP OUT 0x02`
    - Interfaz 2 (Player 3): `EP IN 0x83`, `EP OUT 0x03`
    - Interfaz 3 (Player 4): `EP IN 0x84`, `EP OUT 0x04`
  - Integración completa de **Bluepad32** (Ricardo Quesada) + **BTstack** (Bluetooth Classic BR/EDR + BLE) para conectar hasta **4 mandos Bluetooth simultáneos**:
    - Mandos **Xbox** (Xbox One S/X, Series X|S, Elite 2)
    - Mandos **PlayStation** (PS3 DualShock 3, PS4 DualShock 4, PS5 DualSense, PS Move)
    - Mandos **Nintendo** (Switch Pro, Switch 2, Joy-Con, Wii Remote / Classic / Wii U Pro)
    - Mandos **Bluetooth genéricos** (8BitDo, Android HID, Stadia, genéricos)
  - Soporte bidireccional de vibración (rumble) y LEDs de jugador / barra RGB por slot.
  - Arquitectura unificada en Core 0 con timer de `1 ms` para TinyUSB y envío de reportes XInput de 20 bytes cada `4 ms`, garantizando persistencia de emparejamientos en Flash (`btstack_tlv_flash_bank`).
- **Plugin Xbox 360 (`xbox360-plugin/`):**
  - Parche en memoria para `UsbdIsDeviceAuthenticated` y `WgcAddDevice` (basado en `UsbdSecPatch` de InvoxiPlayGames) compatible con **Retail 17559 (`ABadAvatar` / `BadUpdate` / `RGH`)** y **Devkit 17489**.
  - Hooks PowerPC con `Detours` (basado en `hiddriver360` de EinTim23) sobre `UsbdOpenEndpoint`, `UsbdQueueAsyncTransfer`, `UsbdRemoveDeviceComplete`, `XamInputGetState`, `XamInputGetCapabilitiesEx` y `XamInputSetState`.
  - Mapeo directo de las 4 interfaces USB (`0x81..0x84`) hacia los 4 slots de jugador de Xbox 360 (`0..3`), conversión Little-Endian → Big-Endian y soporte para botón Guide.
  - Cola de notificaciones HUD (`XNotifyQueueUI`) en hilo de sistema.
- **Binarios precompilados (`releases/v0.9/`):**
  - `pico_bluepad32_4xinput.uf2`
  - `Pico4XInputPlugin.xex`

### Pendiente para v1.0
- Pulir notificaciones HUD (`XNotifyQueueUI`) en dashboards Retail `17559` bajo `ABadAvatar`.
- Añadir combinación de botones para limpiar memorias Bluetooth o cambiar perfiles de mapeo.
- Pruebas extendidas de vibración y reconexión con 4 mandos simultáneos en juegos cooperativos.
