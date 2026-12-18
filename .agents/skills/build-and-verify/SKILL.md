---
name: build-and-verify
description: >-
  Use this skill when compiling Pico4XInputPlugin.xex (Xbox 360 XDK 21256.3) or
  pico_bluepad32_4xinput.uf2 (RP2040 Pico W), synchronizing local build workspaces
  with tracked Git folders, or running the verifier audit checklist.
---

# Build & Verify (`Pico4XInputPlugin.xex` + `pico_bluepad32_4xinput.uf2`)

Runbook para compilar y auditar ambos binarios dentro de `pico-w-xbox360-4xinput`.

## 1. Sincronizar código fuente antes de compilar
Si editaste archivos en la carpeta versionada `Pico4XInputPlugin/`, cópialos a `xbox360_4xinput_plugin\Pico4XInputPlugin\` (o viceversa si editaste en el workspace de compilación) para que ambos árboles sean idénticos. Haz lo mismo entre `firmware-pico-w\src\` y `pico_bluepad32_4xinput\src\`.

## 2. Compilar Plugin Xbox 360 (`.xex`)
```powershell
Set-Location "C:\Users\acles007\Documents\edgar\pico-w-xbox360-4xinput\xbox360_4xinput_plugin\Pico4XInputPlugin"
cmd /c build_plugin.bat
```
Criterio de éxito:
- Código de salida `0`, `0` errores de compilación/enlace y `0` warnings de `imagexex`.
- Verificar cabeceras con `imagexex /DUMP`:
```powershell
& "C:\Users\acles007\Documents\edgar\pico-w-xbox360-4xinput\xbox360_4xinput_plugin\XDK_extracted\XDK\bin\win32\imagexex.exe" /DUMP "C:\Users\acles007\Documents\edgar\pico-w-xbox360-4xinput\xbox360_4xinput_plugin\Pico4XInputPlugin\Pico4XInputPlugin.xex" | Select-Object -First 45
```
Confirmar:
- `load address = 91A00000`
- `image size < 00400000`
- `module flags` incluye `exports to title` y `DLL module`

## 3. Compilar Firmware Raspberry Pi Pico W (`.uf2`)
Solo necesario si cambió código en `src/` o `patches/`:
```powershell
Set-Location "C:\Users\acles007\Documents\edgar\pico-w-xbox360-4xinput\pico_bluepad32_4xinput"
.\build_firmware.ps1
```
Confirmar generación limpia de `build\pico_bluepad32_4xinput.uf2`.

## 4. Checklist de auditoría (`verifier`)
- [ ] Cero llamadas a `UsbdPowerDownNotification`, `MmFreePhysicalMemory`, `UsbdDriverEntry` o sondeo `EP0` sobre dispositivos activos.
- [ ] Cero escrituras de logs/`boot.lock` sobre `Usb0..Usb3`.
- [ ] Cero parches `.text` sin flush de caché (`icbi`).
- [ ] Buffers DMA de `bt360/usb_bt_driver.cpp` alineados a `128 B` con `UsbDmaSync` y despacho DPC `CPU 2`.
- [ ] Carpetas de referencia (`xbox360_4xinput_plugin\ref_plugins\`, `hiddriver360\`, `UsbdSecPatch\`) intactas.
- [ ] `git status -s` no muestra carpetas de SDK (`xbox360_4xinput_plugin/`, `pico_bluepad32_4xinput/`).
