---
name: session-handoff
description: >-
  Use this skill at the start of a new Antigravity session to recover full project
  context, or at the end of a milestone/hardware test to persist progress into
  PROGRESS.md and docs/HARDWARE_TEST_LOG.md across sessions.
---

# Session Handoff (Continuidad Multi-Sesión)

Procedimiento estándar para que cualquier sesión nueva en Antigravity conozca el avance exacto, las pruebas físicas realizadas y el siguiente paso sin perder contexto.

## Al iniciar una sesión nueva
1. Lee [PROGRESS.md](../../../PROGRESS.md) para ver la versión publicada actual, los hitos cerrados, los residuales abiertos y el **Próximo Paso Inmediato**.
2. Si la solicitud involucra pruebas en consola real o diagnóstico de bugs, lee [docs/HARDWARE_TEST_LOG.md](../../../docs/HARDWARE_TEST_LOG.md).
3. Si la solicitud toca protocolos USB, direcciones de kernel `17559`, DMA o IPC, consulta [docs/ARCHITECTURE_MAP.md](../../../docs/ARCHITECTURE_MAP.md) y [docs/CONTRACTS.md](../../../docs/CONTRACTS.md).
4. Para trabajo multi-subsistema o auditorías, usa los perfiles en `.agents/roles/` (`orchestrator`, `pico-firmware`, `x360-core-plugin`, `bt360-subsystem`, `x360remap-subsystem`, `verifier`).

## Al cerrar un hito o recibir pruebas de hardware
1. **Si el usuario reportó resultados en Xbox 360 física:** anota fecha, versión probada, configuración y resultado exacto en [docs/HARDWARE_TEST_LOG.md](../../../docs/HARDWARE_TEST_LOG.md).
2. **Actualiza [PROGRESS.md](../../../PROGRESS.md):**
   - Marca el hito completado con el veredicto de `verifier` y el resultado de compilación (`0` errores / `0` warnings / `load address`).
   - Actualiza la sección **Próximo Paso Inmediato** con acciones concretas para la siguiente sesión.
   - Anota cualquier residual o limitación nueva sin borrar el historial de contratos.
3. **Si cambió algún contrato binario/USB/DMA/IPC:** actualiza [docs/CONTRACTS.md](../../../docs/CONTRACTS.md).
4. **Distingue siempre** en tu respuesta final qué está verificado por compilación local y qué queda pendiente de validación física en consola.
