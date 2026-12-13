# Changelog

Todas las novedades relevantes de este proyecto se documentan aqu� siguiendo versionado sem�ntico.

## [v1.2.2] - 2026-12-12

### Corregido (Regresiones de v1.2.1: mandos no vinculaban, clones PS4 se desconectaban a los 5 s, latencia aumentada)
- **Causa ra�z:** v1.2.1 borraba de Flash la Link Key de todo mando que apareciera en la b�squeda (Inquiry). Un mando reci�n vinculado sigue visible en modo emparejamiento, as� que su clave se borraba al instante (no vinculaba / se cortaba a los ~5 s) y cada borrado bloqueaba la CPU por la escritura en Flash (picos de latencia).
- Eliminado el borrado de claves por Inquiry. Solo se borra la clave cuando el mando la rechaza expl�citamente (PIN_OR_KEY_MISSING), que es el caso real de un mando usado en otro dispositivo.
- Revertido el parche de l2cap.c que aceptaba conexiones HID entrantes sin autenticar (causaba desconexi�n de clones PS4); se vuelve al comportamiento de v1.2.0.
- Restaurado el cifrado anticipado con Link Key guardada para toda conexi�n (como v1.2.0) y la ventana de b�squeda a 10 s (en v1.2.1 eran 60 s, ocupando la antena y subiendo la latencia). Combo Back+Start abre 30 s.
- Se conserva: vinculaci�n PS3 por cable USB, MAC en el descriptor, blindaje xbGuard, USB 1000 Hz.
## [v1.2.1] - 2026-12-05

### Corregido (Emparejamiento de Mandos Nuevos, Mandos Usados en Otro Dispositivo y Mandos PS3 / Clones PS3)
- **Vinculación automática por cable USB de mandos PS3 y clones PS3 directamente en Xbox 360 (`UsbdSecPatchPlugin.cpp`, `bluepad32_xinput_bridge.c`, `usb_descriptors.c`):**
  - La Pico W transmite su dirección MAC Bluetooth local de `6 bytes` verificada por XOR hacia la Xbox 360 (y la expone también en su número de serie USB `BP32-XX:XX:XX:XX:XX:XX` al conectarla en PC).
  - Al conectar cualquier mando **PS3 original o clon PS3 (`VID 0x054C / PID 0x0268` o `0x042F`) por cable USB a cualquier puerto de la Xbox 360**, `HidAddDeviceHook` despierta el chip (`GET_REPORT 0x03F2`), graba automáticamente la MAC Bluetooth de la Pico W mediante `SET_REPORT Feature 0x03F5` (`sixpair`) y muestra en pantalla **`Mando PS3 vinculado! Desconecta cable y pulsa PS`** sin necesitar PC ni herramientas externas.
- **Soporte Bluetooth completo para clones PS3 (`l2cap.c`, `uni_bt_bredr.c`, `uni_hid_parser_ds3.c`):**
  - En `l2cap.c`, las conexiones entrantes `PSM_HID_CONTROL (0x0011)` y `PSM_HID_INTERRUPT (0x0013)` sin *Link Key* previa (`!gap_bonded`) ya no son desconectadas por `hci_disconnect_security_block` cuando un chip clon PS3 moderno anuncia soporte SSP en LMP, aceptándose en `LEVEL_0` mientras que los mandos ya vinculados (`gap_bonded`: PS4, Switch, Xbox) conservan cifrado `LEVEL_2`.
  - Para clones PS3 que sí entran en modo *Inquiry* Bluetooth (`PLAYSTATION(R)3*`, `Sony PLAYSTATION(R)3*`, `PS3 Controller`, `P3 Controller`, `SIXAXIS`), `uni_bt_bredr.c` abre los canales L2CAP salientes en `LEVEL_0` y amplía a `350 ms` el margen inicial tras el comando Sixaxis `0xF4`.
