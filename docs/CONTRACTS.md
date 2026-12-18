# Contratos Técnicos (`pico-w-xbox360-4xinput`)

Cualquier cambio en estos contratos debe sincronizarse en ambos extremos y validarse por el rol `verifier` antes de cerrar el hito.

---

## 1. Contrato USB Pico W ↔ Xbox 360 (`VID 0x1209 / PID 0x3604`)

- **Extremos sincronizados:**
  - Firmware RP2040: `firmware-pico-w/src/usb_descriptors.c`, `firmware-pico-w/src/xinput_device.{h,c}`, `firmware-pico-w/src/bluepad32_xinput_bridge.c`
  - Plugin Xbox 360: `Pico4XInputPlugin/UsbdSecPatchPlugin.cpp`
- **Interfaz USB:** Interfaz única clase HID (`0x03`), `EP IN 0x81` (`64 bytes`, `bInterval = 1 ms` / `1000 Hz`), `EP OUT 0x01` (`32 bytes`, `bInterval = 2 ms` / `500 Hz`).
- **Trama IN (`64 bytes`):**
  - Empaqueta los 4 slots (`slots[0..3]`) de manera atómica + dirección MAC Bluetooth local de `6 bytes` protegida por checksum XOR para la vinculación USB automática de PS3/clones (`Feature Report 0x03F5`).
  - Endianness: RP2040 es **Little-Endian**, PowerPC Xbox 360 es **Big-Endian**; toda lectura multi-byte en el plugin debe respetar conversión explícita.
- **Auto-replug cold-boot (`.uf2` `v1.3.2+`):**
  - `xinput_device.c` rastrea `_host_polled_ep_in` para re-enumerar limpiamente hasta que `Pico4XInputPlugin.xex` sondee `EP IN 0x81` tras el arranque de `ABadAvatar`.

---

## 2. Contrato Memoria / Imagen `.xex` (`Pico4XInputPlugin/xex.xml`)

- **Base address obligatoria:** `<baseaddr addr="0x91A00000"/>` (nunca `0x91DF0000`, que desborda `0x91E00000` y falla al cargar).
- **Flags:** DLL de sistema con exports a título (`A module flags: exports to title, DLL module`), `0` warnings de `imagexex` (no usar `/DEF:` con ordinales que disparen `IM1034`/`IM1040`).
- **Tamaño esperado:** `image size` holgadamente inferior a `0x00400000` (en `v1.3.3`: `0x147000`, rango `0x91A00000..0x91B47000`).

---

## 3. Contrato IPC `AnyLink 360 Manager v2.0` ↔ `Pico4XInputPlugin.xex`

- **Mecanismo:** Detours de `XexGetModuleHandle (@405)` y `XexGetProcedureAddress (@407)` resuelven solicitudes hacia `"AnyLink360.xex"` (ordinals `1..48`) contra las funciones exportadas internamente por `bt360/main.cpp`.
- **Invariante:** La app `AnyLink 360 Manager v2.0` (`AnyLink360_Manager_v2.0.zip`) **no se modifica** y jamás debe interferir con la Raspberry Pi Pico W.

---

## 4. Contrato DMA / DPC / Escaneo Bluetooth (`bt360/usb_bt_driver.cpp`)

- **Alineación DMA L2 Xenon:** todos los buffers de transferencia (`cmdBuf[384]`, `intrRxChunk[128]`, `bulkRxBuf[512]`, `bulkTxBuf[2][896]`) alineados a `__declspec(align(128))` y múltiplos exactos de `128 bytes`.
- **Barrera DMA obligatoria:** `UsbDmaSync(buf, size)` (`__dcbf` por cada línea de `128 B` + `__sync()`) antes de enviar `OUT`/Control y antes de leer `IN` en `OnInterruptCompleteCb` / `OnBulkInCompleteCb`.
- **Serialización DPC:** toda llamada `UsbdQueueAsyncTransfer` / `UsbdCancelAsyncTransfer` desde `HciWorkerThreadProc` (CPU 5) se encola en `g_drv.usbCalls[]` y se ejecuta en `UsbCallDpcRoutine` sobre `CPU 2` (`TargetNumber = g_drv.usbdDpcTarget`).
- **Framing Interrupt IN:** distinguir ZLP puro (`status == 0xC0050003` + `intrTrb.length == 0` → `rxLen = 0`) frente a paquete lleno (`status == 0` + `intrTrb.length == 0` → asumir `maxPkt` `16 B` solo si `evtAccumLen > 0` o `intrRxChunk[0] != 0`) y procesar en bucle `while (evtAccumLen >= 2)` para no perder eventos `Inquiry Result` (`17 B`) ni `Extended Inquiry Result` (`257 B`), usando offsets SoA exactos para `0x02`/`0x22` cuando `num >= 1`.
- **Escaneo sin contención RF:** rearmar `EP Interrupt IN` antes de `SetClassicInquiryActive(true)` (con guard `!g_scanning` en `BleLink_StopScan()`), `HCI_OP_WRITE_SCAN_ENABLE = 0x00` durante `HCI_Inquiry` BR/EDR en 3 pases automáticos (modo negociado acorde a `eirMaskSupported` `10.24 s` → RSSI `0x01` `6.4 s` → Standard `0x00` `5.12 s`), seguido de ventana BLE dedicada (`2.0 s`) y restauración de `Page Scan = 0x02`. Telemetría diagnóstica únicamente en `Hdd:\Pico4XInput_bt360_diag.log` (jamás `Usb0..Usb3`).
