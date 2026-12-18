# Changelog

Todas las novedades relevantes de este proyecto se documentan aquí siguiendo versionado semántico.

## [v1.3.4] - 2026-12-18

### Corregido y Mejorado (Emparejamiento Multi-Mando en Pi Pico W + Escaneo USB-HCI de BT360)
- **Pi Pico W — Emparejamiento de 2.º / 3.º / 4.º mando nuevo sin desconectar los mandos activos (`firmware-pico-w/src/bluepad32_xinput_bridge.c`):**
  - Resuelto el bloqueo que impedía vincular mandos nuevos mientras había `1..3` mandos conectados (anteriormente la ventana inicial cerraba a los `90 s` sin indicador visual ni forma fiable de reabrirla).
  - **Activación dual de modo emparejamiento (`60 s`, solo si hay `< 4` slots ocupados):**
    - **Botón físico `BOOTSEL` de la Pico W:** leído desde SRAM (`__no_inline_not_in_flash_func`, ~10 µs sin llamadas a Flash, debounce de 2 muestras cada `80 ms` solo con `1..3` mandos conectados).
    - **Combo desde cualquier mando conectado:** mantener **`LB + RB + Back + Start`** (`L1 + R1 + Select/Share + Start`) durante **`1.5 s`**, con confirmación háptica diferenciada (vibración media al abrir, pulso corto al cancelar).
  - **Indicador LED distintivo y cero latencia en partida:** parpadeo lento (`400 ms`) con `0` mandos, **LED fijo** con `1..4` mandos en juego normal (Inquiry/BLE Scan apagados → cero latencia, `Page Scan` activo para reconexión instantánea), **parpadeo rápido (`150 ms`)** durante la ventana de emparejamiento de `60 s`, cerrándose automáticamente al conectarse el nuevo mando.
  - Intactos el contrato USB `64 B` a `1000 Hz`, el guardado de Link Keys en Flash y el auto-replug `_host_polled_ep_in`.
- **BT360 / `AnyLink 360 Manager` — Corrección de 4 causas raíz del escaneo Bluetooth en `0` dispositivos (`bt360/usb_bt_driver.cpp`, `bt360/ble_link.cpp`):**
  - Restaurado el guard `!g_scanning` en `BleLink_StopScan()` y rearmado de `EP Interrupt IN` **antes** de `SetClassicInquiryActive(true)` para evitar `HCI_LE_Set_Scan_Enable(0,0)` innecesarios (`0x0C Command Disallowed`) en dongles BR/EDR o clones CSR8510.
  - Corregido `OnInterruptCompleteCb()` para distinguir paquetes ZLP (`status == 0xC0050003` + `rawLen == 0` → `rxLen = 0`) frente a paquetes llenos (`status == 0` → `maxPkt`), evitando inyectar 16 bytes de ceros en medio del reensamblador `evtAccum`.
  - Alineado `HCI_Set_Event_Mask` (4 niveles con `kBredrEirEventMask` y flag `eirMaskSupported`) con `HCI_Write_Inquiry_Mode` e implementado escaneo automático en **3 pases**: modo negociado (`10.24 s`) → RSSI `0x01` (`6.4 s`) → Standard `0x00` (`5.12 s`) + ventana BLE dedicada (`2.0 s`).
  - Corregidos los offsets SoA (arrays paralelos de Bluetooth Core Spec `7.7.2` / `7.7.33`) en `ParseInquiryEvent()` para `0x02` y `0x22` cuando `num > 1`.
  - Añadida telemetría diagnóstica segura (`WriteBt360DiagLog`) únicamente sobre `Hdd:\Pico4XInput_bt360_diag.log` (nunca `Usb0..Usb3`) para registrar `VID/PID`, respuestas de `HCI_INIT` y muestras crudas de `OnInterruptCompleteCb`.

## [v1.3.3] - 2026-12-13

### Corregido (Crasheos en Aurora / `ABadAvatar`, saturación USB en arranque, Cold-Boot del dongle BT y escaneo Bluetooth con 0 dispositivos)
- **Eliminación definitiva de los 4 escenarios de crash en Aurora y durante el arranque con `ABadAvatar`:**
  - Eliminado por completo `ProbeAndAttachColdBootDongle()` / `ColdBootReadConfigDescriptor()` en `bt360/usb_bt_driver.cpp` (que cada `5 s` abría `EP0` sobre dispositivos `bDeviceClass == 0x00` como la **Pi Pico W** y **teclados USB** y pasaba un `UsbTrb closeTrb` local en la pila a `UsbdQueueCloseDefaultEndpoint`, corrompiendo la pila en el DPC OHCI) y `ProbeColdBootUsbHidDevices()` en `UsbdSecPatchPlugin.cpp`.
  - Eliminadas todas las escrituras directas sin flush de caché de instrucciones (`icbi`) sobre `.text` de `xboxkrnl.exe` y `xam.xex` en `x360remap/main.cpp` y `UsbdSecPatchPlugin.cpp`, usando el tipo nativo de notificación `0x22`.
  - Serializadas todas las llamadas `UsbdQueueAsyncTransfer` / `UsbdCancelAsyncTransfer` de BT360 al procesador DPC de USBD (`CPU 2`, `TargetNumber = 3`) mediante `KeInsertQueueDpc`, eliminando condiciones de carrera sobre la lista global `qTD` de USBD (`0x801A7F88`) frente a Pico W y teclados USB.
  - Deshabilitado por completo el subsistema `HidUsb` interno de BT360 (`HidUsb_SetEnabled(false)`) para que jamás reclame dispositivos HID cableados.