- **Re-emparejamiento limpio de mandos que se usaron en otro dispositivo (`bluepad32_xinput_bridge.c`, `uni_bt_le.c`):**
  - Eliminada la petición prematura de `gap_request_security_level(..., LEVEL_2)` en conexiones salientes (Name Request / SDP) que hacía fallar con `PIN_OR_KEY_MISSING (0x06)` a mandos previamente vinculados y llevados a otro equipo antes de poder borrar su clave antigua.
  - Purgado automático en Flash (`gap_drop_link_key_for_bd_addr` / `gap_delete_bonding`) cuando un mando transmite en modo emparejamiento *Inquiry* sin sesión activa o cuando falla `HCI_EVENT_AUTHENTICATION_COMPLETE_EVENT`, `HCI_EVENT_SIMPLE_PAIRING_COMPLETE` o `SM_EVENT_PAIRING_COMPLETE`.
- **Estabilidad de vinculación de mandos nuevos + `1000 Hz` nativo (`main.c`, `bluepad32_xinput_bridge.c`):**
  - Restaurado `btstack_run_loop_execute()` nativo con timer exacto de `1 ms` (`btstack_run_loop_set_timer(ts, 0)` -> `+1 ms` = `1000 Hz`) y parámetros nativos de radio BLE/Classic en CYW43439, eliminando la contención durante el cálculo criptográfico ECC y escritura Flash TLV al emparejar mandos nuevos, y ampliando la ventana de emparejamiento a **`60 s`**.

## [v1.2.0] - 2026-12-05

### Corregido (Compatibilidad Total con Servidores Stealth como `xbGuard` sin Desenchufar Pico W) + Latencia Ultra-Mínima (`1000 Hz`)
- **Eliminado el bloqueo intermitente de mandos al usar `xbGuard` u otros servidores stealth (`main.c`, `xinput_device.c`, `UsbdSecPatchPlugin.cpp`):**
  - **Causa 1 resuelta (Auto-desconexión USB prematura durante pausas/autenticación/reinicios suaves de `xbGuard`):**
    - En `v1.1.0`, si `xbGuard` pausaba el bus/DPC más de `2.5 s` durante autenticación XOSC/KV/inicio de sesión o hacía un reinicio suave (`HalReturnToFirmware`, donde los `5V` USB no se apagan), la Pico W ejecutaba un pulso `tud_disconnect()` de apenas `150 ms` o interrumpía la enumeración en curso, dejando el endpoint OHCI en estado detenido (`ED_HALTED`) hasta desenchufar físicamente la Pico W.
    - Ahora `xinput_device.c` distingue explícitamente el estado configurado (`SET_CONFIGURATION(1)` recibido en `pico_hub_open()`) frente al no configurado, registra la marca de tiempo exacta de enumeración (`tud_pico_last_enum_ms()`) para **no interrumpir jamás una enumeración activa**, tolera pausas de hasta `9 s` una vez configurado, elimina el tope rígido de `30` reintentos tras reinicios suaves y utiliza pulsos limpios de **`650..750 ms`** equivalentes a un reconectado físico real en el Root Hub OHCI.
  - **Causa 2 resuelta (Pérdida o reasignación de enlaces virtuales en `XAM` tras carga de `xbGuard` / HUD):**
    - `UsbdSecPatchPlugin.cpp` ahora importa `XamUserLookupDevice` (`xam.xex @521`) y audita en vivo cada `80 ms` que los contextos virtuales (`0x10000005..0x10000008`) sigan enlazados en la tabla interna de `XAM` (con respaldo por `lastKernelReadTick` / `g_LastXamInputPollTick`). Si `xbGuard` o un cambio de perfil limpia el enlace, el plugin lo **re-enlaza automáticamente en milisegundos** sin necesidad de desconectar la Pico W.
  - **Causa 3 resuelta (Restauración de `savedEndpoint`, pool USBD de 8 entradas y caché `XAM`):**
    - Corregida la restauración `ext->interruptTrb.savedEndpoint = ext->interruptTrb.endpoint` en `OnPicoInterruptInComplete`, añadido re-arme seguro cuando `UsbdQueueAsyncTransfer` devuelve error temporal (`!inTransferArmed`), ampliado `g_PicoExtPool` a `8` entradas e incrementado `pdwPacketNumber` en cada lectura de `XInputdReadStateHook` para impedir que `XAM` retenga un `XINPUT_GAMEPAD` en cero tras cerrar menús superpuestos de `xbGuard`.
