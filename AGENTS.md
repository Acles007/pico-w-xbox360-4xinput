---
summary: Reglas obligatorias, arquitectura y protocolo multi-sesión para agentes en Antigravity sobre pico-w-xbox360-4xinput.
---

# Reglas del Proyecto: `pico-w-xbox360-4xinput` (Plugin Unificado + Firmware Pico W)

## Protocolo obligatorio entre sesiones (Antigravity)
1. **Al iniciar cualquier sesión nueva:** lee SIEMPRE `PROGRESS.md` antes de proponer cambios o editar código para conocer la versión activa, qué está validado en consola física, qué falló en hardware real y cuál es el siguiente hito.
2. **Al cerrar cada hito o cambio verificado:** actualiza `PROGRESS.md` (estado, contratos modificados, residuales/pendientes y verificación ejecutada) y, cuando el usuario reporte pruebas en Xbox 360 real, registra el resultado en `docs/HARDWARE_TEST_LOG.md`.
3. **Trabajo con subagentes (estilo `mesh-hybrid`):** para tareas grandes o multi-subsistema, usa los perfiles definidos en `.agents/roles/` (`orchestrator`, `pico-firmware`, `x360-core-plugin`, `bt360-subsystem`, `x360remap-subsystem`, `verifier`). Antes de declarar un hito terminado, ejecuta siempre una auditoría con el rol `verifier` (solo lectura de código + compilación + verificación de cabeceras `.xex`).
4. **Habilidades disponibles:** consulta `.agents/skills/` (`session-handoff`, `build-and-verify`, `release-pipeline`) cuando el flujo aplique.

## Arquitectura obligatoria e invariantes de hardware
1. **Un solo plugin `.xex` (`Pico4XInputPlugin.xex`):** jamás dividir ni encadenar múltiples `.xex` competidores. Los tres subsistemas conviven aislados dentro del mismo binario con `<baseaddr addr="0x91A00000"/>` (por debajo de `0x91E00000`):
   - **Pico W 4-Player Hub (`VID 0x1209 / PID 0x3604`):** activo **únicamente** cuando se detecta una Raspberry Pi Pico W. Es 100% independiente de `AnyLink 360 Manager` (cero latencia o interferencia externa).
   - **BT360 / AnyLink 360 (`0xE0/0x01/0x01` + CSR/Broadcom HCI):** activo **únicamente** cuando se detecta un adaptador USB Bluetooth; en reposo (`g_drv.device == NULL`) duerme `150 ms` con `0` tráfico USB. `HidUsb` interno permanece SIEMPRE deshabilitado (`HidUsb_SetEnabled(false)`).
   - **X360REMAP:** gestiona teclados, ratones y dispositivos USB HID cableados en Aurora y juegos.
2. **Carpetas de referencia de SOLO LECTURA:** `xbox360_4xinput_plugin/ref_plugins/`, `xbox360_4xinput_plugin/hiddriver360/` y `xbox360_4xinput_plugin/UsbdSecPatch/` son de **SOLO LECTURA**. Úsalas para verificar firmas y patrones reales, nunca las modifiques.
3. **Fuente de verdad y sincronización:**
   - El código versionado en Git vive en `Pico4XInputPlugin/`, `firmware-pico-w/` y `xbox360-plugin/UsbdSecPatchPlugin.cpp`.
   - Los entornos locales con SDKs/toolchains completos (ignorados en Git) viven en `xbox360_4xinput_plugin/` (XDK `21256.3`) y `pico_bluepad32_4xinput/` (Pico SDK + Bluepad32 + ARM GCC). Mantén sincronizados los archivos fuente antes de compilar o hacer commit.
4. **Reglas críticas de estabilidad en Xbox 360 Retail `17559` + `ABadAvatar` + `xbGuard` + Aurora:**
   - **Prohibido** llamar a `UsbdPowerDownNotification`, `MmFreePhysicalMemory`, `UsbdDriverEntry`, `UsbdRemoveDeviceComplete` (sobre dispositivos ajenos) o sondear `EP0` de dispositivos activos (`bDeviceClass == 0x00`).
   - **Prohibido** escribir logs, `boot.lock` o archivos temporales sobre `Usb0..Usb3` (unidad de arranque `ABadAvatar`): usar buffers circulares en RAM y priorizar siempre `Hdd:` interno.
   - **Prohibido** parchear código `.text` de `xboxkrnl.exe` o `xam.xex` sin flush de caché de instrucciones (`dcbst` + `sync` + `icbi` + `isync`).
   - **Caché L2 Xenon (`128 bytes`):** todo buffer DMA USB de `BT360` debe estar alineado a `128 B` y sincronizado con `UsbDmaSync` (`__dcbf` + `__sync()`).
   - **Serialización USBD:** toda llamada `UsbdQueueAsyncTransfer` / `UsbdCancelAsyncTransfer` desde hilos pasivos de `BT360` debe despacharse vía `KeInsertQueueDpc` al procesador DPC de USBD (`CPU 2`, `TargetNumber = 3`).
   - **Arranque escalonado obligatorio:** Pico W (`2.2 s`) → X360REMAP (`3.7 s`) → BT360 (`5.5 s`) para no saturar el bus USB durante `ABadAvatar` e inicio automático de Aurora.
   - **Contrato USB Pico W (`64 B` a `1000 Hz`):** `firmware-pico-w/src/xinput_device.{h,c}` y `Pico4XInputPlugin/UsbdSecPatchPlugin.cpp` deben mantenerse sincronizados byte a byte (ver `docs/CONTRACTS.md`).
5. **Distinción obligatoria en reportes:** separa siempre lo verificado localmente (compilación PowerPC/ARM, `imagexex /DUMP`, revisión estática) de lo validado en consola física Xbox 360. Nunca afirmes que un fix funciona en hardware sin prueba real del usuario.

## Compilación esperada
- **Plugin Xbox 360 (`.xex`, XDK `21256.3`):**
  ```cmd
  cd xbox360_4xinput_plugin\Pico4XInputPlugin
  build_plugin.bat
  ```
  Verificar siempre `0` errores, `0` advertencias de `imagexex` y `load address = 0x91A00000` mediante `imagexex.exe /DUMP Pico4XInputPlugin.xex`.
- **Firmware Raspberry Pi Pico W (`.uf2`, RP2040 + Bluepad32):**
  ```powershell
  cd pico_bluepad32_4xinput
  .\build_firmware.ps1
  ```
- **Reglas de Git y publicación de versiones (autorizado por el usuario):**
  - Al cerrar cada hito o mejora aprobada por `verifier`, ejecuta SIEMPRE la skill `.agents/skills/release-pipeline/SKILL.md`: incrementa la versión (`VERSION` y `UNIFIED_PLUGIN_VERSION`), actualiza la descripción y novedades en `README.md`, `CHANGELOG.md` y `PROGRESS.md`, copia los binarios a `releases/vX.Y.Z/`, haz `git commit`, crea el tag `vX.Y.Z`, sube con `git push origin main --tags` y publica el **GitHub Release `vX.Y.Z`** con descripción completa de cambios y los 3 archivos adjuntos (`Pico4XInputPlugin.xex`, `pico_bluepad32_4xinput.uf2`, `AnyLink360_Manager_v2.0.zip`).
  - Prohibido ejecutar comandos destructivos (`git reset --hard`, `git push --force`, borrar archivos del usuario) o incluir SDKs ignorados (`xbox360_4xinput_plugin/`, `pico_bluepad32_4xinput/`) en commits.
