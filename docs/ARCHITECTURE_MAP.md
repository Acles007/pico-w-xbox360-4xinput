# Mapa de Arquitectura (`pico-w-xbox360-4xinput`)

## 1. Distribución de carpetas del workspace

| Ruta | Tracked en Git | Rol |
| :--- | :---: | :--- |
| `AGENTS.md` | Sí | Reglas permanentes cargadas automáticamente por Antigravity en cada sesión. |
| `PROGRESS.md` | Sí | Estado vivo de hitos, contratos, bugs cerrados, pendientes y próximo paso. |
| `docs/` | Sí | Mapa de arquitectura, contratos binarios/USB/HCI/IPC y registro de pruebas en consola real. |
| `.agents/roles/` | Sí | Perfiles de subagentes especializados (equivalente Antigravity de `.opencode/agents/`). |
| `.agents/skills/` | Sí | Habilidades progresivas (`session-handoff`, `build-and-verify`, `release-pipeline`) descubiertas automáticamente por Antigravity. |
| `Pico4XInputPlugin/` | Sí | Código fuente unificado del plugin Xbox 360 (`UsbdSecPatchPlugin.cpp`, `Detours.*`, `UnifiedRouter.h`, `bt360/`, `x360remap/`, `xex.xml`, `build_plugin.bat`). |
| `firmware-pico-w/` | Sí | Código fuente versionado del firmware RP2040 (`src/`, `patches/`, `CMakeLists.txt`, `build_firmware.ps1`). |
| `xbox360-plugin/` | Sí | Espejo histórico del núcleo `UsbdSecPatchPlugin.cpp`. |
| `releases/vX.Y.Z/` | Parcial (`.xex`) | Binarios de release (`.uf2` y `.zip` se adjuntan a GitHub Releases y se ignoran en Git). |
| `xbox360_4xinput_plugin/` | **No** (`.gitignore`) | Entorno local de compilación con `XDK_extracted/XDK` (`21256.3`) y referencias **SOLO LECTURA** (`ref_plugins/`, `hiddriver360/`, `UsbdSecPatch/`). |
| `pico_bluepad32_4xinput/` | **No** (`.gitignore`) | Entorno local de compilación RP2040 con `pico-sdk/`, `bluepad32/`, `tools/` (ARM GCC, pioasm, picotool) y `build/`. |

---

## 2. Arquitectura en ejecución (Xbox 360 + Pi Pico W + USB BT + USB HID)

```text
                        ┌──────────────────────────────────────────────────────┐
                        │       Pico4XInputPlugin.xex (0x91A00000, DLL)        │
                        │       Arranque escalonado (ABadAvatar-safe)          │
                        ├──────────────────┬──────────────────┬────────────────┤
                        │ 1) Pico W Core   │ 2) X360REMAP     │ 3) BT360       │
                        │   (t = 2.2 s)    │   (t = 3.7 s)    │   (t = 5.5 s)  │
                        ├──────────────────┼──────────────────┼────────────────┤
[Pi Pico W 0x1209:3604]─┼─▶ HidAddDevice   │                  │                │
  (1..4 BT pads 1000Hz) │   64B atomic IN  │                  │                │
                        │   XamUserBind    │                  │                │
                        │   XInputdRead    │                  │                │
[USB Keyboard/Mouse/HID]┼──────────────────┼─▶ X360REMAP HID  │ (HidUsb=OFF)   │
                        │                  │   WASD/NKRO/pad  │                │
[USB BT Dongle 0xE0/01]─┼──────────────────┼──────────────────┼─▶ UsbBtDriver  │
  (Audio A2DP / BT/BLE) │                  │                  │   DPC CPU 2    │
                        │                  │                  │   DMA __dcbf   │
                        │                  │                  │   Ord 890 cold │
                        │                  │                  │   IPC ord 1..48│
                        └──────────────────┴──────────────────┴────────────────┘
```

---

## 3. Aislamiento estricto entre subsistemas
- **`UsbdSecPatchPlugin.cpp` (Pico W Core):**
  - Solo reclama `VID 0x1209 / PID 0x3604` (Hub 4-Player) y temporalmente `VID 0x054C / PID 0x0268|0x042F` (PS3 cableado para grabar MAC vía `Feature 0x03F5`).
  - Hilo `NotificationWorkerThread`: duerme `4 ms` (`250 Hz`) si `g_PicoUsbActive == true`, o `25 ms` si la Pico W no está conectada.
  - Audita cada `80 ms` los enlaces virtuales (`0x10000005..0x10000008`) vía `XamUserLookupDevice (@521)` para sobrevivir a `xbGuard`.
- **`bt360/` (AnyLink 360 v2.0):**
  - `UsbdMatchDeviceCb` rechaza explícitamente `0x1209:0x3604` (Pico W), `0x045E` (Microsoft), `0x08` (Mass Storage), `0x09` (Hubs) y `0x03` (HID USB).
  - Cuando `g_drv.device == NULL`, el hilo trabajador duerme `150 ms` sin generar tráfico USB ni escrituras a disco.
  - Sirve a `AnyLink 360 Manager v2.0` mediante detours de `XexGetModuleHandle (@405)` y `XexGetProcedureAddress (@407)` para ordinals `1..48`.
- **`x360remap/`:**
  - Atiende teclados, ratones y mandos USB HID cableados sin interferir con la Pico W ni con dongles Bluetooth HCI.
  - `EN_TEST_DISABLE_DISK_LOG = 1` evita cualquier escritura de log a `Usb0:` durante boot o gameplay.

---

## 4. Referencias de kernel Retail `17559` (verificadas)
- `xboxkrnl.exe` ordinals usados en `bt360/usb_bt_driver.cpp`:
  - `111` `KeInitializeDpc`, `112` `KeInitializeEvent`, `123` `KeInsertQueueDpc`
  - `403` `XexExecutableModuleHandle`
  - `740..759` APIs estándar `USBD` (`UsbdAddDeviceComplete`, `UsbdQueueAsyncTransfer`, `UsbdRegisterDriverObject`, etc.)
  - `890` `UsbdTitleDriverResetAllUnrecognizedPorts` (`0x800D9BB8`, prólogo `0x7D8802A6`, `0x4803300D`)
- Direcciones Retail `17559` (siempre protegidas por guard `XboxKrnlVersion->Build == 17559` y `*(u32*)0x8010D334 != 0`):
  - `0x801721D0` (`u16 == 0x0013`) → `0x801721D3` contiene `TargetNumber` del DPC de USBD (`3` = CPU 2).
  - `0x801A7FA0` → `K17559_UNRECOGNIZED_TABLE` (`20` entradas `{ void* node; u32 mask; }`).
  - `0x800E4D68` / `0x800E4D28` → `HidAddDevice` / `HidRemoveDevice` (Devkit `17489`: `0x8011AE38` / `0x8011ADF8`).
  - `0x816D9060` → `XamUserBindDeviceCallback` (Devkit `>= 17489`: `0x817A34B8`).