- **Latencia reducida al mínimo físico (`1000 Hz` USB + SRAM + `__wfe` + BLE `7.5 ms`):**
  - **USB Interrupt IN a `1000 Hz` (`bInterval = 1 ms`) y OUT a `500 Hz` (`2 ms`):** Reduce la espera de bus OHCI de `0..4 ms` a **`0..1 ms`** (`usb_descriptors.c`).
  - **Bucle reactivo por interrupción `__wfe()` (`< 1 µs`) y drenado inmediato:** `main.c` despierta al instante tras cada IRQ de hardware USB/BT bajo `async_context_acquire_lock_blocking`, y `bp32_plat_on_controller_data` drena eventos USB antes de enviar la trama de `64 bytes` en el mismo microsegundo en que llega el paquete Bluetooth.
  - **Ruta crítica en SRAM (`0x20000xxx`) y cero bloqueo UART:** Funciones críticas (`bp32_plat_on_controller_data`, `bp32_xinput_flush_dirty_hub`, `tud_pico_hub_send`, `tud_pico_service_usb_nonblocking`) fijadas en SRAM interna sin fallos de caché XIP Flash, y desactivado `stdio_uart` a `115200` baudios para eliminar bloqueos de `7..15 ms`.
  - **BLE a `7.5..11.25 ms` con latencia de periférico `0`:** `gap_set_connection_parameters` optimizado para mandos BLE (Xbox Series, 8BitDo BLE, HOGP) sin tocar las políticas Classic BR/EDR de Nintendo, PS3 ni PS4.
  - **Hilo de sistema Xbox 360 a `200 Hz` (`5 ms`, `THREAD_PRIORITY_ABOVE_NORMAL`):** Reduce la latencia de enlace inicial y vibración a `<= 5 ms` (`40 Hz` de tasa de actualización háptica).

## [v1.1.0] - 2026-12-03

### Rediseño Arquitectónico Mayor (Solución Definitiva a Slots 1..4 en Xbox 360 + Coexistencia Dinámica)
- **Eliminada por completo la dependencia del driver `Wgc` (`0x045E:0x028E`) para la Pico W (`usb_descriptors.c`, `xinput_device.c`, `UsbdSecPatchPlugin.cpp`):**
  - **Causa raíz confirmada en consola:** Al exponer 4 interfaces XInput (`0xFF/0x5D/0x01`) bajo `VID 0x045E / PID 0x028E`, el driver interno `Wgc` de `xboxkrnl.exe` ocupaba de inmediato los 4 slots de jugador de la Xbox 360 (incluso sin mandos Bluetooth encendidos, impidiendo que `XamUserBindDeviceCallback` tuviera slots libres y devolviendo `0xFF`) y internamente solo procesaba la interfaz 2 (`EP 0x82 / 0x02`), dejando inoperativos los Slots 1, 3 y 4.
  - **Nueva arquitectura Hub HID Atómico de 64 bytes (`VID 0x1209 / PID 0x3604`, clase HID `0x03`):**
    - La Pico W transmite el estado completo de **los 4 mandos Bluetooth (`slots[0..3]`) dentro de una única trama atómica de 64 bytes por `EP IN 0x81`** (`250 Hz` / `4 ms` + envío inmediato ante cambios), haciendo matemáticamente imposible cualquier asimetría entre Slot 1, Slot 2, Slot 3 y Slot 4.
    - `Pico4XInputPlugin.xex` intercepta `HidAddDevice` (`0x800E4D68` Retail `17559` / `0x8011AE38` Devkit `17489`) y `HidRemoveDevice` (`0x800E4D28` / `0x8011ADF8`, arquitectura probada de `hiddriver360`), configurando `EP IN 0x81` y `EP OUT 0x01` directamente sobre `USBD` sin intervención alguna de `Wgc`.