- **Eliminada la saturación de bus USB / disco durante la liberación por USB (`ABadAvatar`) e inicio automático de Aurora:**
  - Arranque escalonado en `UsbdSecPatchPlugin.cpp`: Pico W a `t = 2.2 s`, `X360REMAP` a `t = 3.7 s` y `BT360` diferido hasta `t = 5.5 s` (cuando Aurora ya terminó de cargar desde USB).
  - Suprimidas las escrituras síncronas a disco (`fopen`/`fflush`/`fclose` y `boot.lock`) sobre `Usb0..Usb3` en `bt360/logger.cpp`, `bt360/config_store.cpp` y `x360remap/main.cpp` (reemplazadas por ring buffers en RAM y prioridad estricta a `Hdd:` interno).
- **Detección Cold-Boot real del adaptador Bluetooth USB sin desconectar/conectar:**
  - Implementado `UsbdTitleDriverResetAllUnrecognizedPorts` (ordinal `890`, `0x800D9BB8` verificado por prólogo en Retail `17559`) ejecutado una sola vez en DPC `CPU 2` tras estabilizarse Aurora, re-ofreciendo únicamente nodos aparcados en `0x801A7FA0` sin tocar `Usb:`, Wi-Fi `0x045E`, Pi Pico W ni teclados.
- **Reparación del escaneo Bluetooth en `BT360` / `AnyLink 360 Manager` (bocinas A2DP como *UE Wonderboom 2* y mandos BT/BLE):**
  - Alineados todos los buffers DMA USB (`cmdBuf`, `intrRxChunk`, `bulkRxBuf`, `bulkTxBuf`) a líneas de caché L2 Xenon de **`128 bytes`** con flush/invalidación explícita `__dcbf` + `__sync()`, evitando lecturas de `0x00` obsoletos desde L2.
  - Reparado el descarte de paquetes USB Interrupt IN completos de `16 bytes` (`intrTrb.length == 0 -> maxPkt`) y añadido bucle `while (evtAccumLen >= 2)` para reensamblar eventos `Inquiry Result` (`17 B`) y `Extended Inquiry Result` (`257 B`).
  - Detenido el escaneo activo BLE y el `Inquiry Scan` local durante `HCI_Inquiry` BR/EDR (`10.24 s` EIR + fallback Standard `0x00`), seguido de una ventana dedicada de `2.0 s` para fusionar periféricos BLE en la lista descubierta.

## [v1.2.2] - 2026-12-12

### Corregido (Regresiones de v1.2.1: mandos no vinculaban, clones PS4 se desconectaban a los 5 s, latencia aumentada)
- **Causa raíz:** v1.2.1 borraba de Flash la Link Key de todo mando que apareciera en la búsqueda (Inquiry). Un mando recién vinculado sigue visible en modo emparejamiento, así que su clave se borraba al instante (no vinculaba / se cortaba a los ~5 s) y cada borrado bloqueaba la CPU por la escritura en Flash (picos de latencia).
- Eliminado el borrado de claves por Inquiry. Solo se borra la clave cuando el mando la rechaza explícitamente (PIN_OR_KEY_MISSING), que es el caso real de un mando usado en otro dispositivo.
- Revertido el parche de l2cap.c que aceptaba conexiones HID entrantes sin autenticar (causaba desconexión de clones PS4); se vuelve al comportamiento de v1.2.0.
- Restaurado el cifrado anticipado con Link Key guardada para toda conexión (como v1.2.0) y la ventana de búsqueda a 10 s (en v1.2.1 eran 60 s, ocupando la antena y subiendo la latencia). Combo Back+Start abre 30 s.
- Se conserva: vinculación PS3 por cable USB, MAC en el descriptor, blindaje xbGuard, USB 1000 Hz.
## [v1.2.1] - 2026-12-05

### Corregido (Emparejamiento de Mandos Nuevos, Mandos Usados en Otro Dispositivo y Mandos PS3 / Clones PS3)
- **VinculaciÃ³n automÃ¡tica por cable USB de mandos PS3 y clones PS3 directamente en Xbox 360 (`UsbdSecPatchPlugin.cpp`, `bluepad32_xinput_bridge.c`, `usb_descriptors.c`):**
  - La Pico W transmite su direcciÃ³n MAC Bluetooth local de `6 bytes` verificada por XOR hacia la Xbox 360 (y la expone tambiÃ©n en su nÃºmero de serie USB `BP32-XX:XX:XX:XX:XX:XX` al conectarla en PC).
  - Al conectar cualquier mando **PS3 original o clon PS3 (`VID 0x054C / PID 0x0268` o `0x042F`) por cable USB a cualquier puerto de la Xbox 360**, `HidAddDeviceHook` despierta el chip (`GET_REPORT 0x03F2`), graba automÃ¡ticamente la MAC Bluetooth de la Pico W mediante `SET_REPORT Feature 0x03F5` (`sixpair`) y muestra en pantalla **`Mando PS3 vinculado! Desconecta cable y pulsa PS`** sin necesitar PC ni herramientas externas.
