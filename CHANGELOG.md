# Changelog

Todas las novedades relevantes de este proyecto se documentan aquí siguiendo versionado semántico.

## [v0.9.1] - 2026-12-02

### Corregido y Optimizado
- **Arranque con `ABadAvatar` y Pico W pre-conectada (`UsbdSecPatchPlugin.cpp`):**
  - Movido el reinicio del stack USB (`UsbdPowerDownNotification` / `UsbdDriverEntry`) fuera de `DllMain` hacia el hilo en segundo plano tras una espera segura de `2500 ms` (y solo si `g_ActiveInterfacesBitmask == 0`), evitando carreras mientras `ABadAvatar` lee plugins desde `Usb:\`.
  - Ajustada la espera inicial de notificaciones HUD (`XNotifyQueueUI`) para mostrar los avisos cuando el Dashboard ha terminado de cargar.
- **Coexistencia con mandos Xbox 360 cableados (`usb_descriptors.c` + `UsbdSecPatchPlugin.cpp`):**
  - Diferenciada la Pico W mediante `bcdDevice = 0x0490` (manteniendo `VID 0x045E` / `PID 0x028E`) frente a mandos Xbox 360 cableados estándar (`0x0114`).
  - `UsbdOpenEndpointHook`, `UsbdQueueAsyncTransferHook` y `UsbdRemoveDeviceCompleteHook` filtran estrictamente `bcdDevice == 0x0490` para la Pico W y rastrean por separado los mandos Xbox 360 cableados (`trb->controllerIndex` y respaldo secuencial) mediante `ResolvePicoSlotForUser()`, evitando bloqueos mutuos y desplazando automáticamente los mandos Bluetooth a los puertos libres (`P2..P4`).
- **Persistencia en Flash de mandos PS4 genéricos (`bluepad32_xinput_bridge.c` + `btstack_ps4_bonding.patch`):**
  - Mantiene `GENERAL_BONDING` activo en `hci.c` aunque un clon PS4 envíe `NO_BONDING` durante el intercambio de capacidades IO SSP, y respalda cada `HCI_EVENT_LINK_KEY_NOTIFICATION` no nula directamente en Flash TLV (`gap_store_link_key_for_bd_addr`).
  - Permite que mandos ya vinculados (`gap_bonded`) autentiquen al reconectar por L2CAP (`l2cap.c`) e inicia `gap_request_security_level(..., LEVEL_2)` al recibir `HCI_EVENT_CONNECTION_COMPLETE`.
- **Latencia reducida en mandos PS4 genéricos y múltiples mandos (`bluepad32_xinput_bridge.c`, `main.c`, `sdkconfig.h`, `btstack_config.h`):**
  - Desactivado `LM_LINK_POLICY_ENABLE_SNIFF_MODE` globalmente y por enlace (`HCI_EVENT_MODE_CHANGE` -> `gap_sniff_mode_exit`).
  - Desactivado `gap_set_allow_role_switch(false)` y forzado rol **Master** (`gap_request_role(..., HCI_ROLE_MASTER)`) para evitar Scatternet cuando coexisten mandos distintos (ej. Nintendo + PS4).
  - Deduplicación y limitación de tasa (`>= 45 ms`) de reportes USB OUT (rumble/LEDs), diferido inicial de barra RGB/vibración (`180 ms`), envío inmediato al cambiar reporte XInput, `btstack_data_source_t` para TinyUSB y desactivación de logs `INFO` por UART (`CONFIG_BLUEPAD32_LOG_LEVEL = 1`).
- **Binarios actualizados (`releases/v0.9.1/`):**
  - `pico_bluepad32_4xinput.uf2`
  - `Pico4XInputPlugin.xex`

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