- **Asignación dinámica bajo demanda de jugadores (`P1..P4`) y coexistencia real con mandos cableados/RF:**
  - La Pico W ocupa **0 slots en Xbox 360** mientras no haya mandos Bluetooth encendidos.
  - Cada mando Bluetooth que se enciende se enlaza dinámicamente en `XAM` mediante `XamUserBindDeviceCallback` (`0xA7553952 + slot`, contexto `0x10000005 + slot`) tomando el primer jugador libre (`P1..P4`), encendiendo su cuadrante en el Ring of Light y liberándolo al instante cuando el mando se apaga.
  - Convive sin conflictos con 1, 2 o 3 mandos originales de Xbox 360 (cableados o inalámbricos RF), sincronizando por `EP OUT 0x01` tanto la **vibración (rumble)** como el **LED/barra RGB del mando** con el número de jugador real asignado por la Xbox 360.
- **Mantenida cero latencia Bluetooth y arranque seguro en `ABadAvatar`:**
  - Se conserva íntegra la pila Bluetooth/GAP de `v1.0.3` (cero latencia verificada en Nintendo, PS3 y PS4 y persistencia en Flash) y el reintento USB suave sin desmontar `Usb:`.
- **Requisito importante de actualización:** Deben actualizarse **ambos** archivos (`pico_bluepad32_4xinput.uf2` y `Pico4XInputPlugin.xex`) a `v1.1.0`.

## [v1.0.4] - 2026-12-03

### Corregido (Conflicto de Slots 1..4 en Xbox 360: Solo Funcionaba el Slot 2 / P2)
- **Dirección Retail `17559` corregida en `XamUserBindDeviceCallback` (`UsbdSecPatchPlugin.cpp`):**
  - Se corrigió la dirección PowerPC usada para Retail `17559` (`!g_IsDevkit`), que por error apuntaba a la dirección Devkit (`0x817A34B8`) y dejaba `XamUserBindDeviceCallback == nullptr`, impidiendo que `ReconcileVirtualBindings()` y `XInputdReadStateHook` enlazaran los slots `1, 3 y 4`. Ahora usa **`0x816D9060`** en Retail `17559` y **`0x817A34B8`** en Devkit `>= 17489`, con verificación de firma PPC e instalación segura de Detour.
- **Aislamiento determinístico frente a `Wgc` (`XamUserBindDeviceHook`, `UsbdAddDeviceCompleteHook`, seguimiento `EP OUT`):**
  - Se eliminó la heurística `wgcLive` que confundía mandos inalámbricos RF Xbox 360 o canales `Wgc` parcialmente enlazados (`0x82` / Slot 2) e impedía enlazar `Slot 1, 3 y 4` en `XAM`.
  - Ahora cada mando Bluetooth conectado en la Pico W (`Slot 1..4`) se vincula de forma determinística mediante `XamUserBindDeviceCallback` (`0x10005000..0x10005003`), sincronizando `mappedUser` en `XInputdReadStateHook`, `XamInputGetStateHook`, `XamInputGetCapabilitiesExHook`, `XamInputSetStateHook` y `XamInputSendXenonButtonPress` sin sobrescribir mandos Xbox 360 reales (cableados o RF) en consultas `XUSER_INDEX_ANY` y evitando doble jugador con `Wgc`.
  - Corregido `*pbUnknown = FALSE` en `XInputdReadStateHook` (alineado con `hiddriver360`), añadida barrera `__lwsync()` entre `gamepadState` y `packetNumber`, y conciliación continua cada `50 ms` desde `NotificationWorkerThread` sin quedar bloqueada durante los popups HUD de `2.5 s`.
