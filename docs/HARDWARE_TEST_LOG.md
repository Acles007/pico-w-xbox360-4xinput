# Registro de Pruebas en Hardware Real (Xbox 360)

> **Entorno de pruebas del usuario:** Xbox 360 Retail Kernel `17559` + `ABadAvatar` (liberación por USB) + `xbGuard` + inicio automático en **Aurora** + Raspberry Pi Pico W + adaptador USB Bluetooth + teclado USB + mandos (PS3/clon, PS4/clon, Nintendo genérico) + bocina Bluetooth **UE Wonderboom 2**.

---

## `v1.3.4` — Pendiente de validación en consola física (publicado 2026-12-18)
- **Binarios a probar:** `Pico4XInputPlugin.xex` (`v1.3.4`, `0x91A00000`) + `pico_bluepad32_4xinput.uf2` (`v1.3.4`, `1,203,200 B`) + `AnyLink360_Manager_v2.0.zip`.
- **Matriz de verificación pendiente:**
  - [ ] **Prueba 1 (Pico W multi-mando sin desconectar):** Con 1 mando conectado (LED fijo), activar modo emparejamiento vía `BOOTSEL` o `LB + RB + Back + Start` (`1.5 s`), confirmar LED rápido (`150 ms`), vincular 2.º/3.º/4.º mando nuevo sin desconectar los activos, confirmar retorno a LED fijo, cero latencia y reconexión tras reinicio.
  - [ ] **Prueba 2 (BT360 escaneo + UE Wonderboom 2):** Abrir `AnyLink 360 Manager v2.0`, escanear con mando Bluetooth + bocina **UE Wonderboom 2** en modo emparejamiento y confirmar detección/conexión sin afectar estabilidad en Aurora ni Pico W/teclado USB.
  - [ ] **Prueba 3 (Diagnóstico opcional `Hdd:`):** Si el escaneo BT360 aún mostrara `0` dispositivos con algún dongle específico, extraer `Hdd:\Pico4XInput_bt360_diag.log`.

---

## `v1.3.3` — Pruebas reportadas el 2026-12-18 (consola física)
- **Binarios probados:** `Pico4XInputPlugin.xex` (`v1.3.3`, `348,160 B`, `0x91A00000`) + `pico_bluepad32_4xinput.uf2` (`v1.3.2`) + `AnyLink360_Manager_v2.0.zip`.
- **Resultados confirmados:**
  - [x] **Estabilidad general (`v1.3.3`):** Sin crasheos en Aurora/`ABadAvatar`; Pi Pico W recuerda y reconecta los mandos previamente vinculados sin latencia.
  - [ ] **Fallo 1 — Pi Pico W (emparejamiento multi-mando):** Mientras ya hay uno o más mandos conectados a la Pico W, NO es posible vincular un mando nuevo (2.º, 3.º o 4.º) hasta desconectar los actuales y que el LED de la Pico W vuelva a parpadear.
  - [ ] **Fallo 2 — BT360 (`AnyLink 360 Manager v2.0`):** Aunque el adaptador Bluetooth USB aparece detectado como listo (`Ready`) en la app, el escaneo sigue mostrando `0` dispositivos y no conecta mandos Bluetooth ni la bocina **UE Wonderboom 2**.
  - [ ] **Pendiente de re-validación completa:** Prueba A/B/C/D tras aplicar fixes de emparejamiento multi-mando en `.uf2` y diagnóstico/corrección USB-HCI de `BT360` en `.xex`.

---

## `v1.3.2` — Pruebas reportadas el 2026-12-13 (4 pruebas físicas)
- **Prueba 1 (Pico W sin mandos + adaptador BT USB):** Crasheó antes de terminar de cargar Aurora. *(Causa diagnosticada y corregida en `v1.3.3`: sondeo `EP0` con `closeTrb` en pila + saturación `Usb0:`.)*
- **Prueba 2 (Pico W + mando PS3 + adaptador BT USB):** Aurora cargó y el mando PS3 se movió sin desenchufar la Pico W (validó el `.uf2` `v1.3.2`), pero crasheó a los ~5 s. *(Causa: primer tick de `ProbeAndAttachColdBootDongle` a los 5 s.)*
- **Prueba 3 (Teclado USB en arranque + adaptador BT USB):** Crasheó al iniciar Aurora. *(Causa: `ProbeAndAttachColdBootDongle` sobre teclado `bDeviceClass == 0x00` + parches `.text` sin `icbi`.)*
- **Prueba 4 (Solo adaptador BT USB al arranque; teclado conectado tras notificaciones):** Aurora arrancó bien; teclado funcionó ~10 s y luego crasheó. *(Causa: `ProbeAndAttachColdBootDongle` a los 10 s.)*
- **BT360 en `v1.3.2`:** Adaptador BT no detectado en cold-boot (requirió desconectar/conectar); tras `Ready`, escaneo mostró `0` dispositivos (ni mandos ni **UE Wonderboom 2**). *(Causas corregidas en `v1.3.3`: ordinal `890`, caché L2 `__dcbf`, paquetes completos `16 B` y contención BLE.)*

---

## `v1.1.0` — Referencia histórica estable (Pico W 4 jugadores)
- Confirmada en consola real con los 4 slots operativos (PS3, PS4 y Nintendo sin retraso), con pendientes de `xbGuard`/cold-boot que se resolvieron en `v1.2.x` y `v1.3.2`.
