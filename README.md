# Pico W 4-Player Bluetooth-to-XInput Hub para Xbox 360 & PC (v1.0.2)

Convierte una **Raspberry Pi Pico W (RP2040)** en un receptor USB compuesto que emula **4 mandos de Xbox 360 (XInput) independientes** de forma simultánea y traduce hasta **4 mandos Bluetooth** (Xbox, PlayStation, Nintendo y genéricos) hacia **Xbox 360** (RGH / JTAG / **ABadAvatar 17559** / Devkit 17489) y **Windows PC**.

> **Estado actual:** Versión **v1.0.2** (corrige conflictos de mapeo USB/XAM en Xbox 360 que dejaban únicamente el botón Home operativo, añade limpieza de caché L1 en trampolines PowerPC y restaura `bInterval = 4 ms` estándar Xbox 360 junto con todas las mejoras de baja latencia y arranque seguro `ABadAvatar`).

---

## Arquitectura del Proyecto

```text
[Mandos Bluetooth (x4)]                  [Raspberry Pi Pico W]                  [Xbox 360 / PC]
 Xbox / PS3 / PS4 / PS5   ──Bluetooth──▶  Bluepad32 + BTstack  ──USB Compuesto──▶  4 Interfaces XInput
 Switch / Wii / Genéricos                 + TinyUSB (4x XInput)                   (P1..P4: 0x81..0x84)
                                                                                   ▲
                                                                                   │
                                                                         Pico4XInputPlugin.xex
                                                                    (UsbdSecPatch + Detours XAM)
```

### Estructura del Repositorio

| Carpeta | Contenido |
| :--- | :--- |
| `firmware-pico-w/` | Código fuente en C para RP2040 (`Pico SDK` + `Bluepad32` + `TinyUSB` 4-XInput compuesto) y parches BTstack (`patches/`). |
| `xbox360-plugin/` | Código fuente en C++ PowerPC del plugin `.xex` para Xbox 360 (`XDK 21256.3` + `Detours` + `xkelib`). |
| `releases/v1.0.2/` | Plugin `.xex` compilado (`Pico4XInputPlugin.xex`); ambos binarios (`.uf2` y `.xex`) están en **GitHub Releases `v1.0.2`**. |

---

## Características (v1.0.2)

### 1. Firmware Raspberry Pi Pico W (`firmware-pico-w/`)
- **Dispositivo USB Compuesto 4× XInput (TinyUSB, `bInterval = 4 ms` / envío inmediato ante cambios):**
  - VID/PID estándar (`0x045E` / `0x028E`, `bcdDevice = 0x0490`) con **4 interfaces independientes**:
    - `bInterfaceClass = 0xFF`, `bInterfaceSubClass = 0x5D`, `bInterfaceProtocol = 0x01`
    - Descriptor específico XInput de **17 bytes (`0x21`)** por interfaz.
  - Endpoints exclusivos por jugador:
    - **Interfaz 0 (Jugador 1):** `EP IN 0x81`, `EP OUT 0x01`
    - **Interfaz 1 (Jugador 2):** `EP IN 0x82`, `EP OUT 0x02`
    - **Interfaz 2 (Jugador 3):** `EP IN 0x83`, `EP OUT 0x03`
    - **Interfaz 3 (Jugador 4):** `EP IN 0x84`, `EP OUT 0x04`
- **Soporte Universal Bluetooth con Bluepad32:**
  - **Xbox:** Xbox One S/X, Xbox Series X|S, Elite Series 2 (Bluetooth Classic y BLE).
  - **PlayStation:** DualShock 3, DualShock 4, DualSense (PS5), PS Move.
  - **Nintendo:** Switch Pro Controller, Switch 2, Joy-Con, Wii Remote / Classic / Wii U Pro.
  - **Genéricos:** 8BitDo, Android HID, Stadia y gamepads Bluetooth genéricos.
- **Baja Latencia Multi-Protocolo & Persistencia:**
  - Política de enlace BR/EDR Master único sin *Sniff Mode* y pausa automática de *Inquiry/BLE Scan* durante juego a los `10 s` de conectar un mando (manteniendo *Page Scan* activo para reconexiones y parámetros nativos de emparejamiento Bluetooth Classic/BLE de Bluepad32).
  - Reconexión USB acotada en la propia Pico W (`máx. 12 intentos` en los primeros `~63 s` si el host enumeró sin polling XInput) compatible con `ABadAvatar` pre-conectado sin desmontar `Usb:`.
  - Reenvío de vibración (*rumble*) con control de tasa y LEDs de jugador / barra RGB (Verde P1, Rojo P2, Azul P3, Ámbar P4).
  - Almacenamiento en memoria Flash (`btstack_tlv_flash_bank`) para reconexión automática.
  - LED integrado de la Pico W: parpadea en modo búsqueda y queda fijo encendido cuando hay mandos conectados.