- **Soporte Bluetooth completo para clones PS3 (`l2cap.c`, `uni_bt_bredr.c`, `uni_hid_parser_ds3.c`):**
  - En `l2cap.c`, las conexiones entrantes `PSM_HID_CONTROL (0x0011)` y `PSM_HID_INTERRUPT (0x0013)` sin *Link Key* previa (`!gap_bonded`) ya no son desconectadas por `hci_disconnect_security_block` cuando un chip clon PS3 moderno anuncia soporte SSP en LMP, aceptÃ¡ndose en `LEVEL_0` mientras que los mandos ya vinculados (`gap_bonded`: PS4, Switch, Xbox) conservan cifrado `LEVEL_2`.
  - Para clones PS3 que sÃ­ entran en modo *Inquiry* Bluetooth (`PLAYSTATION(R)3*`, `Sony PLAYSTATION(R)3*`, `PS3 Controller`, `P3 Controller`, `SIXAXIS`), `uni_bt_bredr.c` abre los canales L2CAP salientes en `LEVEL_0` y amplÃ­a a `350 ms` el margen inicial tras el comando Sixaxis `0xF4`.
- **Re-emparejamiento limpio de mandos que se usaron en otro dispositivo (`bluepad32_xinput_bridge.c`, `uni_bt_le.c`):**
  - Eliminada la peticiÃ³n prematura de `gap_request_security_level(..., LEVEL_2)` en conexiones salientes (Name Request / SDP) que hacÃ­a fallar con `PIN_OR_KEY_MISSING (0x06)` a mandos previamente vinculados y llevados a otro equipo antes de poder borrar su clave antigua.
  - Purgado automÃ¡tico en Flash (`gap_drop_link_key_for_bd_addr` / `gap_delete_bonding`) cuando un mando transmite en modo emparejamiento *Inquiry* sin sesiÃ³n activa o cuando falla `HCI_EVENT_AUTHENTICATION_COMPLETE_EVENT`, `HCI_EVENT_SIMPLE_PAIRING_COMPLETE` o `SM_EVENT_PAIRING_COMPLETE`.
- **Estabilidad de vinculaciÃ³n de mandos nuevos + `1000 Hz` nativo (`main.c`, `bluepad32_xinput_bridge.c`):**
  - Restaurado `btstack_run_loop_execute()` nativo con timer exacto de `1 ms` (`btstack_run_loop_set_timer(ts, 0)` -> `+1 ms` = `1000 Hz`) y parÃ¡metros nativos de radio BLE/Classic en CYW43439, eliminando la contenciÃ³n durante el cÃ¡lculo criptogrÃ¡fico ECC y escritura Flash TLV al emparejar mandos nuevos, y ampliando la ventana de emparejamiento a **`60 s`**.

## [v1.2.0] - 2026-12-05

### Corregido (Compatibilidad Total con Servidores Stealth como `xbGuard` sin Desenchufar Pico W) + Latencia Ultra-MÃ­nima (`1000 Hz`)
- **Eliminado el bloqueo intermitente de mandos al usar `xbGuard` u otros servidores stealth (`main.c`, `xinput_device.c`, `UsbdSecPatchPlugin.cpp`):**
  - **Causa 1 resuelta (Auto-desconexiÃ³n USB prematura durante pausas/autenticaciÃ³n/reinicios suaves de `xbGuard`):**
    - En `v1.1.0`, si `xbGuard` pausaba el bus/DPC mÃ¡s de `2.5 s` durante autenticaciÃ³n XOSC/KV/inicio de sesiÃ³n o hacÃ­a un reinicio suave (`HalReturnToFirmware`, donde los `5V` USB no se apagan), la Pico W ejecutaba un pulso `tud_disconnect()` de apenas `150 ms` o interrumpÃ­a la enumeraciÃ³n en curso, dejando el endpoint OHCI en estado detenido (`ED_HALTED`) hasta desenchufar fÃ­sicamente la Pico W.
    - Ahora `xinput_device.c` distingue explÃ­citamente el estado configurado (`SET_CONFIGURATION(1)` recibido en `pico_hub_open()`) frente al no configurado, registra la marca de tiempo exacta de enumeraciÃ³n (`tud_pico_last_enum_ms()`) para **no interrumpir jamÃ¡s una enumeraciÃ³n activa**, tolera pausas de hasta `9 s` una vez configurado, elimina el tope rÃ­gido de `30` reintentos tras reinicios suaves y utiliza pulsos limpios de **`650..750 ms`** equivalentes a un reconectado fÃ­sico real en el Root Hub OHCI.
  - **Causa 2 resuelta (PÃ©rdida o reasignaciÃ³n de enlaces virtuales en `XAM` tras carga de `xbGuard` / HUD):**
    - `UsbdSecPatchPlugin.cpp` ahora importa `XamUserLookupDevice` (`xam.xex @521`) y audita en vivo cada `80 ms` que los contextos virtuales (`0x10000005..0x10000008`) sigan enlazados en la tabla interna de `XAM` (con respaldo por `lastKernelReadTick` / `g_LastXamInputPollTick`). Si `xbGuard` o un cambio de perfil limpia el enlace, el plugin lo **re-enlaza automÃ¡ticamente en milisegundos** sin necesidad de desconectar la Pico W.
  - **Causa 3 resuelta (RestauraciÃ³n de `savedEndpoint`, pool USBD de 8 entradas y cachÃ© `XAM`):**
    - Corregida la restauraciÃ³n `ext->interruptTrb.savedEndpoint = ext->interruptTrb.endpoint` en `OnPicoInterruptInComplete`, aÃ±adido re-arme seguro cuando `UsbdQueueAsyncTransfer` devuelve error temporal (`!inTransferArmed`), ampliado `g_PicoExtPool` a `8` entradas e incrementado `pdwPacketNumber` en cada lectura de `XInputdReadStateHook` para impedir que `XAM` retenga un `XINPUT_GAMEPAD` en cero tras cerrar menÃºs superpuestos de `xbGuard`.
