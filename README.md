# Pico4XInputPlugin Unificado para Xbox 360 (v1.3.4)
**Pico W 4-Player Hub (`1000 Hz`) + BT360 (`AnyLink 360 v2.0`) + `X360REMAP` en un único `.xex`**

Unifica tres subsistemas independientes y aislados dentro de un solo plugin **`Pico4XInputPlugin.xex`** (`load address = 0x91A00000`) para **Xbox 360** (`ABadAvatar 17559` / `XeUnshackle` / RGH / JTAG + servidores stealth como **`xbGuard`** + inicio automático en **Aurora**):

1. **Pico W 4-Player Bluetooth Hub (`VID 0x1209 / PID 0x3604`):** Activo **solo cuando se detecta una Raspberry Pi Pico W**, permitiendo hasta **4 mandos Bluetooth simultáneos a `1000 Hz` (`1 ms`)** (PS3/clones, PS4/clones, PS5, Switch, Wii, Xbox BLE y genéricos) con `0` interferencia de la app Manager.
2. **BT360 / AnyLink 360 (`0xE0/0x01/0x01`):** Activo **solo cuando se detecta un adaptador USB Bluetooth**, compatible con su app **`AnyLink 360 Manager v2.0`** para audio Bluetooth A2DP (bocinas como *UE Wonderboom 2* y audífonos) y mandos Bluetooth directos sin Pico W.
3. **X360REMAP (USB HID Cableado):** Activo bajo demanda para **teclados USB (WASD + flechas + NKRO)**, ratones y mandos USB cableados en Aurora y juegos.

> **Novedades clave en `v1.3.4`:**
> - **Pi Pico W — Emparejamiento de 2.º / 3.º / 4.º mando sin desconectar los activos (`.uf2`):** Cuando ya hay `1..3` mandos jugando (LED encendido fijo y cero latencia porque Inquiry/BLE Scan permanecen apagados), ahora puedes abrir una ventana temporal de emparejamiento de **`60 s`** pulsando el **botón físico `BOOTSEL`** de la Pico W o manteniendo **`LB + RB + Back + Start`** (`L1 + R1 + Select/Share + Start`) durante **`1.5 s`** en cualquier mando conectado (confirmación háptica + LED en **parpadeo rápido de `150 ms`**). Al vincularse el nuevo mando, la ventana se cierra sola y el LED vuelve a fijo conservando intactas todas las claves en Flash.
> - **BT360 / AnyLink 360 — Corrección de 4 causas raíz del escaneo Bluetooth en `0` dispositivos (`.xex`):**
>   - Restaurado el guard `!g_scanning` en `BleLink_StopScan()` y rearmado de `EP Interrupt IN` antes de `SetClassicInquiryActive(true)` para evitar `Command Disallowed` en dongles BR/EDR y clones CSR8510.
>   - Corregido el manejo de paquetes ZLP (`status == 0xC0050003` + `rawLen == 0`) en `OnInterruptCompleteCb()` para no corromper el reensamblador de eventos `Inquiry Result` / `EIR` (`257 B`).
>   - Alineado `HCI_Set_Event_Mask` (4 niveles con `kBredrEirEventMask`) con `HCI_Write_Inquiry_Mode` y añadido escaneo automático en **3 pases** (`modo negociado` `10.24 s` → `RSSI 0x01` `6.4 s` → `Standard 0x00` `5.12 s` + ventana BLE `2.0 s`).
>   - Corregidos los offsets SoA en `ParseInquiryEvent()` para `0x02` y `0x22` cuando hay múltiples respuestas (`num > 1`).
> - **Telemetría diagnóstica segura en `Hdd:`:** Si algún dongle específico siguiera devolviendo `0` dispositivos, `BT360` registra el diagnóstico (`VID/PID`, `HCI_INIT` y muestras crudas de `OnInterruptCompleteCb`) exclusivamente en `Hdd:\Pico4XInput_bt360_diag.log` (nunca en `Usb0..Usb3`).

---

## Estructura del Repositorio

| Carpeta | Contenido |
| :--- | :--- |
| `Pico4XInputPlugin/` | Código fuente unificado C++ PowerPC (`UsbdSecPatchPlugin` + `bt360/` + `x360remap/`, XDK `21256.3`). |
| `firmware-pico-w/` | Código fuente en C para Raspberry Pi Pico W (`Pico SDK` + `Bluepad32` + Hub HID 64B a `1000 Hz` en SRAM). |
| `releases/v1.3.4/` | Binarios listos para consola y Pico W (también adjuntos en **GitHub Releases `v1.3.4`**). |

---

## Instalación Rápida (`v1.3.4`)

1. **Plugin en Xbox 360 (`Pico4XInputPlugin.xex`):**
   - Descarga `Pico4XInputPlugin.xex` de **GitHub Releases (`v1.3.4`)** y reemplázalo en tu `Hdd:\` o `Usb:\` configurado en `launch.ini`.
2. **Firmware Raspberry Pi Pico W (`pico_bluepad32_4xinput.uf2`):**
   - **Obligatorio actualizar en `v1.3.4`** para activar el emparejamiento de 2.º/3.º/4.º mando por botón `BOOTSEL` o combo `LB + RB + Back + Start` (`1.5 s`). Conecta la Pico W al PC manteniendo `BOOTSEL` y copia `pico_bluepad32_4xinput.uf2` a la unidad `RPI-RP2`.
3. **App `AnyLink 360 Manager v2.0` (solo para adaptador USB Bluetooth / BT360):**
   - Es la misma app `AnyLink360_Manager_v2.0.zip`; extráela en `Hdd:\Apps\AnyLink360\` para escanear y vincular bocinas/audífonos Bluetooth A2DP o mandos con tu adaptador USB Bluetooth (la Pi Pico W funciona de forma 100% directa e independiente sin pasar por la app).

---

## Compilación desde el Código Fuente

### Plugin Unificado Xbox 360 (`.xex`)
```cmd
cd Pico4XInputPlugin
build_plugin.bat
```

### Firmware Raspberry Pi Pico W (`.uf2`)
```powershell
cd firmware-pico-w
.\build_firmware.ps1
```