- **Conservada cero latencia y compatibilidad `ABadAvatar` (`main.c`, `bluepad32_xinput_bridge.c`):**
  - Se mantienen intactos los ajustes Bluetooth/GAP de `v1.0.3` que eliminaron por completo la latencia en Nintendo, PS3 y PS4 y conservan el guardado en Flash; se amplía el reintento de reconexión USB suave en `main.c` a `24` intentos (`~123 s`, solo cuando `tud_mounted() && !tud_xinput_host_active()`) para cubrir arranques lentos de `ABadAvatar`.
- **Binarios (`v1.0.4`):**
  - `Pico4XInputPlugin.xex` (`Pico4XInputPlugin v1.0.4 activo`)
  - `pico_bluepad32_4xinput.uf2` (en `releases/v1.0.4/` y GitHub Releases `v1.0.4`)

## [v1.0.3] - 2026-12-03

### Corregido (Lag de ~2 s en Nintendo/Genéricos + Botones/Joysticks en PS3/PS4 en Xbox 360)
- **Eliminado el lag de 2 segundos en mandos Nintendo Switch / genéricos (`bluepad32_xinput_bridge.c`, `main.c`):**
  - Se restauraron las políticas GAP predeterminadas de Bluepad32 (`allow_role_switch` y `link_policy_settings` estándar con `PAGE_SCAN_MODE_INTERLACED` y `hci_set_master_slave_policy(HCI_ROLE_MASTER)` nativo), eliminando `gap_set_allow_role_switch(false)`, `gap_request_role(HCI_ROLE_MASTER)`, `gap_set_page_scan_activity(0x0200, 0x0024)` y `gap_request_security_level()` anticipado en `HCI_EVENT_CONNECTION_COMPLETE`, los cuales provocaban bloqueos/renegociaciones de hasta ~2 s en clones Nintendo Switch.
  - La desactivación de *Sniff Mode* (`gap_sniff_mode_exit` + `hci_write_link_policy_settings`) se aplica **únicamente** a mandos PlayStation (`PICO_BT_KIND_PLAYSTATION` / PS3 y PS4) ya inicializados, sin alterar el enlace Bluetooth de Nintendo ni genéricos.
  - Se eliminó `usb_poll_ds_handler` (`DATA_SOURCE_CALLBACK_POLL`) para no ejecutar `tud_task_ext()` en cada ciclo IRQ de CYW43439, manteniendo el timer determinístico de `1 ms` con keepalive XInput estándar de `4 ms` (`250 Hz`, idéntico a `v0.9`) más envío inmediato ante cambios.
- **Corregido bloqueo de botones y joysticks en Xbox 360 donde solo respondía el botón Home (`UsbdSecPatchPlugin.cpp`):**
  - Añadido Detour de kernel sobre **`xboxkrnl.exe!XInputdReadState (@486)`** además de **`XamInputGetState (@401)`**, **`XamInputGetCapabilitiesEx (@685)`** y **`XamInputSetState (@402)`** para cubrir Dashboard (`dash.xex`), Guía Xbox (`hud.xex`), Keystrokes y juegos simultáneamente.
  - Añadido enlace virtual seguro mediante **`XamUserBindDeviceCallback`** (verificado con firma PPC en Retail `17559` desde `NotificationWorkerThread` en `PASSIVE_LEVEL`, fuera de DPC USB) cuando `Wgc` no enlaza un puerto Bluetooth o este fue pre-conectado en `ABadAvatar`, evitando duplicar mandos si `Wgc` o un mando cableado ya ocupan el puerto.
- **Recuperación automática `ABadAvatar` mejorada (`xinput_device.c`):**
  - `tud_xinput_host_active()` ahora valida actividad USB reciente (`< 2500 ms`), permitiendo reenlace suave si la consola detuvo el *polling* tras fallar autenticación previa a la carga del plugin.
