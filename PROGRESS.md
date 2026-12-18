# Estado del Proyecto (`pico-w-xbox360-4xinput`)

> **Última actualización:** 2026-12-18
> **Versión publicada actual:** `v1.3.4` ([GitHub Release v1.3.4](https://github.com/Acles007/pico-w-xbox360-4xinput/releases/tag/v1.3.4))
> **Estado de validación física `v1.3.4`:** **PENDIENTE DE PRUEBAS EN CONSOLA REAL** (compilado y auditado por `verifier` con veredicto `APTO CON OBSERVACIONES`, `0` críticos, `0` medios; reemplaza a `v1.3.3` tras los 2 fallos reportados el 2026-12-18).

---

## Historial de Hitos

- [x] **Hito 0 (`v0.9` → `v1.0.4`):** Base inicial Pi Pico W + Bluepad32 + plugin Xbox 360, notificaciones XAM, persistencia Flash de vinculaciones y reducción de latencia PS3/PS4/Nintendo.
- [x] **Hito 1 (`v1.1.0`):** Rediseño arquitectónico mayor a **Hub HID Atómico de 64 bytes (`VID 0x1209 / PID 0x3604`)** eliminando dependencia de `Wgc`. Asignación dinámica de los 4 jugadores (`P1..P4`) y convivencia con mandos Xbox 360 cableados/RF. Validado en consola real como versión estable de referencia para 4 jugadores.
- [x] **Hito 2 (`v1.2.0` → `v1.2.2`):** Blindaje contra servidores stealth (`xbGuard`) vía auditoría `XamUserLookupDevice (@521)` cada `80 ms`, USB a `1000 Hz` (`1 ms`) en SRAM con `__wfe()`, vinculación USB automática de PS3/clones (`Feature Report 0x03F5`) y corrección de purgado de Link Keys (solo ante `PIN_OR_KEY_MISSING`, sin borrar claves durante Inquiry).
- [x] **Hito 3 (`v1.3.0` → `v1.3.1`):** Unificación de **Pico4XInputPlugin + BT360 (`AnyLink 360 v2.0`) + X360REMAP** en un único `.xex` (`load address = 0x91A00000`), IPC `AnyLink360` (ordinals `1..48` vía detours `XexGetModuleHandle`/`XexGetProcedureAddress`), soporte teclado NKRO/WASD+flechas en Aurora (validado en consola) y auto-replug en `.uf2` hasta que `EP IN` sea sondeado.
- [x] **Hito 4 (`v1.3.2`):** Eliminado CRT en DPC USB y hooks `VdSwap`/kernel `XamInputGetState`; confirmada en Prueba 2 física la detección en frío de la Pico W + mando PS3 moviéndose en Aurora sin desenchufar. Sin embargo, las 4 pruebas físicas revelaron crasheos a los 5–10 s, dongle BT invisible en cold-boot y escaneo BT con 0 dispositivos.
- [x] **Hito 5 (`v1.3.3` — compilado y publicado, pendiente de prueba física):**
  - Eliminado `ProbeAndAttachColdBootDongle()` / `ColdBootReadConfigDescriptor()` (causa raíz de corrupción de pila en DPC OHCI al abrir `EP0` sobre Pico W y teclados USB).
  - Eliminados parches `.text` crudos sin `icbi` y todas las escrituras de logs/`boot.lock` sobre `Usb0:` (`ABadAvatar`).
  - Implementado arranque escalonado (`2.2 s` Pico W → `3.7 s` X360REMAP → `5.5 s` BT360), serialización USBD de `BT360` en DPC `CPU 2` (`KeInsertQueueDpc`), detección cold-boot quirúrgica por ordinal `890` (`UsbdTitleDriverResetAllUnrecognizedPorts` @ `0x800D9BB8`), coherencia DMA L2 Xenon (`128 B` + `__dcbf` + `__sync()`), recepción de paquetes completos de `16 B` y separación estricta BR/EDR `10.24 s` + ventana BLE `2.0 s`.
  - Verificación local: `build_plugin.bat` exit `0` (`0` errores, `0` warnings de `imagexex`), `imagexex /DUMP`: `load address = 0x91A00000`, `image size = 0x147000`, `Pico4XInputPlugin.xex` `348,160 B`.
- [x] **Hito 6 (Infraestructura multi-sesión Antigravity, 18/12/2026):** Replicada la estructura de trabajo de `mesh-hybrid` adaptada nativamente a Antigravity (`AGENTS.md`, `PROGRESS.md`, `docs/`, `.agents/roles/`, `.agents/skills/`, `.gitignore` blindado para SDKs locales y rutas portables en `build_plugin.bat`).
- [x] **Hito 7 (`v1.3.4` — publicado, pendiente de prueba física):**
  - **Pico W (`firmware-pico-w/src/bluepad32_xinput_bridge.c`):** Habilitada activación dual de ventana temporal de emparejamiento (`60 s`) cuando hay `1..3` mandos conectados sin desconectarlos: botón físico `BOOTSEL` (lectura segura en SRAM `__no_inline_not_in_flash_func`, ~10 µs, sondeo cada `80 ms` solo con `1..3` mandos) y combo `LB + RB + Back + Start` (`1.5 s`, con pulso háptico de confirmación). LED con parpadeo lento (`400 ms`) con `0` mandos, fijo en juego normal (`1..4` mandos, Inquiry apagado → cero latencia) y parpadeo rápido (`150 ms`) durante la ventana de emparejamiento, cerrándose automáticamente al conectar el nuevo mando.
  - **BT360 (`Pico4XInputPlugin/bt360/{usb_bt_driver.cpp,ble_link.cpp}`):** Corregidas 4 causas raíz de escaneo en `0` dispositivos: (1) guard `!g_scanning` restaurado en `BleLink_StopScan()` + rearmado de `EP Interrupt IN` antes de `SetClassicInquiryActive(true)`; (2) distinción de ZLP (`status == 0xC0050003` + `rawLen == 0` no infla a `16 B`) en `OnInterruptCompleteCb()`; (3) alineación entre `HCI_Set_Event_Mask` (4 niveles con `kBredrEirEventMask` y flag `eirMaskSupported`) y `HCI_Write_Inquiry_Mode` con escalado automático en 3 pases (`negociado` → `0x01 RSSI` → `0x00 Standard` + `2 s` BLE); (4) corrección de offsets SoA en `ParseInquiryEvent()` para `0x02` y `0x22` con `num > 1`. Añadida telemetría diagnóstica segura únicamente en `Hdd:\Pico4XInput_bt360_diag.log` (nunca `Usb0..Usb3`).
  - **Verificación local (`verifier` — `APTO CON OBSERVACIONES`, 0 críticos, 0 medios):**
    - `Pico4XInputPlugin.xex` (`v1.3.4`): `build_plugin.bat` exit `0`, `0` errores, `0` warnings de `imagexex`, `load address = 0x91A00000`, `image size = 0x148000`, `348,160 B`.
    - `pico_bluepad32_4xinput.uf2` (`v1.3.4`): `.\build_firmware.ps1` exit `0`, `1,203,200 B`.
    - Sincronización SHA-256 confirmada entre workspaces locales y carpetas tracked en Git.

---

## Próximo Paso Inmediato (Siguiente Sesión)
1. **Validar `v1.3.4` en consola física** (Xbox 360 Retail `17559` + `ABadAvatar` USB + `xbGuard` + Aurora):
   - **Flashear `.uf2` (`v1.3.4`):** `pico_bluepad32_4xinput.uf2` en la Raspberry Pi Pico W.
   - **Copiar `.xex` (`v1.3.4`):** `Pico4XInputPlugin.xex` en la Xbox 360.
   - **Prueba 1 (Pico W multi-mando):** Con 1 mando ya conectado y funcionando (LED fijo), activar modo emparejamiento con `BOOTSEL` (o manteniendo `LB + RB + Back + Start` `1.5 s`), confirmar parpadeo rápido (`150 ms`) y vincular un 2.º/3.º/4.º mando nuevo sin desconectar los activos; confirmar retorno a LED fijo, cero latencia y persistencia tras reinicio.
   - **Prueba 2 (BT360 escaneo + UE Wonderboom 2):** Abrir `AnyLink 360 Manager v2.0`, lanzar escaneo Bluetooth con un mando BT y la bocina **UE Wonderboom 2** en modo emparejamiento. Confirmar si aparecen dispositivos y conectan.
   - **Prueba 3 (Si BT360 aún mostrara `0` dispositivos):** Extraer `Hdd:\Pico4XInput_bt360_diag.log` y compartirlo para inspección exacta de `VID/PID`, `HCI_INIT`, `rawLen` y eventos IRQ crudos del dongle.
2. Registrar resultados en `docs/HARDWARE_TEST_LOG.md`.

---

## Contratos Clave Acordados (Resumen — detalle en `docs/CONTRACTS.md`)

1. **Hub HID Pico W (`VID 0x1209 / PID 0x3604`):**
   - `EP IN 0x81`: trama atómica de `64 bytes` (`1000 Hz` / `bInterval = 1 ms`) con los 4 slots `slots[0..3]` y MAC local verificada por XOR.
   - `EP OUT 0x01`: comandos de `8..32 bytes` (`500 Hz` / `bInterval = 2 ms`) para rumble y LED/RGB por slot real asignado por `XAM`.
   - Vinculación USB PS3/clones (`0x054C:0x0268` / `0x042F`): `GET_REPORT 0x03F2` + `SET_REPORT Feature 0x03F5` con MAC de la Pico W.
2. **IPC `AnyLink 360 Manager v2.0` ↔ `Pico4XInputPlugin.xex`:**
   - Servido en memoria vía detours de `XexGetModuleHandle (@405)` y `XexGetProcedureAddress (@407)` para ordinals `1..48` de `AnyLink360.xex` (sin `/DEF:` para mantener `0` warnings `IM1034`/`IM1040` en `imagexex`).
3. **USBD Retail `17559` en `BT360`:**
   - Buffers DMA alineados a `128 B` (`cmdBuf[384]`, `intrRxChunk[128]`, `bulkRxBuf[512]`, `bulkTxBuf[2][896]`) + `UsbDmaSync` (`__dcbf` + `__sync()`).
   - Despacho DPC `CPU 2` (`TargetNumber` leído de `0x801721D3`, default `3`).
   - Cold-boot selectivo: ordinal `890` (`0x800D9BB8`, prólogo `0x7D8802A6`, `0x4803300D`) solo si `0x801A7FA0` contiene un nodo no reclamado y Aurora ya está estable.

---

## Residuales y Limitaciones Conocidas (No bloqueantes por ahora)
- **Validación física pendiente del Hito 7:** los fixes de multi-emparejamiento Pico W y escaneo USB-HCI BT360 están verificados por compilación local y auditoría `verifier`, falta confirmación en consola física Xbox 360.
- **Audio A2DP + transición Manager → Aurora:** pendiente de re-validar estabilidad de stream A2DP con bocina **UE Wonderboom 2** una vez confirmado el escaneo.
- **Observaciones menores de `verifier` (nivel Bajo):**
  1. `firmware-pico-w/src/bluepad32_xinput_bridge.c:277`: helper `is_acl_addr_active` sin uso (código muerto inofensivo).
  2. `Pico4XInputPlugin/bt360/usb_bt_driver.cpp:695-698`: `WriteBt360DiagLog` escribe en `Hdd:\Pico4XInput_bt360_diag.log` en modo append sin rotación; truncar/limitar tras cerrar la fase de diagnóstico físico.
- **Logs en `Usb0:`:** deshabilitados deliberadamente por seguridad bajo `ABadAvatar`; la telemetría diagnóstica de `BT360` solo escribe en `Hdd:` interno.
- **Sincronización manual de árbol local vs tracked:** hasta unificar definitivamente `xbox360_4xinput_plugin/Pico4XInputPlugin` con `Pico4XInputPlugin/` (y `pico_bluepad32_4xinput/src` con `firmware-pico-w/src`), usar siempre el runbook de `.agents/skills/build-and-verify/SKILL.md`.
