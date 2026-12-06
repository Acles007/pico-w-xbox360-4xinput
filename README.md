# Pico W 4-Player Bluetooth Hub para Xbox 360 (v1.2.1)

Convierte una **Raspberry Pi Pico W (RP2040)** en un receptor USB de **ultra baja latencia (`1000 Hz` / `1 ms`)** capaz de conectar hasta **4 mandos Bluetooth simultáneos** (Xbox, PlayStation, Nintendo y genéricos) directamente en **Xbox 360** (`ABadAvatar 17559` / RGH / JTAG / Devkit `17489`), conviviendo dinámicamente con mandos originales de Xbox 360 (cableados o inalámbricos RF) y **servidores stealth como `xbGuard`**.

> **Estado actual:** Versión **v1.2.1** — Corrige por completo el **emparejamiento de mandos nuevos**, el **re-emparejamiento de mandos que se usaron en otro dispositivo** (purgado automático de *Link Keys* / *LTK* caducas) y añade **soporte integral + vinculación automática por cable USB en la propia Xbox 360 para mandos PS3 y clones PS3** (`Feature Report 0x03F5` sin necesitar PC), conservando la compatibilidad blindada con **`xbGuard`** y la latencia mínima a **`1000 Hz` (`1 ms`)** en SRAM.
>
> **Importante:** Actualiza **ambos** archivos (`pico_bluepad32_4xinput.uf2` en la Pico W y `Pico4XInputPlugin.xex` en la Xbox 360) a **`v1.2.1`**.

---

## Arquitectura del Proyecto (v1.2.1)

```text
[Mandos Bluetooth (1..4)]             [Raspberry Pi Pico W (SRAM)]            [Xbox 360 + xbGuard (17559 / 17489)]
 Xbox / PS3 / PS4 / PS5   ──BT──▶  Bluepad32 + BTstack (BLE 7.5ms) ──USB──▶  HidAddDeviceHook (USBD 1000 Hz / 1 ms)
 Switch / Wii / Genéricos          Bucle IRQ __wfe + Hub 64B 1000Hz          + XamUserBind + XamUserLookupDevice
 LED/RGB + Vibración 40Hz ◀──BT──  Comandos 8B (EP OUT 0x01, 2ms)  ◀──USB──  + XInputdReadState (@486) sin caché vieja
```

### Estructura del Repositorio

| Carpeta | Contenido |
| :--- | :--- |
| `firmware-pico-w/` | Código fuente en C para RP2040 (`Pico SDK` + `Bluepad32` + driver TinyUSB Hub HID 64B a `1000 Hz` en SRAM) y parches BTstack (`patches/`). |
| `xbox360-plugin/` | Código fuente en C++ PowerPC del plugin `.xex` para Xbox 360 (`XDK 21256.3` + `Detours` + `xkelib`). |
| `releases/v1.2.1/` | Plugin `.xex` compilado (`Pico4XInputPlugin.xex`); ambos binarios (`.uf2` y `.xex`) están publicados en **GitHub Releases `v1.2.1`**. |

---

## Características (v1.2.1)

### 1. Firmware Raspberry Pi Pico W (`firmware-pico-w/`)
- **Protocolo USB Hub HID Atómico de 64 Bytes a `1000 Hz` (`VID 0x1209 / PID 0x3604`):**
  - Interfaz única USB HID (`bInterfaceClass = 0x03`, `EP IN 0x81` de `64 bytes` a **`1 ms` / `1000 Hz`** + empuje en el mismo microsegundo del paquete Bluetooth, y `EP OUT 0x01` de `32 bytes` a **`2 ms` / `500 Hz`**).
  - Empaqueta los **4 slots (`slots[0..3]`) en una sola transferencia atómica**, garantizando simetría total entre `P1..P4` y evitando por completo el driver `Wgc` de Xbox 360.
- **Ejecución en SRAM + Bucle por Interrupción `__wfe()` + Cero Bloqueo UART:**
  - Ruta crítica de mapeo y USB residente en **SRAM interna (`0x20000xxx`)** sin esperas de caché QSPI XIP, despertando en `< 1 µs` tras cada interrupción USB/BT y sin `stdio_uart` bloqueante.