- **Latencia reducida al mÃ­nimo fÃ­sico (`1000 Hz` USB + SRAM + `__wfe` + BLE `7.5 ms`):**
  - **USB Interrupt IN a `1000 Hz` (`bInterval = 1 ms`) y OUT a `500 Hz` (`2 ms`):** Reduce la espera de bus OHCI de `0..4 ms` a **`0..1 ms`** (`usb_descriptors.c`).
  - **Bucle reactivo por interrupciÃ³n `__wfe()` (`< 1 Âµs`) y drenado inmediato:** `main.c` despierta al instante tras cada IRQ de hardware USB/BT bajo `async_context_acquire_lock_blocking`, y `bp32_plat_on_controller_data` drena eventos USB antes de enviar la trama de `64 bytes` en el mismo microsegundo en que llega el paquete Bluetooth.
  - **Ruta crÃ­tica en SRAM (`0x20000xxx`) y cero bloqueo UART:** Funciones crÃ­ticas (`bp32_plat_on_controller_data`, `bp32_xinput_flush_dirty_hub`, `tud_pico_hub_send`, `tud_pico_service_usb_nonblocking`) fijadas en SRAM interna sin fallos de cachÃ© XIP Flash, y desactivado `stdio_uart` a `115200` baudios para eliminar bloqueos de `7..15 ms`.
  - **BLE a `7.5..11.25 ms` con latencia de perifÃ©rico `0`:** `gap_set_connection_parameters` optimizado para mandos BLE (Xbox Series, 8BitDo BLE, HOGP) sin tocar las polÃ­ticas Classic BR/EDR de Nintendo, PS3 ni PS4.
  - **Hilo de sistema Xbox 360 a `200 Hz` (`5 ms`, `THREAD_PRIORITY_ABOVE_NORMAL`):** Reduce la latencia de enlace inicial y vibraciÃ³n a `<= 5 ms` (`40 Hz` de tasa de actualizaciÃ³n hÃ¡ptica).

## [v1.1.0] - 2026-12-03

### RediseÃ±o ArquitectÃ³nico Mayor (SoluciÃ³n Definitiva a Slots 1..4 en Xbox 360 + Coexistencia DinÃ¡mica)
- **Eliminada por completo la dependencia del driver `Wgc` (`0x045E:0x028E`) para la Pico W (`usb_descriptors.c`, `xinput_device.c`, `UsbdSecPatchPlugin.cpp`):**
  - **Causa raÃ­z confirmada en consola:** Al exponer 4 interfaces XInput (`0xFF/0x5D/0x01`) bajo `VID 0x045E / PID 0x028E`, el driver interno `Wgc` de `xboxkrnl.exe` ocupaba de inmediato los 4 slots de jugador de la Xbox 360 (incluso sin mandos Bluetooth encendidos, impidiendo que `XamUserBindDeviceCallback` tuviera slots libres y devolviendo `0xFF`) y internamente solo procesaba la interfaz 2 (`EP 0x82 / 0x02`), dejando inoperativos los Slots 1, 3 y 4.
  - **Nueva arquitectura Hub HID AtÃ³mico de 64 bytes (`VID 0x1209 / PID 0x3604`, clase HID `0x03`):**
    - La Pico W transmite el estado completo de **los 4 mandos Bluetooth (`slots[0..3]`) dentro de una Ãºnica trama atÃ³mica de 64 bytes por `EP IN 0x81`** (`250 Hz` / `4 ms` + envÃ­o inmediato ante cambios), haciendo matemÃ¡ticamente imposible cualquier asimetrÃ­a entre Slot 1, Slot 2, Slot 3 y Slot 4.
    - `Pico4XInputPlugin.xex` intercepta `HidAddDevice` (`0x800E4D68` Retail `17559` / `0x8011AE38` Devkit `17489`) y `HidRemoveDevice` (`0x800E4D28` / `0x8011ADF8`, arquitectura probada de `hiddriver360`), configurando `EP IN 0x81` y `EP OUT 0x01` directamente sobre `USBD` sin intervenciÃ³n alguna de `Wgc`.
- **AsignaciÃ³n dinÃ¡mica bajo demanda de jugadores (`P1..P4`) y coexistencia real con mandos cableados/RF:**
  - La Pico W ocupa **0 slots en Xbox 360** mientras no haya mandos Bluetooth encendidos.
  - Cada mando Bluetooth que se enciende se enlaza dinÃ¡micamente en `XAM` mediante `XamUserBindDeviceCallback` (`0xA7553952 + slot`, contexto `0x10000005 + slot`) tomando el primer jugador libre (`P1..P4`), encendiendo su cuadrante en el Ring of Light y liberÃ¡ndolo al instante cuando el mando se apaga.
  - Convive sin conflictos con 1, 2 o 3 mandos originales de Xbox 360 (cableados o inalÃ¡mbricos RF), sincronizando por `EP OUT 0x01` tanto la **vibraciÃ³n (rumble)** como el **LED/barra RGB del mando** con el nÃºmero de jugador real asignado por la Xbox 360.
- **Mantenida cero latencia Bluetooth y arranque seguro en `ABadAvatar`:**
  - Se conserva Ã­ntegra la pila Bluetooth/GAP de `v1.0.3` (cero latencia verificada en Nintendo, PS3 y PS4 y persistencia en Flash) y el reintento USB suave sin desmontar `Usb:`.
