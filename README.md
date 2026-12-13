# Pico4XInputPlugin Unificado para Xbox 360 (v1.3.3)
**Pico W 4-Player Hub (`1000 Hz`) + BT360 (`AnyLink 360 v2.0`) + `X360REMAP` en un único `.xex`**

Unifica tres subsistemas independientes y aislados dentro de un solo plugin **`Pico4XInputPlugin.xex`** (`load address = 0x91A00000`) para **Xbox 360** (`ABadAvatar 17559` / `XeUnshackle` / RGH / JTAG + servidores stealth como **`xbGuard`** + inicio automático en **Aurora**):

1. **Pico W 4-Player Bluetooth Hub (`VID 0x1209 / PID 0x3604`):** Activo **solo cuando se detecta una Raspberry Pi Pico W**, permitiendo hasta **4 mandos Bluetooth simultáneos a `1000 Hz` (`1 ms`)** (PS3/clones, PS4/clones, PS5, Switch, Wii, Xbox BLE y genéricos) con `0` interferencia de la app Manager.
2. **BT360 / AnyLink 360 (`0xE0/0x01/0x01`):** Activo **solo cuando se detecta un adaptador USB Bluetooth**, compatible con su app **`AnyLink 360 Manager v2.0`** para audio Bluetooth A2DP (bocinas como *UE Wonderboom 2* y audífonos) y mandos Bluetooth directos sin Pico W.
3. **X360REMAP (USB HID Cableado):** Activo bajo demanda para **teclados USB (WASD + flechas + NKRO)**, ratones y mandos USB cableados en Aurora y juegos.

> **Novedades clave en `v1.3.3`:**
> - **Cero crasheos en arranque y en Aurora bajo `ABadAvatar` (liberación por USB):** Eliminado el sondeo invasivo `ProbeAndAttachColdBootDongle` (que secuestraba `EP0` de la Pico W y teclados USB corrompiendo la pila en el DPC OHCI), eliminados los parches `.text` sin flush de caché de instrucciones (`icbi`) sobre `xboxkrnl.exe`/`xam.xex`, suprimida toda escritura de logs/locks sobre `Usb0:` y escalonado el arranque (`2.2 s` Pico W → `3.7 s` X360REMAP → `5.5 s` BT360).
> - **Serialización USBD en DPC CPU 2:** Todas las transferencias asíncronas USB de BT360 se despachan mediante `KeInsertQueueDpc` al procesador DPC de USBD (`CPU 2`), eliminando colisiones en la lista global `qTD` con la Pico W o teclados USB.
> - **Detección Cold-Boot real del adaptador Bluetooth USB:** Implementada re-oferta quirúrgica única mediante `UsbdTitleDriverResetAllUnrecognizedPorts` (ordinal `890`) tras estabilizarse Aurora, detectando el dongle Bluetooth desde el encendido sin desconectar ni tocar unidades `Usb:`, Wi-Fi, Pico W ni teclados.
> - **Escaneo Bluetooth reparado (bocinas A2DP y mandos BT/BLE):** Añadida invalidación explícita de líneas de caché L2 Xenon de `128 bytes` (`__dcbf` + `__sync`) en buffers DMA, reparada la recepción de paquetes USB completos de `16 B` (`Inquiry Result` y `Extended Inquiry Result` de `257 B` usados por *UE Wonderboom 2*) y eliminada la contención RF del escaneo BLE durante `HCI_Inquiry`.

---

## Estructura del Repositorio

| Carpeta | Contenido |
| :--- | :--- |
| `Pico4XInputPlugin/` | Código fuente unificado C++ PowerPC (`UsbdSecPatchPlugin` + `bt360/` + `x360remap/`, XDK `21256.3`). |
| `firmware-pico-w/` | Código fuente en C para Raspberry Pi Pico W (`Pico SDK` + `Bluepad32` + Hub HID 64B a `1000 Hz` en SRAM). |
| `releases/v1.3.3/` | Binarios listos para consola y Pico W (también adjuntos en **GitHub Releases `v1.3.3`**). |

---

## Instalación Rápida (`v1.3.3`)

1. **Plugin en Xbox 360 (`Pico4XInputPlugin.xex`):**
   - Descarga `Pico4XInputPlugin.xex` de **GitHub Releases (`v1.3.3`)** y reemplázalo en tu `Hdd:\` o `Usb:\` configurado en `launch.ini`.
   - *(La Raspberry Pi Pico W usa el mismo `pico_bluepad32_4xinput.uf2` incluido en el release `v1.3.3`; si ya flasheaste `v1.3.2`, no necesitas reflashearla).*
2. **App `AnyLink 360 Manager v2.0` (solo para adaptador USB Bluetooth / BT360):**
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