- **Binarios (`v1.0.3`):**
  - `Pico4XInputPlugin.xex` (`Pico4XInputPlugin v1.0.3 activo`)
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0.3`)

## [v1.0.2] - 2026-12-03

### Corregido (Conflictos en Xbox 360: Solo funcionaba el botón Home)
- **Eliminada lectura errónea de `trb->controllerIndex` en `UsbdQueueAsyncTransferHook` y `ResolvePicoSlotForUser` (`UsbdSecPatchPlugin.cpp`):**
  - En USBD de Xbox 360, `trb->controllerIndex` lo rellena `UsbdQueueAsyncTransfer` después de ejecutarse e identifica el controlador de bus USB (OHCI `0/1`), no el puerto de jugador Xbox (`0..3`).
  - Al llegar `0` antes de la llamada para las 4 interfaces (`0x81..0x84`), la primera interfaz que encolaba un TRB acaparaba `mappedUser = 0` (`anyMapped = true`), bloqueando el resto de slots en `XamInputGetStateHook`, `XamInputGetCapabilitiesExHook` y `XamInputSetStateHook` mientras el atajo directo `XamInputSendXenonButtonPress` del botón Home/PS seguía funcionando.
  - Nuevo mapeo determinístico con `ResolveConnectedPicoSlot()` y `ResolveUserForPicoSlot()` que respeta mandos Xbox 360 cableados reales (`bcdDevice != 0x0490`) y atiende consultas `XUSER_INDEX_ANY` (`0xFF`), `XUSER_INDEX_FOCUS` (`0xFD`) y `XINPUT_FLAG_ANYUSER` (`0x40000000`).
- **Limpieza de caché de instrucciones PowerPC en trampolines (`Detours.h`):**
  - `Detour::Install()` ahora ejecuta `KeSweepIcacheRange` sobre `TrampolineAddress` además de `HookSource`, evitando desincronización de caché L1 I/D en Xbox 360 al ejecutar los hooks `XamInput` y `Usbd`.
- **Estabilidad USB en OHCI Xbox 360 (`usb_descriptors.c`, `main.c`):**
  - Restaurado `bInterval = 4` (`4 ms` / `250 Hz` estándar de mando Xbox 360) en los 4 endpoints Interrupt IN (`0x81..0x84`) para evitar saturación/conflictos en el bus OHCI de Xbox 360 junto a `Usb:` (`ABadAvatar`) y mandos cableados, manteniendo envío inmediato al cambiar datos Bluetooth (`g_report_dirty[]`) y keepalive cada `8 ms`.
  - Ampliado a `12` reintentos acotados (`8 s..63 s`) el reenlace suave USB en arranque `ABadAvatar`.
- **Binarios (`v1.0.2`):**
  - `Pico4XInputPlugin.xex` (`Pico4XInputPlugin v1.0.2 activo`)
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0.2`)

## [v1.0.1] - 2026-12-02

### Corregido (Regresión Crítica de Vinculación / Emparejamiento Bluetooth)
- **Corregido fallo total al emparejar y conectar mandos (`bluepad32_xinput_bridge.c`):**
  - **Eliminado `gap_enable_link_watchdog(20)`:** En BTstack (`hci.c`), el *automatic flush timeout* (`20 ms`) no solo descarta paquetes, sino que al recibir `HCI_EVENT_FLUSH_OCCURRED` cierra de inmediato la conexión (`SEND_DISCONNECT`) durante el intercambio lento de SSP, lectura de nombre remoto o descriptor HID SDP.
  - **Eliminado `gap_qos_set(4000 us)` al conectar (`HCI_EVENT_CONNECTION_COMPLETE` / `device_ready`):** Evita enviar `HCI_QoS_Setup` antes o durante el handshake de autenticación/LMP que numerosos mandos y clones PS3/PS4 rechazan o bloquean al emparejar.
  - **Restaurados parámetros nativos de escaneo/conexión BLE de Bluepad32:** Se eliminaron `gap_set_scan_parameters` y `gap_set_connection_parameters` personalizados que interferían con la detección y conexión inicial de mandos BLE (Xbox Series, Joy-Con/Switch, BLE genéricos).