- **Requisito importante de actualizaciÃ³n:** Deben actualizarse **ambos** archivos (`pico_bluepad32_4xinput.uf2` y `Pico4XInputPlugin.xex`) a `v1.1.0`.

## [v1.0.4] - 2026-12-03

### Corregido (Conflicto de Slots 1..4 en Xbox 360: Solo Funcionaba el Slot 2 / P2)
- **DirecciÃ³n Retail `17559` corregida en `XamUserBindDeviceCallback` (`UsbdSecPatchPlugin.cpp`):**
  - Se corrigiÃ³ la direcciÃ³n PowerPC usada para Retail `17559` (`!g_IsDevkit`), que por error apuntaba a la direcciÃ³n Devkit (`0x817A34B8`) y dejaba `XamUserBindDeviceCallback == nullptr`, impidiendo que `ReconcileVirtualBindings()` y `XInputdReadStateHook` enlazaran los slots `1, 3 y 4`. Ahora usa **`0x816D9060`** en Retail `17559` y **`0x817A34B8`** en Devkit `>= 17489`, con verificaciÃ³n de firma PPC e instalaciÃ³n segura de Detour.
- **Aislamiento determinÃ­stico frente a `Wgc` (`XamUserBindDeviceHook`, `UsbdAddDeviceCompleteHook`, seguimiento `EP OUT`):**
  - Se eliminÃ³ la heurÃ­stica `wgcLive` que confundÃ­a mandos inalÃ¡mbricos RF Xbox 360 o canales `Wgc` parcialmente enlazados (`0x82` / Slot 2) e impedÃ­a enlazar `Slot 1, 3 y 4` en `XAM`.
  - Ahora cada mando Bluetooth conectado en la Pico W (`Slot 1..4`) se vincula de forma determinÃ­stica mediante `XamUserBindDeviceCallback` (`0x10005000..0x10005003`), sincronizando `mappedUser` en `XInputdReadStateHook`, `XamInputGetStateHook`, `XamInputGetCapabilitiesExHook`, `XamInputSetStateHook` y `XamInputSendXenonButtonPress` sin sobrescribir mandos Xbox 360 reales (cableados o RF) en consultas `XUSER_INDEX_ANY` y evitando doble jugador con `Wgc`.
  - Corregido `*pbUnknown = FALSE` en `XInputdReadStateHook` (alineado con `hiddriver360`), aÃ±adida barrera `__lwsync()` entre `gamepadState` y `packetNumber`, y conciliaciÃ³n continua cada `50 ms` desde `NotificationWorkerThread` sin quedar bloqueada durante los popups HUD de `2.5 s`.
- **Conservada cero latencia y compatibilidad `ABadAvatar` (`main.c`, `bluepad32_xinput_bridge.c`):**
  - Se mantienen intactos los ajustes Bluetooth/GAP de `v1.0.3` que eliminaron por completo la latencia en Nintendo, PS3 y PS4 y conservan el guardado en Flash; se amplÃ­a el reintento de reconexiÃ³n USB suave en `main.c` a `24` intentos (`~123 s`, solo cuando `tud_mounted() && !tud_xinput_host_active()`) para cubrir arranques lentos de `ABadAvatar`.
- **Binarios (`v1.0.4`):**
  - `Pico4XInputPlugin.xex` (`Pico4XInputPlugin v1.0.4 activo`)
  - `pico_bluepad32_4xinput.uf2` (en `releases/v1.0.4/` y GitHub Releases `v1.0.4`)

## [v1.0.3] - 2026-12-03

### Corregido (Lag de ~2 s en Nintendo/GenÃ©ricos + Botones/Joysticks en PS3/PS4 en Xbox 360)
- **Eliminado el lag de 2 segundos en mandos Nintendo Switch / genÃ©ricos (`bluepad32_xinput_bridge.c`, `main.c`):**
  - Se restauraron las polÃ­ticas GAP predeterminadas de Bluepad32 (`allow_role_switch` y `link_policy_settings` estÃ¡ndar con `PAGE_SCAN_MODE_INTERLACED` y `hci_set_master_slave_policy(HCI_ROLE_MASTER)` nativo), eliminando `gap_set_allow_role_switch(false)`, `gap_request_role(HCI_ROLE_MASTER)`, `gap_set_page_scan_activity(0x0200, 0x0024)` y `gap_request_security_level()` anticipado en `HCI_EVENT_CONNECTION_COMPLETE`, los cuales provocaban bloqueos/renegociaciones de hasta ~2 s en clones Nintendo Switch.
  - La desactivaciÃ³n de *Sniff Mode* (`gap_sniff_mode_exit` + `hci_write_link_policy_settings`) se aplica **Ãºnicamente** a mandos PlayStation (`PICO_BT_KIND_PLAYSTATION` / PS3 y PS4) ya inicializados, sin alterar el enlace Bluetooth de Nintendo ni genÃ©ricos.
  - Se eliminÃ³ `usb_poll_ds_handler` (`DATA_SOURCE_CALLBACK_POLL`) para no ejecutar `tud_task_ext()` en cada ciclo IRQ de CYW43439, manteniendo el timer determinÃ­stico de `1 ms` con keepalive XInput estÃ¡ndar de `4 ms` (`250 Hz`, idÃ©ntico a `v0.9`) mÃ¡s envÃ­o inmediato ante cambios.
