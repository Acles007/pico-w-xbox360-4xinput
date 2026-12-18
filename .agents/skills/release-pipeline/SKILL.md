---
name: release-pipeline
description: >-
  Use this skill automatically at the end of every verified milestone or fix (after
  verifier approves) to bump the semantic version, update README.md/CHANGELOG.md/VERSION/PROGRESS.md
  with a full description of changes, sync binaries to releases/vX.Y.Z/, commit, tag,
  push to GitHub, and publish the GitHub Release with all 3 assets attached.
---

# Release Pipeline (`vX.Y.Z`)

> **Autorización permanente del usuario:** Cada mejora verificada y aprobada por `verifier` DEBE publicarse como nueva versión en GitHub (commit + tag + `git push origin main --tags` + `gh release create vX.Y.Z`) actualizando la descripción del repositorio (`README.md`, `CHANGELOG.md`, `VERSION` y `PROGRESS.md`). Nunca usar `git push --force` ni incluir carpetas de SDK.

## Pasos
1. Confirmar veredicto **APTO** (o **APTO CON OBSERVACIONES** sin bloqueantes) del rol `verifier` usando la skill `build-and-verify`.
2. Actualizar `UNIFIED_PLUGIN_VERSION` en `UnifiedRouter.h`, recompilar `Pico4XInputPlugin.xex` y verificar `imagexex /DUMP`.
3. Sincronizar fuentes y binario compilado hacia los árboles versionados:
   - `Pico4XInputPlugin/` (fuentes + `Pico4XInputPlugin.xex`)
   - `xbox360-plugin/UsbdSecPatchPlugin.cpp`
   - `firmware-pico-w/src/` (si cambió el firmware)
4. Crear `releases/vX.Y.Z/` con los 3 artefactos de distribución:
   - `Pico4XInputPlugin.xex` (tracked en Git)
   - `pico_bluepad32_4xinput.uf2` (ignorado en Git, adjunto en GitHub Release)
   - `AnyLink360_Manager_v2.0.zip` (ignorado en Git, adjunto en GitHub Release)
5. Actualizar `VERSION`, `CHANGELOG.md`, `README.md` y `PROGRESS.md`.
6. Hacer `git add` selectivo (nunca incluir SDKs), `git commit`, `git tag -a vX.Y.Z`, `git push origin main --tags` y `gh release create vX.Y.Z` adjuntando los 3 archivos.
7. Verificar con `gh release view vX.Y.Z --json tagName,url,assets` que los 3 assets figuren en estado `uploaded`.