- **Reconexión USB acotada para `ABadAvatar` (`main.c`):**
  - El ciclo de reconexión suave (`tud_disconnect`/`tud_connect`) ahora solo se ejecuta cuando el host enumeró (`tud_mounted()`), aún no hay actividad XInput y hasta un máximo de **8 reintentos** en los primeros `~45 s`, evitando reinicios USB infinitos al usar cargador o PC sin juego abierto.
- **Mantenido de `v1.0.0`:** Pipeline USB a `1000 Hz` (`bInterval = 1 ms`), reenvío inmediato con `g_report_dirty[]`, pausa de *Inquiry/BLE scan* a los `10 s` tras conectar un mando (reactivable con `Back + Start` 800 ms), sin *Sniff Mode*, Master único y arranque seguro en `ABadAvatar`.
- **Binarios (`v1.0.1`):**
  - `Pico4XInputPlugin.xex`
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0.1`)

## [v1.0.0] - 2026-12-02

### Corregido y Optimizado (Latencia Ultra-Baja + Arranque Seguro `ABadAvatar`)
- **Arranque sin congelamientos en `ABadAvatar` con Pico W conectada (`UsbdSecPatchPlugin.cpp`, `xinput_device.c`, `main.c`):**
  - Eliminados por completo `UsbdPowerDownNotification()`, `MmFreePhysicalMemory()` y `UsbdDriverEntry()` del plugin Xbox 360 para no desmontar ni corromper el pendrive `Usb:` del exploit `ABadAvatar`.
  - La Pico W detecta si el host aún no acepta las interfaces XInput (`!tud_xinput_host_active()`) y realiza una reconexión USB suave no bloqueante (`tud_disconnect` / `tud_connect` 150 ms) tras `6000 ms` y cada `4500 ms` hasta que `WgcAddDevice` parcheado comienza el polling, sin tocar otros puertos USB.
- **Reducción agresiva de latencia Bluetooth en PS3, PS4, Nintendo y Xbox (`bluepad32_xinput_bridge.c`, `usb_descriptors.c`, `main.c`):**
  - **Cero contención de radio en CYW43439:** Se detiene automáticamente `gap_inquiry` y el escaneo BLE (`uni_bt_stop_scanning_safe()`) `10 s` después de vincular un mando (manteniendo **Page Scan** activo para reconexiones automáticas de mandos guardados). Para vincular mandos nuevos mientras se juega, basta mantener `Select/Back + Start` durante `800 ms` (`30 s` de ventana de emparejamiento).
  - **Escaneo BLE y conexión rápida:** Ciclo de escaneo BLE ajustado a 25 % (`96 / 24` frente al 100 % previo de Bluepad32) e intervalo BLE de `7.5–11.25 ms` (`gap_set_connection_parameters`).
  - **QoS y Watchdog Baseband BR/EDR (PS3 / PS4 / Nintendo):** `gap_qos_set(handle, HCI_SERVICE_TYPE_BEST_EFFORT, 0, 0, 4000, 4000)` para solicitar `T_poll` de `4 ms`, y `gap_enable_link_watchdog(20)` (`automatic_flush_timeout` de `20 ms`) para descartar tramas viejas atascadas y evitar acumulación de cola.
  - **Pipeline USB `1000 Hz` sin colas atrasadas (inspirado en las lecciones de colas de *PepoMote*):** Endpoints IN USB ajustados a `bInterval = 1 ms`, callback `tud_xinput_n_tx_complete_cb()` con bandera `g_report_dirty[]` para reenvío inmediato al completarse la transferencia y keepalive espaciado a `16 ms` para no saturar `EP IN` con reportes repetidos.
  - **Throttle para clones PS3/PS4:** Límite de vibración (`>= 60 ms`) para no saturar el canal doble `ctrl + intr` de clones PS3 ni los reportes `0x11` de clones PS4.
- **Binarios (`v1.0`):**
  - `Pico4XInputPlugin.xex`
  - `pico_bluepad32_4xinput.uf2` (en GitHub Releases `v1.0`)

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