- **Corregido bloqueo de botones y joysticks en Xbox 360 donde solo respondÃ­a el botÃ³n Home (`UsbdSecPatchPlugin.cpp`):**
  - AÃ±adido Detour de kernel sobre **`xboxkrnl.exe!XInputdReadState (@486)`** ademÃ¡s de **`XamInputGetState (@401)`**, **`XamInputGetCapabilitiesEx (@685)`** y **`XamInputSetState (@402)`** para cubrir Dashboard (`dash.xex`), GuÃ­a Xbox (`hud.xex`), Keystrokes y juegos simultÃ¡neamente.
  - AÃ±adido enlace virtual seguro mediante **`XamUserBindDeviceCallback`** (verificado con firma PPC en Retail `17559` desde `NotificationWorkerThread` en `PASSIVE_LEVEL`, fuera de DPC USB) cuando `Wgc` no enlaza un puerto Bluetooth o este fue pre-conectado en `ABadAvatar`, evitando duplicar mandos si `Wgc` o un mando cableado ya ocupan el puerto.
- **RecuperaciÃ³n automÃ¡tica `ABadAvatar` mejorada (`xinput_device.c`):**
  - `tud_xinput_host_active()` ahora valida actividad USB reciente (`< 2500 ms`), permitiendo reenlace suave si la consola detuvo el *polling* tras fallar autenticaciÃ³n previa a la carga del plugin.
- **Binarios (`v1.0.3`):**
  - `Pico4XInputPlugin.xex` (`Pico4XInputPlugin v1.0.3 activo`)
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0.3`)

## [v1.0.2] - 2026-12-03

### Corregido (Conflictos en Xbox 360: Solo funcionaba el botÃ³n Home)
- **Eliminada lectura errÃ³nea de `trb->controllerIndex` en `UsbdQueueAsyncTransferHook` y `ResolvePicoSlotForUser` (`UsbdSecPatchPlugin.cpp`):**
  - En USBD de Xbox 360, `trb->controllerIndex` lo rellena `UsbdQueueAsyncTransfer` despuÃ©s de ejecutarse e identifica el controlador de bus USB (OHCI `0/1`), no el puerto de jugador Xbox (`0..3`).
  - Al llegar `0` antes de la llamada para las 4 interfaces (`0x81..0x84`), la primera interfaz que encolaba un TRB acaparaba `mappedUser = 0` (`anyMapped = true`), bloqueando el resto de slots en `XamInputGetStateHook`, `XamInputGetCapabilitiesExHook` y `XamInputSetStateHook` mientras el atajo directo `XamInputSendXenonButtonPress` del botÃ³n Home/PS seguÃ­a funcionando.
  - Nuevo mapeo determinÃ­stico con `ResolveConnectedPicoSlot()` y `ResolveUserForPicoSlot()` que respeta mandos Xbox 360 cableados reales (`bcdDevice != 0x0490`) y atiende consultas `XUSER_INDEX_ANY` (`0xFF`), `XUSER_INDEX_FOCUS` (`0xFD`) y `XINPUT_FLAG_ANYUSER` (`0x40000000`).
- **Limpieza de cachÃ© de instrucciones PowerPC en trampolines (`Detours.h`):**
  - `Detour::Install()` ahora ejecuta `KeSweepIcacheRange` sobre `TrampolineAddress` ademÃ¡s de `HookSource`, evitando desincronizaciÃ³n de cachÃ© L1 I/D en Xbox 360 al ejecutar los hooks `XamInput` y `Usbd`.
- **Estabilidad USB en OHCI Xbox 360 (`usb_descriptors.c`, `main.c`):**
  - Restaurado `bInterval = 4` (`4 ms` / `250 Hz` estÃ¡ndar de mando Xbox 360) en los 4 endpoints Interrupt IN (`0x81..0x84`) para evitar saturaciÃ³n/conflictos en el bus OHCI de Xbox 360 junto a `Usb:` (`ABadAvatar`) y mandos cableados, manteniendo envÃ­o inmediato al cambiar datos Bluetooth (`g_report_dirty[]`) y keepalive cada `8 ms`.
  - Ampliado a `12` reintentos acotados (`8 s..63 s`) el reenlace suave USB en arranque `ABadAvatar`.
- **Binarios (`v1.0.2`):**
  - `Pico4XInputPlugin.xex` (`Pico4XInputPlugin v1.0.2 activo`)
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0.2`)

## [v1.0.1] - 2026-12-02

### Corregido (RegresiÃ³n CrÃ­tica de VinculaciÃ³n / Emparejamiento Bluetooth)
- **Corregido fallo total al emparejar y conectar mandos (`bluepad32_xinput_bridge.c`):**
  - **Eliminado `gap_enable_link_watchdog(20)`:** En BTstack (`hci.c`), el *automatic flush timeout* (`20 ms`) no solo descarta paquetes, sino que al recibir `HCI_EVENT_FLUSH_OCCURRED` cierra de inmediato la conexiÃ³n (`SEND_DISCONNECT`) durante el intercambio lento de SSP, lectura de nombre remoto o descriptor HID SDP.
  - **Eliminado `gap_qos_set(4000 us)` al conectar (`HCI_EVENT_CONNECTION_COMPLETE` / `device_ready`):** Evita enviar `HCI_QoS_Setup` antes o durante el handshake de autenticaciÃ³n/LMP que numerosos mandos y clones PS3/PS4 rechazan o bloquean al emparejar.
  - **Restaurados parÃ¡metros nativos de escaneo/conexiÃ³n BLE de Bluepad32:** Se eliminaron `gap_set_scan_parameters` y `gap_set_connection_parameters` personalizados que interferÃ­an con la detecciÃ³n y conexiÃ³n inicial de mandos BLE (Xbox Series, Joy-Con/Switch, BLE genÃ©ricos).