- **Latencia Mínima Multi-Protocolo & Persistencia en Flash:**
  - **Bluetooth Classic (`BR/EDR`):** Políticas nativas sin bloqueos de *Role Switch* (`0 ms` de lag en Nintendo/genéricos), salida selectiva de *Sniff Mode* para PlayStation (PS3/PS4) y apagado automático de *Inquiry/BLE Scan* a los `8 s` de conectar un mando.
  - **Bluetooth Low Energy (`BLE`):** Intervalo de conexión reducido de `10..30 ms` (`latencia=4`) a **`7.5..11.25 ms` (`latencia=0`)** para mandos Xbox Series / BLE.
  - **Recuperación USB blindada para `ABadAvatar` y `xbGuard`:** Distingue estado configurado vs. no configurado, tolera pausas largas de red/XOSC de `xbGuard` sin autodesconectarse y ejecuta reconexiones limpias de `650..750 ms` tras reinicios suaves (`HalReturnToFirmware`).

### 2. Plugin para Xbox 360 (`xbox360-plugin/`)
- **Driver USB HID Directo + Autodiagnóstico para `xbGuard`:**
  - Captura exclusivamente `VID 0x1209 / PID 0x3604` sin desmontar unidades `Usb:` de `ABadAvatar`, con pool estático de `8` extensiones USBD y re-arme automático si una llamada al hipervisor (`XeKeysExecute`) interrumpe temporalmente `UsbdQueueAsyncTransfer`.
  - Verifica cada `80 ms` mediante **`XamUserLookupDevice` (`xam.xex @521`)** que `XAM` mantenga activos los enlaces virtuales (`0x10000005..0x10000008`), re-enlazándolos automáticamente si `xbGuard` o el inicio de sesión refrescan la tabla de jugadores.
- **Asignación Dinámica de Slots (`0..4` bajo demanda) y Cero Caché Obsoleta:**
  - Ocupa `0` slots cuando no hay mandos Bluetooth encendidos y convive con 1–3 mandos originales de Xbox 360 (cableados o RF).
  - Hilo de sistema a **`200 Hz` (`5 ms`)** y actualización continua de `pdwPacketNumber` en `XInputdReadState (@486)` para evitar estados congelados tras abrir/cerrar menús stealth.

---

## Instalación Rápida (Binarios `v1.2.1`)

1. **Flashear la Raspberry Pi Pico W:**
   - Conecta la Pico W al PC manteniendo presionado **BOOTSEL**.
   - Descarga `pico_bluepad32_4xinput.uf2` desde **GitHub Releases (`v1.2.1`)** y cópialo a la unidad `RPI-RP2`.
2. **Actualizar el Plugin en Xbox 360 (`ABadAvatar` / RGH / DashLaunch / `xbGuard`):**
   - Copia `Pico4XInputPlugin.xex` (`v1.2.1`) a tu USB o disco duro (`Usb:\` o `Hdd:\`) reemplazando la versión anterior.
   - Configúralo en `launch.ini` junto a tus demás plugins (por ejemplo, `plugin2 = Hdd:\xbGuard.xex` y `plugin3 = Hdd:\Pico4XInputPlugin.xex` o `Usb:\Pico4XInputPlugin.xex`).
   - Al iniciar verás en pantalla **`Pico4XInputPlugin v1.2.1 activo`** y **`Pico W: Hub 4 jugadores listo`**.
3. **Emparejar Mandos Bluetooth (Nuevos, Re-vinculados y PS3 Clones):**
   - **Mandos PS4, PS5, Switch, Nintendo, Xbox, 8BitDo y genéricos:** Pon el mando en modo emparejamiento (incluso si antes estuvo vinculado y lo usaste en otro equipo; la Pico W limpia la clave vieja automáticamente). Tienes `60 s` tras encender cada mando para vincular más mandos, o mantén **`Back/Select + Start`** por `~1 s` para reabrir `60 s` de búsqueda.
   - **Mandos PS3 originales y clones PS3:** Con la Pico W conectada a la Xbox 360, conecta tu mando de PS3 por **cable USB** a otro puerto USB de la Xbox 360 durante `~2 segundos`. Verás el aviso **`Mando PS3 vinculado! Desconecta cable y pulsa PS`**; desconecta el cable USB, presiona el botón **PS** y se conectará de forma inalámbrica a la Pico W (si tu clon PS3 también tiene modo Bluetooth directo con `Select/Share + PS`, también es aceptado automáticamente).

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
