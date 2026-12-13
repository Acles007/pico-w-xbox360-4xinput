#pragma once

#include <xtl.h>
#include <ppcintrinsics.h>
#include <stdint.h>

#ifndef UNIFIED_NTSTATUS_DEFINED
#define UNIFIED_NTSTATUS_DEFINED
typedef LONG NTSTATUS;
#endif

// ============================================================================
// UnifiedRouter.h - Enrutador Central sin Conflictos para Pico4XInputPlugin v1.3.0
//   1. Pico W Hub  (0x10000005 .. 0x10000008, UID 0xA7553952 + slot) -> solo VID 0x1209 / PID 0x3604
//   2. BT360       (0x10000009 .. 0x1000000C, UID 0xB7360100 + slot) -> solo dongle USB BT (0xE0/0x01/0x01)
//   3. X360REMAP   (0x1000000D .. 0x10000010, UID 0xA7553960 + idx)  -> teclado/ratón/HID genéricos USB
// ============================================================================

#define UNIFIED_PLUGIN_VERSION      "1.3.3"
#define PLUGIN_THREAD_STACK         0x10000u

#define PICO_CTX_BASE               0x10000005u
#define PICO_CTX_COUNT              4u
#define BT360_CTX_BASE              0x10000009u
#define BT360_CTX_COUNT             4u
#define X360REMAP_CTX_BASE          0x1000000Du
#define X360REMAP_CTX_COUNT         4u

// Estructuras XINPUT_CAPABILITIES_EX compatibles con xam.xex
#ifndef UNIFIED_XINPUT_CAPABILITIES_EX_DEFINED
#define UNIFIED_XINPUT_CAPABILITIES_EX_DEFINED
typedef struct _UNIFIED_XINPUT_CAPABILITIES_EX {
    BYTE             Type;
    BYTE             SubType;
    WORD             Flags;
    XINPUT_GAMEPAD   Gamepad;
    XINPUT_VIBRATION Vibration;
    DWORD            unk1;
    DWORD            unk2;
} UNIFIED_XINPUT_CAPABILITIES_EX, *PUNIFIED_XINPUT_CAPABILITIES_EX;
#endif

// Utilidad PowerPC: limpieza de caché de datos + invalidación de caché de instrucciones (BT360)
static __declspec(noinline) void Unified_PowerPC_Icbi(void* addr) {
    (void)addr;
    __emit(0x7C001FAC); // icbi 0, r3
}

static inline void Unified_FlushPowerPCCache(void* addr, DWORD size) {
    if (!addr || size == 0u) return;
    const uintptr_t start = reinterpret_cast<uintptr_t>(addr) & ~static_cast<uintptr_t>(31u);
    const uintptr_t end   = (reinterpret_cast<uintptr_t>(addr) + size + 31u) & ~static_cast<uintptr_t>(31u);
    for (uintptr_t p = start; p < end; p += 32u) {
        __dcbst(0, reinterpret_cast<void*>(p));
    }
    __sync();
    for (uintptr_t p = start; p < end; p += 32u) {
        Unified_PowerPC_Icbi(reinterpret_cast<void*>(p));
    }
    __emit(0x4C00012C); // isync
}

// Detección de hooks ajenos (xbGuard / servidores stealth) antes de escribir en funciones del sistema (BT360)
static inline bool Unified_HasForeignHookAt(const void* addr) {
    if (!addr) return false;
    const DWORD* insns = reinterpret_cast<const DWORD*>(addr);
    const DWORD w0 = insns[0];
    // Detectar lis r11/r12 + ori/addi + mtctr + bctr o salto incondicional directo `b` (0x48xxxxxx)
    if ((w0 & 0xFC000000u) == 0x48000000u) return true;
    if ((w0 & 0xFFFF0000u) == 0x3D600000u || (w0 & 0xFFFF0000u) == 0x3D800000u) return true;
    return false;
}

// Guardia de reentrancia por hilo lock-free (BT360) para evitar recursión infinita en XInputdReadState / XamInput*
struct UnifiedReentGuardTable {
    static const int kCap = 64;
    volatile LONG tids[kCap];

    void Reset() {
        for (int i = 0; i < kCap; ++i) tids[i] = 0;
    }

    bool Enter(DWORD tid) {
        if (tid == 0u) tid = 1u;
        for (int i = 0; i < kCap; ++i) {
            if (static_cast<DWORD>(tids[i]) == tid) return false;
        }
        for (int i = 0; i < kCap; ++i) {
            if (InterlockedCompareExchange(&tids[i], static_cast<LONG>(tid), 0) == 0) {
                return true;
            }
        }
        return true;
    }

    void Leave(DWORD tid) {
        if (tid == 0u) tid = 1u;
        for (int i = 0; i < kCap; ++i) {
            if (static_cast<DWORD>(tids[i]) == tid) {
                InterlockedCompareExchange(&tids[i], 0, static_cast<LONG>(tid));
            }
        }
    }
};

// Llamadas a funciones originales y utilidades compartidas exportadas por el núcleo (UsbdSecPatchPlugin.cpp)
int      Unified_OrigHidAddDevice(void* handle);
int      Unified_OrigHidRemoveDevice(void* handle);
NTSTATUS Unified_OrigXInputdReadState(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pbUnknown);
DWORD    Unified_OrigXamInputGetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_STATE pState);
DWORD    Unified_OrigXamInputGetCapabilitiesEx(DWORD unk, DWORD dwUserIndex, DWORD dwFlags, void* pCapabilities);
DWORD    Unified_OrigXamInputSetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_VIBRATION pVibration, BYTE bAmplitude, BYTE bFrequency, BYTE bOffset);

bool     Unified_IsNotifyUiSafe();
bool     Unified_IsPicoBtMacReady();
void*    Unified_GetXamUserBindDeviceCallbackPtr();

// Interfaz del subsistema BT360 (AnyLink360) - solo activo con dongle USB Bluetooth
void     Bt360_StartMonitor(HANDLE hModule);
void     Bt360_StopMonitor();
bool     Bt360_IsDongleActive();
void*    Bt360_ResolveIpcOrdinal(DWORD ordinal);
NTSTATUS Bt360_ReadState(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pbUnknown);
DWORD    Bt360_GetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_STATE pState);
DWORD    Bt360_GetCapabilitiesEx(DWORD unk, DWORD dwUserIndex, DWORD dwFlags, void* pCapabilities);
DWORD    Bt360_SetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_VIBRATION pVibration);

// Interfaz del subsistema X360REMAP - teclado, ratón y mandos USB HID genéricos
bool     X360Remap_Init();
bool     X360Remap_IsDeviceClaimed(void* handle);
int      X360Remap_OnHidAddDevice(void* handle);
int      X360Remap_OnHidRemoveDevice(void* handle);
NTSTATUS X360Remap_ReadState(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pbUnknown);
void     X360Remap_OnRealPadRead(DWORD dwDeviceContext, NTSTATUS origStatus, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData);
DWORD    X360Remap_GetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_STATE pState);
DWORD    X360Remap_GetCapabilitiesEx(DWORD unk, DWORD dwUserIndex, DWORD dwFlags, void* pCapabilities);
DWORD    X360Remap_SetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_VIBRATION pVibration, BYTE bAmplitude, BYTE bFrequency, BYTE bOffset);