- **ReconexiÃ³n USB acotada para `ABadAvatar` (`main.c`):**
  - El ciclo de reconexiÃ³n suave (`tud_disconnect`/`tud_connect`) ahora solo se ejecuta cuando el host enumerÃ³ (`tud_mounted()`), aÃºn no hay actividad XInput y hasta un mÃ¡ximo de **8 reintentos** en los primeros `~45 s`, evitando reinicios USB infinitos al usar cargador o PC sin juego abierto.
- **Mantenido de `v1.0.0`:** Pipeline USB a `1000 Hz` (`bInterval = 1 ms`), reenvÃ­o inmediato con `g_report_dirty[]`, pausa de *Inquiry/BLE scan* a los `10 s` tras conectar un mando (reactivable con `Back + Start` 800 ms), sin *Sniff Mode*, Master Ãºnico y arranque seguro en `ABadAvatar`.
- **Binarios (`v1.0.1`):**
  - `Pico4XInputPlugin.xex`
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0.1`)

## [v1.0.0] - 2026-12-02

### Corregido y Optimizado (Latencia Ultra-Baja + Arranque Seguro `ABadAvatar`)
- **Arranque sin congelamientos en `ABadAvatar` con Pico W conectada (`UsbdSecPatchPlugin.cpp`, `xinput_device.c`, `main.c`):**
  - Eliminados por completo `UsbdPowerDownNotification()`, `MmFreePhysicalMemory()` y `UsbdDriverEntry()` del plugin Xbox 360 para no desmontar ni corromper el pendrive `Usb:` del exploit `ABadAvatar`.
  - La Pico W detecta si el host aÃºn no acepta las interfaces XInput (`!tud_xinput_host_active()`) y realiza una reconexiÃ³n USB suave no bloqueante (`tud_disconnect` / `tud_connect` 150 ms) tras `6000 ms` y cada `4500 ms` hasta que `WgcAddDevice` parcheado comienza el polling, sin tocar otros puertos USB.
- **ReducciÃ³n agresiva de latencia Bluetooth en PS3, PS4, Nintendo y Xbox (`bluepad32_xinput_bridge.c`, `usb_descriptors.c`, `main.c`):**
  - **Cero contenciÃ³n de radio en CYW43439:** Se detiene automÃ¡ticamente `gap_inquiry` y el escaneo BLE (`uni_bt_stop_scanning_safe()`) `10 s` despuÃ©s de vincular un mando (manteniendo **Page Scan** activo para reconexiones automÃ¡ticas de mandos guardados). Para vincular mandos nuevos mientras se juega, basta mantener `Select/Back + Start` durante `800 ms` (`30 s` de ventana de emparejamiento).
  - **Escaneo BLE y conexiÃ³n rÃ¡pida:** Ciclo de escaneo BLE ajustado a 25 % (`96 / 24` frente al 100 % previo de Bluepad32) e intervalo BLE de `7.5â11.25 ms` (`gap_set_connection_parameters`).
  - **QoS y Watchdog Baseband BR/EDR (PS3 / PS4 / Nintendo):** `gap_qos_set(handle, HCI_SERVICE_TYPE_BEST_EFFORT, 0, 0, 4000, 4000)` para solicitar `T_poll` de `4 ms`, y `gap_enable_link_watchdog(20)` (`automatic_flush_timeout` de `20 ms`) para descartar tramas viejas atascadas y evitar acumulaciÃ³n de cola.
  - **Pipeline USB `1000 Hz` sin colas atrasadas (inspirado en las lecciones de colas de *PepoMote*):** Endpoints IN USB ajustados a `bInterval = 1 ms`, callback `tud_xinput_n_tx_complete_cb()` con bandera `g_report_dirty[]` para reenvÃ­o inmediato al completarse la transferencia y keepalive espaciado a `16 ms` para no saturar `EP IN` con reportes repetidos.
  - **Throttle para clones PS3/PS4:** LÃ­mite de vibraciÃ³n (`>= 60 ms`) para no saturar el canal doble `ctrl + intr` de clones PS3 ni los reportes `0x11` de clones PS4.
- **Binarios (`v1.0`):**
  - `Pico4XInputPlugin.xex`
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0`)

## [v0.9.1] - 2026-12-02