### 2. Plugin para Xbox 360 (`xbox360-plugin/`)
- **Bypass de Seguridad USB (`UsbdSecPatch`):** Parche en memoria para `UsbdIsDeviceAuthenticated` y `WgcAddDevice` en Kernel `17559` (Retail / `ABadAvatar` / `RGH`) y `17489` (Devkit).
- **Hooks USB y XAM (`Detours` PowerPC):**
  - Intercepta `UsbdOpenEndpoint`, `UsbdQueueAsyncTransfer` y `UsbdRemoveDeviceComplete` filtrando exclusivamente `bcdDevice = 0x0490` para convivir con mandos de Xbox 360 cableados sin interferir con `Usb:`.
  - Aplica Detours con sincronización explícita de caché I/D (`KeSweepIcacheRange`) en `XamInputGetState`, `XamInputGetCapabilitiesEx` y `XamInputSetState` para mapear determinísticamente los puertos de jugador (`0..3`) y consultas `XUSER_INDEX_ANY` sin pisar mandos nativos.

---

## Instalación Rápida (Binarios `v1.0.2`)

1. **Flashear la Raspberry Pi Pico W:**
   - Conecta la Pico W a tu PC manteniendo presionado el botón **BOOTSEL**.
   - Descarga `pico_bluepad32_4xinput.uf2` desde **GitHub Releases (`v1.0.2`)** (o compílalo con `build_firmware.ps1`) y cópialo a la unidad `RPI-RP2`.
2. **Instalar el Plugin en Xbox 360 (RGH / ABadAvatar / DashLaunch):**
   - Copia `releases/v1.0.2/Pico4XInputPlugin.xex` (o descárgalo de **GitHub Releases**) a tu USB o disco duro (`Usb:\` o `Hdd:\`).
   - Agrégalo a tu `launch.ini`:
     ```ini
     [Plugins]
     plugin1 = Usb:\Pico4XInputPlugin.xex
     ```
3. **Emparejar Mandos Bluetooth:**
   - Conecta la Pico W a un puerto USB de la Xbox 360 (o PC con Windows).
   - Pon cualquier mando Bluetooth en modo emparejamiento; se asignará automáticamente al siguiente slot libre (`P1` a `P4`) con una vibración corta de confirmación.
   - Si ya hay un mando conectado y deseas emparejar un mando **nuevo** después de jugar (`> 10 s`), mantén presionado **`Back/Select + Start`** durante `~1 segundo` para abrir una nueva ventana de emparejamiento de `30 s` (los mandos ya guardados se reconectan solos en cualquier momento presionando su botón `PS`/`Home`).

---

## Compilación desde el Código Fuente

### Firmware Pico W
Requisitos: `Pico SDK 2.1.1`, `Bluepad32`, `CMake`, `Ninja` y `arm-none-eabi-gcc`.
```powershell
cd firmware-pico-w
# Clonar dependencias si aún no están presentes:
git clone --depth 1 --branch 2.1.1 https://github.com/raspberrypi/pico-sdk.git
git -C pico-sdk submodule update --init --depth 1 lib/tinyusb lib/cyw43-driver lib/btstack
git clone --depth 1 https://github.com/ricardoquesada/bluepad32.git

# Aplicar parche de persistencia PS4 genérico en BTstack (opcional recomendado)
git -C pico-sdk/lib/btstack apply ../../../patches/btstack_ps4_bonding.patch

# Compilar
.\build_firmware.ps1
```

### Plugin Xbox 360 (`.xex`)
Requisitos: **Xbox 360 SDK (XDK 21256.3)** (`XEDK` configurado).
```cmd
cd xbox360-plugin
build_plugin.bat
```

---

## Créditos y Proyectos Base
- **[Bluepad32](https://github.com/ricardoquesada/bluepad32)** por Ricardo Quesada (pila Bluetooth multiprotocolo para mandos).
- **[UsbdSecPatch](https://github.com/InvoxiPlayGames/UsbdSecPatch)** por InvoxiPlayGames (parche de autenticación USB para Xbox 360).
- **[hiddriver360](https://github.com/EinTim23/hiddriver360)** por EinTim23 (hooks USBD/XAM, Detours PowerPC y `xkelib`).
- **[TinyUSB](https://github.com/hathach/tinyusb)** y **Raspberry Pi Pico SDK**.
