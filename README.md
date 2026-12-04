# Pico W 4-Player Bluetooth Hub para Xbox 360 (v1.1.0)

Convierte una **Raspberry Pi Pico W (RP2040)** en un receptor USB de baja latencia capaz de conectar hasta **4 mandos Bluetooth simultáneos** (Xbox, PlayStation, Nintendo y genéricos) directamente en **Xbox 360** (`ABadAvatar 17559` / RGH / JTAG / Devkit `17489`), conviviendo dinámicamente con mandos originales de Xbox 360 (cableados o inalámbricos RF).

> **Estado actual:** Versión **v1.1.0** — Rediseño arquitectónico mayor que reemplaza las 4 interfaces `Wgc` por un **Hub HID atómico de 64 bytes (`VID 0x1209 / PID 0x3604`) + driver directo `HidAddDevice` / `XamUserBindDeviceCallback` / `XInputdReadState`**. Elimina por completo el bloqueo donde `Wgc` ocupaba los 4 puertos y solo funcionaba el Slot 2: ahora **los 4 slots (`P1..P4`) viajan en la misma trama de 64 bytes**, solo ocupan slots en la Xbox 360 cuando un mando Bluetooth está realmente encendido, soportan vibración + LEDs por jugador real y mantienen **cero latencia** en Nintendo, PS3 y PS4.
>
> **Importante:** Al cambiar el protocolo USB a Hub HID de 64 bytes, es obligatorio actualizar **tanto** el firmware `.uf2` en la Pico W **como** `Pico4XInputPlugin.xex` en la Xbox 360 a **`v1.1.0`**.

---

## Arquitectura del Proyecto (v1.1.0)

```text
[Mandos Bluetooth (1..4)]             [Raspberry Pi Pico W]                  [Xbox 360 (17559 / 17489)]
 Xbox / PS3 / PS4 / PS5   ──BT──▶  Bluepad32 + BTstack (0 ms lag)  ──USB──▶  HidAddDeviceHook (USBD directo)
 Switch / Wii / Genéricos          Trama HID atómica 64B (EP 0x81)           + XamUserBindDeviceCallback
 LED/RGB + Vibración      ◀──BT──  Comandos 8B (EP OUT 0x01)       ◀──USB──  + XInputdReadState (@486)
```

### Estructura del Repositorio

| Carpeta | Contenido |
| :--- | :--- |
| `firmware-pico-w/` | Código fuente en C para RP2040 (`Pico SDK` + `Bluepad32` + driver TinyUSB Hub HID 64B) y parches BTstack (`patches/`). |
| `xbox360-plugin/` | Código fuente en C++ PowerPC del plugin `.xex` para Xbox 360 (`XDK 21256.3` + `Detours` + `xkelib`). |
| `releases/v1.1.0/` | Plugin `.xex` compilado (`Pico4XInputPlugin.xex`); ambos binarios (`.uf2` y `.xex`) están en **GitHub Releases `v1.1.0`**. |

---

## Características (v1.1.0)

### 1. Firmware Raspberry Pi Pico W (`firmware-pico-w/`)
- **Protocolo USB Hub HID Atómico de 64 Bytes (`VID 0x1209 / PID 0x3604`):**
  - Interfaz única USB HID (`bInterfaceClass = 0x03`, `EP IN 0x81` de `64 bytes` a `4 ms` / `250 Hz` + envío inmediato por evento, y `EP OUT 0x01` de `32 bytes`).
  - Empaqueta el estado completo de los **4 slots (`slots[0..3]`) en una sola transferencia USB**, garantizando comportamiento 100 % idéntico en los Slots 1, 2, 3 y 4 y evitando por completo el driver `Wgc` de Xbox 360.
- **Soporte Universal Bluetooth con Bluepad32:**
  - **Xbox:** Xbox One S/X, Xbox Series X|S, Elite Series 2 (Bluetooth Classic y BLE).
  - **PlayStation:** DualShock 3, DualShock 4, DualSense (PS5), PS Move.
  - **Nintendo:** Switch Pro Controller, Switch 2, Joy-Con, Wii Remote / Classic / Wii U Pro.
  - **Genéricos:** 8BitDo, Android HID y gamepads Bluetooth genéricos.