### Corregido y Optimizado
- **Arranque con `ABadAvatar` y Pico W pre-conectada (`UsbdSecPatchPlugin.cpp`):**
  - Movido el reinicio del stack USB (`UsbdPowerDownNotification` / `UsbdDriverEntry`) fuera de `DllMain` hacia el hilo en segundo plano tras una espera segura de `2500 ms` (y solo si `g_ActiveInterfacesBitmask == 0`), evitando carreras mientras `ABadAvatar` lee plugins desde `Usb:\`.
  - Ajustada la espera inicial de notificaciones HUD (`XNotifyQueueUI`) para mostrar los avisos cuando el Dashboard ha terminado de cargar.
- **Coexistencia con mandos Xbox 360 cableados (`usb_descriptors.c` + `UsbdSecPatchPlugin.cpp`):**
  - Diferenciada la Pico W mediante `bcdDevice = 0x0490` (manteniendo `VID 0x045E` / `PID 0x028E`) frente a mandos Xbox 360 cableados estÃ¡ndar (`0x0114`).
  - `UsbdOpenEndpointHook`, `UsbdQueueAsyncTransferHook` y `UsbdRemoveDeviceCompleteHook` filtran estrictamente `bcdDevice == 0x0490` para la Pico W y rastrean por separado los mandos Xbox 360 cableados (`trb->controllerIndex` y respaldo secuencial) mediante `ResolvePicoSlotForUser()`, evitando bloqueos mutuos y desplazando automÃ¡ticamente los mandos Bluetooth a los puertos libres (`P2..P4`).
- **Persistencia en Flash de mandos PS4 genÃ©ricos (`bluepad32_xinput_bridge.c` + `btstack_ps4_bonding.patch`):**
  - Mantiene `GENERAL_BONDING` activo en `hci.c` aunque un clon PS4 envÃ­e `NO_BONDING` durante el intercambio de capacidades IO SSP, y respalda cada `HCI_EVENT_LINK_KEY_NOTIFICATION` no nula directamente en Flash TLV (`gap_store_link_key_for_bd_addr`).
  - Permite que mandos ya vinculados (`gap_bonded`) autentiquen al reconectar por L2CAP (`l2cap.c`) e inicia `gap_request_security_level(..., LEVEL_2)` al recibir `HCI_EVENT_CONNECTION_COMPLETE`.
- **Latencia reducida en mandos PS4 genÃ©ricos y mÃºltiples mandos (`bluepad32_xinput_bridge.c`, `main.c`, `sdkconfig.h`, `btstack_config.h`):**
  - Desactivado `LM_LINK_POLICY_ENABLE_SNIFF_MODE` globalmente y por enlace (`HCI_EVENT_MODE_CHANGE` -> `gap_sniff_mode_exit`).
  - Desactivado `gap_set_allow_role_switch(false)` y forzado rol **Master** (`gap_request_role(..., HCI_ROLE_MASTER)`) para evitar Scatternet cuando coexisten mandos distintos (ej. Nintendo + PS4).
  - DeduplicaciÃ³n y limitaciÃ³n de tasa (`>= 45 ms`) de reportes USB OUT (rumble/LEDs), diferido inicial de barra RGB/vibraciÃ³n (`180 ms`), envÃ­o inmediato al cambiar reporte XInput, `btstack_data_source_t` para TinyUSB y desactivaciÃ³n de logs `INFO` por UART (`CONFIG_BLUEPAD32_LOG_LEVEL = 1`).
- **Binarios actualizados (`releases/v0.9.1/`):**
  - `pico_bluepad32_4xinput.uf2`
  - `Pico4XInputPlugin.xex`

## [v0.9.0] - 2026-12-02

### AÃ±adido / Implementado
- **Firmware Raspberry Pi Pico W (`firmware-pico-w/`):**
  - Dispositivo USB compuesto TinyUSB con **4 interfaces XInput independientes** (Player 1 a Player 4) con `bInterfaceClass = 0xFF`, `bInterfaceSubClass = 0x5D`, `bInterfaceProtocol = 0x01` y descriptor especÃ­fico de 17 bytes (`0x21`).
  - AsignaciÃ³n de pares de endpoints exclusivos por jugador:
    - Interfaz 0 (Player 1): `EP IN 0x81`, `EP OUT 0x01`
    - Interfaz 1 (Player 2): `EP IN 0x82`, `EP OUT 0x02`
    - Interfaz 2 (Player 3): `EP IN 0x83`, `EP OUT 0x03`
    - Interfaz 3 (Player 4): `EP IN 0x84`, `EP OUT 0x04`
  - IntegraciÃ³n completa de **Bluepad32** (Ricardo Quesada) + **BTstack** (Bluetooth Classic BR/EDR + BLE) para conectar hasta **4 mandos Bluetooth simultÃ¡neos**:
    - Mandos **Xbox** (Xbox One S/X, Series X|S, Elite 2)
    - Mandos **PlayStation** (PS3 DualShock 3, PS4 DualShock 4, PS5 DualSense, PS Move)
    - Mandos **Nintendo** (Switch Pro, Switch 2, Joy-Con, Wii Remote / Classic / Wii U Pro)
    - Mandos **Bluetooth genÃ©ricos** (8BitDo, Android HID, Stadia, genÃ©ricos)
  - Soporte bidireccional de vibraciÃ³n (rumble) y LEDs de jugador / barra RGB por slot.
  - Arquitectura unificada en Core 0 con timer de `1 ms` para TinyUSB y envÃ­o de reportes XInput de 20 bytes cada `4 ms`, garantizando persistencia de emparejamientos en Flash (`btstack_tlv_flash_bank`).
- **Plugin Xbox 360 (`xbox360-plugin/`):**
  - Parche en memoria para `UsbdIsDeviceAuthenticated` y `WgcAddDevice` (basado en `UsbdSecPatch` de InvoxiPlayGames) compatible con **Retail 17559 (`ABadAvatar` / `BadUpdate` / `RGH`)** y **Devkit 17489**.
  - Hooks PowerPC con `Detours` (basado en `hiddriver360` de EinTim23) sobre `UsbdOpenEndpoint`, `UsbdQueueAsyncTransfer`, `UsbdRemoveDeviceComplete`, `XamInputGetState`, `XamInputGetCapabilitiesEx` y `XamInputSetState`.
  - Mapeo directo de las 4 interfaces USB (`0x81..0x84`) hacia los 4 slots de jugador de Xbox 360 (`0..3`), conversiÃ³n Little-Endian â Big-Endian y soporte para botÃ³n Guide.
  - Cola de notificaciones HUD (`XNotifyQueueUI`) en hilo de sistema.
- **Binarios precompilados (`releases/v0.9/`):**
  - `pico_bluepad32_4xinput.uf2`
  - `Pico4XInputPlugin.xex`