- **Cero Latencia Multi-Protocolo & Persistencia en Flash:**
  - Políticas GAP nativas sin bloqueos de *Role Switch* (`0 ms` de lag en Nintendo/genéricos), salida selectiva de *Sniff Mode* exclusiva para PlayStation (PS3/PS4) y apagado automático de *Inquiry/BLE Scan* a los `10 s` de conectar un mando.
  - Guardado persistente de claves Bluetooth en Flash (`btstack_tlv_flash_bank`) y reconexión USB suave compatible con `ABadAvatar` pre-conectado.

### 2. Plugin para Xbox 360 (`xbox360-plugin/`)
- **Driver USB HID Directo (`HidAddDeviceHook` / `HidRemoveDeviceHook`):**
  - Captura exclusivamente `VID 0x1209 / PID 0x3604` sin tocar teclados USB ni unidades `Usb:` de `ABadAvatar`, y mantiene `UsbdSecPatch` activo para mandos cableados de terceros.
- **Asignación Dinámica de Slots en XAM (`0..4` bajo demanda):**
  - Solo vincula en `XAM` (`XamUserBindDeviceCallback` `0x816D9060` en Retail `17559` / `0x817A34B8` en Devkit `17489`, contextos `0x10000005..0x10000008`) los mandos Bluetooth que realmente están encendidos, liberando el slot y el cuadrante del Ring of Light en cuanto se apagan.
  - Convive dinámicamente con mandos Xbox 360 originales cableados o inalámbricos RF (ej. 1 mando 360 en `P1` + hasta 3 mandos Bluetooth en `P2..P4`, o 4 mandos Bluetooth en `P1..P4`).
  - Hooks completos en `xboxkrnl.exe!XInputdReadState (@486)`, `XamInputGetCapabilitiesEx (@685)`, `XamInputGetState (@401)`, `XamInputSetState (@402)` (con reenvío de vibración y LED de jugador real hacia la Pico W) y botón Home/Guía (`XamInputSendXenonButtonPress`).

---

## Instalación Rápida (Binarios `v1.1.0`)

1. **Flashear la Raspberry Pi Pico W:**
   - Conecta la Pico W al PC manteniendo presionado **BOOTSEL**.
   - Descarga `pico_bluepad32_4xinput.uf2` desde **GitHub Releases (`v1.1.0`)** y cópialo a la unidad `RPI-RP2`.
2. **Actualizar el Plugin en Xbox 360 (`ABadAvatar` / RGH / DashLaunch):**
   - Copia `Pico4XInputPlugin.xex` (`v1.1.0`) a tu USB o disco duro (`Usb:\` o `Hdd:\`) reemplazando cualquier versión anterior.
   - Verifica en tu `launch.ini`:
     ```ini
     [Plugins]
     plugin1 = Usb:\Pico4XInputPlugin.xex
     ```
   - Al iniciar verás en pantalla **`Pico4XInputPlugin v1.1.0 activo`** y **`Pico W: Hub 4 jugadores listo`**.
3. **Emparejar Mandos Bluetooth:**
   - Pon tus mandos Bluetooth en modo emparejamiento; cada mando encendido tomará automáticamente el siguiente jugador libre en Xbox 360 (`P1` a `P4`).
   - Si ya llevas más de `10 s` jugando y deseas vincular un mando **nuevo**, mantén presionado **`Back/Select + Start`** durante `~1 s` para abrir `30 s` de búsqueda (los mandos ya guardados se reconectan en cualquier momento presionando su botón `Home`/`PS`).

---

## Compilación desde el Código Fuente

### Firmware Pico W
```powershell
cd firmware-pico-w
.\build_firmware.ps1
```

### Plugin Xbox 360 (`.xex`)
```cmd
cd xbox360-plugin
build_plugin.bat
```

---

## Créditos y Proyectos Base
- **[Bluepad32](https://github.com/ricardoquesada/bluepad32)** por Ricardo Quesada.
- **[hiddriver360](https://github.com/EinTim23/hiddriver360)** por EinTim23.
- **[UsbdSecPatch](https://github.com/InvoxiPlayGames/UsbdSecPatch)** por InvoxiPlayGames.
- **[TinyUSB](https://github.com/hathach/tinyusb)** y **Raspberry Pi Pico SDK**.
