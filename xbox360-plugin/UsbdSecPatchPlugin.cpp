//=============================================================================
// UsbdSecPatchPlugin.cpp (Pico W 4-Player XInput + Bluepad32 Plugin for Xbox 360)
// Basado en:
//   - InvoxiPlayGames/UsbdSecPatch (UsbdSecPatchPlugin.cpp & ppcasm.h)
//   - EinTim23/hiddriver360 (Detours.h, Usbd hooks, XNotify patch & XamInput hooks)
// Target: Xbox 360 (PowerPC / XDK 21256.3 / Kernel 17489 & 17559 + ABadAvatar)
//=============================================================================

#include <xtl.h>
#include <ppcintrinsics.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include "ppcasm.h"
#include "Detours.h"
#include "usb.h"

typedef LONG NTSTATUS;

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS                     ((NTSTATUS)0x00000000L)
#endif
#ifndef NT_ERROR
#define NT_ERROR(Status)                   ((((ULONG)(Status)) >> 30) == 3)
#endif

//-----------------------------------------------------------------------------
// Declaración directa de XNotifyQueueUI importada de xam.xex (@656 via xkelib.lib)
//-----------------------------------------------------------------------------
extern "C" VOID NTAPI XNotifyQueueUI(
    DWORD     exnq,
    DWORD     dwUserIndex,
    ULONGLONG qwAreas,
    LPCWSTR   displayText,
    PVOID     contextData
);

//-----------------------------------------------------------------------------
// Direcciones de parche para WgcAddDevice y UsbdIsDeviceAuthenticated
//-----------------------------------------------------------------------------
#define WGCADDDEVICE_INST_17559            0x800F98E0
#define WGCADDDEVICE_INST_17489_DEV        0x801341F4
#define WGCADDDEVICE_INST_15574            0x800F9BD0
#define WGCADDDEVICE_INST_13604            0x800F75D0
#define WGCADDDEVICE_INST_9199             0x800ED7DC
#define WGCADDDEVICE_INST_7258             0x800E618C
#define WGCADDDEVICE_INST_6717             0x800E48A4
#define WGCADDDEVICE_INST_1888             0x800B862C

#define USBDISDEVICEAUTHENTICATED_9199     0x800CF280
#define USBDISDEVICEAUTHENTICATED_7258     0x800C7128
#define USBDISDEVICEAUTHENTICATED_6717     0x800C5950
#define USBDISDEVICEAUTHENTICATED_1888     0x800A0A08

#define WGCBINDTOUSER_INST_17489_DEV       0x801331F0

// Identificadores USB de nuestra Raspberry Pi Pico W (4-Player XInput Composite)
#define PICO_XINPUT_VID                    0x045E
#define PICO_XINPUT_PID                    0x028E
#define PICO_XINPUT_BCD_DEVICE             0x0490
#define PICO_XINPUT_NUM_INTERFACES         4
#define PICO_VIRTUAL_BIND_ID_BASE          0xB5001000u
#define PICO_VIRTUAL_CONTEXT_BASE          0x10005000u

// Telemetría embebida en los bytes reservados del reporte XInput de 20 bytes (Pico W -> Xbox 360)
#define PICO_REPORT_MAGIC_BYTE0            0xB3
#define PICO_BT_KIND_NONE                  0
#define PICO_BT_KIND_XBOX                  1
#define PICO_BT_KIND_PLAYSTATION           2
#define PICO_BT_KIND_NINTENDO              3
#define PICO_BT_KIND_GENERIC               4

// Constantes de hilos y tipos de proceso del Kernel de Xbox 360
#define EX_CREATE_FLAG_SUSPENDED           0x00000001
#define EX_CREATE_FLAG_SYSTEM              0x00000002
#define KPROC_TYPE_USER                    1
#define KPROC_TYPE_SYSTEM                  2

//-----------------------------------------------------------------------------
// Estructuras del Kernel de Xbox 360
//-----------------------------------------------------------------------------
typedef struct _XBOX_KRNL_VERSION {
    WORD Major;
    WORD Minor;
    WORD Build;
    WORD Qfe;
} XBOX_KRNL_VERSION, *PXBOX_KRNL_VERSION;

typedef struct _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR  Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

typedef struct _STRING {
    USHORT Length;
    USHORT MaximumLength;
    PCHAR  Buffer;
} STRING, *PSTRING;

typedef struct _LDR_DATA_TABLE_ENTRY {
    LIST_ENTRY     InLoadOrderLinks;
    LIST_ENTRY     InClosureOrderLinks;
    LIST_ENTRY     InInitializationOrderLinks;
    PVOID          NtHeadersBase;
    PVOID          ImageBase;
    DWORD          SizeOfNtImage;
    UNICODE_STRING FullDllName;
    UNICODE_STRING BaseDllName;
    DWORD          Flags;
    DWORD          SizeOfFullImage;
    PVOID          EntryPoint;
    WORD           LoadCount;
    WORD           ModuleIndex;
    PVOID          DllBaseOriginal;
    DWORD          CheckSum;
    DWORD          ModuleLoadFlags;
    DWORD          TimeDateStamp;
    PVOID          LoadedImports;
    PVOID          XexHeaderBase;
    union {
        STRING LoadFileName;
        struct {
            PVOID ClosureRoot;
            PVOID TraversalParent;
        } asEntry;
    } inf;
} LDR_DATA_TABLE_ENTRY, *PLDR_DATA_TABLE_ENTRY;

EXTERN_C {
    VOID  DbgPrint(const char* s, ...);
    VOID  NTAPI KeSweepIcacheRange(PVOID Address, DWORD cbBytes);
    DWORD XexGetModuleHandle(PCSTR moduleName, PHANDLE hand);
    DWORD XexGetProcedureAddress(HANDLE hand, DWORD dwOrdinal, PVOID Address);
    DWORD ExCreateThread(
        PHANDLE pHandle,
        DWORD dwStackSize,
        LPDWORD lpThreadId,
        PVOID apiThreadStartup,
        LPTHREAD_START_ROUTINE lpStartAddress,
        LPVOID lpParameter,
        DWORD dwCreationFlagsModifier
    );
    VOID XapiThreadStartup(VOID (__cdecl *StartRoutine)(PVOID), PVOID StartContext, DWORD dwExitCode);
    extern PXBOX_KRNL_VERSION XboxKrnlVersion;
}

//-----------------------------------------------------------------------------
// Estructuras USBD y XInput de 20 bytes
//-----------------------------------------------------------------------------
struct deviceHandle;

struct UsbTrb {
    DWORD endpoint;
    DWORD callback;
    DWORD savedEndpoint;
    BYTE  padding[4];
    BYTE  flags;
    BYTE  controllerIndex;
    BYTE  pad2;
    BYTE  endpointIndex;
    void* buffer;
    DWORD length;
};

typedef struct _XINPUT_CAPABILITIESEX {
    BYTE             Type;
    BYTE             SubType;
    WORD             Flags;
    XINPUT_GAMEPAD   Gamepad;
    XINPUT_VIBRATION Vibration;
    DWORD            unk1;
    DWORD            unk2;
    DWORD            unk3;
} XINPUT_CAPABILITIES_EX, *PXINPUT_CAPABILITIES_EX;

#pragma pack(push, 1)
struct PicoXInputReport20 {
    uint8_t  report_id;      // Byte 0:  0x00
    uint8_t  report_size;    // Byte 1:  0x14 (20 bytes)
    uint8_t  buttons_0;      // Byte 2:  DPAD, Start, Back, L3, R3
    uint8_t  buttons_1;      // Byte 3:  LB, RB, Guide(0x04), A(0x10), B(0x20), X(0x40), Y(0x80)
    uint8_t  lt;             // Byte 4:  Left Trigger  (0..255)
    uint8_t  rt;             // Byte 5:  Right Trigger (0..255)
    int16_t  lx;             // Byte 6..7:   Left Stick X  (LE)
    int16_t  ly;             // Byte 8..9:   Left Stick Y  (LE)
    int16_t  rx;             // Byte 10..11: Right Stick X (LE)
    int16_t  ry;             // Byte 12..13: Right Stick Y (LE)
    uint8_t  reserved[6];    // Byte 14..19: [0]=0xB3 magic, [1]=bt_connected, [2]=bt_kind
};
#pragma pack(pop)

typedef int (*usbd_trb_callback_t)(DWORD trbPtr, int32_t status);

struct PicoXInputSlot {
    volatile bool       interfaceActive;   // Endpoint IN (0x81..0x84) abierto por USBD
    volatile bool       btConnected;       // Mando Bluetooth activo en este slot
    volatile bool       virtualBound;      // Vinculado en XAM via XamUserBindDeviceCallback
    volatile uint8_t    btKind;            // 1=Xbox, 2=PS, 3=Nintendo, 4=Generico
    volatile uint8_t    mappedUser;        // Índice Xbox (0..3) asignado por XAM/virtual bind, o 0xFF
    volatile uint8_t    wgcUser;           // Índice Xbox (0..3) observado en EP OUT si Wgc lo enlazó, o 0xFF
    uint8_t             endpointInAddr;    // 0x81, 0x82, 0x83, 0x84
    deviceHandle*       devHandle;
    DWORD               epInHandle;        // Handle interno EP IN devuelto por UsbdOpenEndpoint
    DWORD               epOutHandle;       // Handle interno EP OUT devuelto por UsbdOpenEndpoint
    DWORD               connectTick;       // Tick de conexión Bluetooth
    DWORD               lastBindAttemptTick; // Backoff de reintento XamUserBindDeviceCallback
    usbd_trb_callback_t origTrbCallback;   // Callback original de WgcAddDevice
    volatile DWORD      packetNumber;
    XINPUT_GAMEPAD      gamepadState;
} __declspec(align(4));

struct WiredXboxSlot {
    volatile bool active;
    volatile uint8_t mappedUser;
    deviceHandle* devHandle;
    DWORD         epInHandle;
};

static PicoXInputSlot g_PicoSlots[PICO_XINPUT_NUM_INTERFACES] = {};
static WiredXboxSlot  g_WiredSlots[PICO_XINPUT_NUM_INTERFACES] = {};
static volatile uint8_t g_WiredUserMask = 0;

//-----------------------------------------------------------------------------
// Cola sin bloqueos (Lock-Free Ring Queue) para Notificaciones HUD XNotifyQueueUI
//-----------------------------------------------------------------------------
#define MAX_PENDING_NOTIFICATIONS 16

struct PendingNotifyItem {
    wchar_t text[64];
};

static PendingNotifyItem g_NotifyQueue[MAX_PENDING_NOTIFICATIONS] = {};
static volatile LONG     g_NotifyWriteIdx = 0;
static volatile LONG     g_NotifyReadIdx  = 0;

static volatile LONG     g_ActiveInterfacesBitmask     = 0;
static volatile bool     g_NotifiedDeviceConnected     = false;
static volatile bool     g_NotifiedAllFourInterfaces   = false;
static volatile bool     g_PrevBtConnected[PICO_XINPUT_NUM_INTERFACES] = {};

static void EnqueueHudNotification(const wchar_t* msg) {
    if (!msg) return;
    LONG w = g_NotifyWriteIdx;
    LONG nextW = (w + 1) % MAX_PENDING_NOTIFICATIONS;
    if (nextW == g_NotifyReadIdx) {
        return; // Cola llena
    }
    wcsncpy(g_NotifyQueue[w].text, msg, 63);
    g_NotifyQueue[w].text[63] = L'\0';
    __lwsync();
    g_NotifyWriteIdx = nextW;
}

//-----------------------------------------------------------------------------
// Punteros a Funciones del Kernel y XAM
//-----------------------------------------------------------------------------
typedef usb_device_descriptor* (*usb_device_descriptor_func_t)(deviceHandle* handle);
typedef NTSTATUS               (*usb_open_endpoint_func_t)(deviceHandle* handle, int transfertype, int endpointAddress, int maxPacketLength, int interval, DWORD* pEndpoint);
typedef int                    (*usb_queue_async_transfer_func_t)(deviceHandle* handle, void* trb);
typedef int                    (*usb_add_device_complete_func_t)(deviceHandle* handle, int statusCode);
typedef NTSTATUS               (*usb_remove_device_complete_func_t)(deviceHandle* handle);
typedef BOOL                   (*mm_is_address_valid_func_t)(PVOID VirtualAddress);
typedef BYTE                   (*ke_get_current_process_type_func_t)();
typedef void                   (*ke_set_current_process_type_func_t)(DWORD processType);
typedef DWORD                  (*xam_input_send_xenon_button_press_func_t)(DWORD dwUserIndex);
typedef NTSTATUS               (*xinputd_read_state_func_t)(DWORD DeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pbUnknown);
typedef int                    (*xam_user_bind_device_callback_func_t)(unsigned int controllerId, unsigned int context, unsigned char category, bool disconnect, unsigned char* userIndex);

static usb_device_descriptor_func_t             UsbdGetDeviceDescriptor       = nullptr;
static usb_open_endpoint_func_t                 UsbdOpenEndpointOrigPtr       = nullptr;
static usb_queue_async_transfer_func_t          UsbdQueueAsyncTransferOrigPtr = nullptr;
static void*                                    UsbdAddDeviceCompleteOrigPtr  = nullptr;
static usb_remove_device_complete_func_t        UsbdRemoveDeviceCompletePtr   = nullptr;
static mm_is_address_valid_func_t               MmIsAddressValidPtr           = nullptr;
static ke_get_current_process_type_func_t       KeGetCurrentProcessTypePtr    = nullptr;
static ke_set_current_process_type_func_t       KeSetCurrentProcessTypePtr    = nullptr;
static xam_input_send_xenon_button_press_func_t XamInputSendXenonButtonPress  = nullptr;
static xam_user_bind_device_callback_func_t     XamUserBindDeviceCallback     = nullptr;

static void* XInputdReadStatePtr          = nullptr;
static void* XamInputGetStatePtr          = nullptr;
static void* XamInputGetCapabilitiesExPtr = nullptr;
static void* XamInputSetStatePtr          = nullptr;
static void* NotificationPatchPtr         = nullptr;

static bool          g_IsDevkit                 = false;
static volatile bool g_XboxReadyForVirtualBind  = false;
static volatile DWORD g_PicoOpenThreadId        = 0;
static volatile DWORD g_PicoOpenTick            = 0;
static volatile bool  g_XamUserBindDetourInstalled = false;

// Instancias de Detours PowerPC
static Detour UsbdOpenEndpointDetour;
static Detour UsbdQueueAsyncTransferDetour;
static Detour UsbdAddDeviceCompleteDetour;
static Detour UsbdRemoveDeviceCompleteDetour;
static Detour XamUserBindDeviceDetour;
static Detour XInputdReadStateDetour;
static Detour XamInputGetStateDetour;
static Detour XamInputGetCapabilitiesDetour;
static Detour XamInputSetStateDetour;

//-----------------------------------------------------------------------------
// Utilidades de Caché de Instrucciones PowerPC y Endianness
//-----------------------------------------------------------------------------
static void FlushCodeCachePPC(void* addr, uint32_t len) {
    KeSweepIcacheRange(addr, len);
}

static inline uint16_t bswap16(uint16_t val) {
    return (uint16_t)((val >> 8) | (val << 8));
}

static inline int16_t bswap16_s(int16_t val) {
    uint16_t u = (uint16_t)val;
    return (int16_t)((u >> 8) | (u << 8));
}

//-----------------------------------------------------------------------------
// Llamada a XNotifyQueueUI (importada de xam.xex, igual que hiddriver360)
//-----------------------------------------------------------------------------
extern "C" void XNotifyQueueUI_SafeCall(
    DWORD     dwType,
    DWORD     dwUserIndex,
    DWORD     dwPriority,
    LPCWSTR   pwszStringParam,
    ULONGLONG qwParam
) {
    if (!pwszStringParam) {
        return;
    }
    XNotifyQueueUI(dwType, dwUserIndex, (ULONGLONG)dwPriority, (LPWSTR)pwszStringParam, (PVOID)(uintptr_t)qwParam);
}

static DWORD ResolveUserForPicoSlot(uint8_t slotIdx);
static NTSTATUS XInputdReadStateHook(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pbUnknown);
static DWORD XamInputGetStateHook(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_STATE pState);
static DWORD XamInputGetCapabilitiesExHook(DWORD unk, DWORD dwUserIndex, DWORD dwFlags, PXINPUT_CAPABILITIES_EX pCapabilities);

static int CallOrigXamUserBindDevice(
    unsigned int controllerId,
    unsigned int context,
    unsigned char category,
    bool disconnect,
    unsigned char* userIndex
) {
    if (g_XamUserBindDetourInstalled) {
        return XamUserBindDeviceDetour.GetOriginal<xam_user_bind_device_callback_func_t>()(
            controllerId, context, category, disconnect, userIndex
        );
    }
    if (XamUserBindDeviceCallback) {
        return XamUserBindDeviceCallback(controllerId, context, category, disconnect, userIndex);
    }
    return -1;
}

static void ReconcileVirtualBindings(void) {
    if (!g_XboxReadyForVirtualBind || !XamUserBindDeviceCallback) {
        return;
    }

    DWORD now = GetTickCount();
    for (uint8_t slotIdx = 0; slotIdx < PICO_XINPUT_NUM_INTERFACES; slotIdx++) {
        bool iface  = g_PicoSlots[slotIdx].interfaceActive;
        bool bt     = g_PicoSlots[slotIdx].btConnected;
        bool vbound = g_PicoSlots[slotIdx].virtualBound;

        if ((!iface || !bt) && vbound) {
            CallOrigXamUserBindDevice(
                PICO_VIRTUAL_BIND_ID_BASE + slotIdx,
                PICO_VIRTUAL_CONTEXT_BASE + slotIdx,
                0,
                true,
                nullptr
            );
            g_PicoSlots[slotIdx].virtualBound = false;
            g_PicoSlots[slotIdx].mappedUser   = 0xFF;
            __lwsync();
        } else if (iface && bt && !vbound) {
            // Si Wgc llegó a enlazar nativamente este slot y envió LED por EP OUT, evitar doble jugador en XAM
            if (g_PicoSlots[slotIdx].wgcUser < PICO_XINPUT_NUM_INTERFACES) {
                g_PicoSlots[slotIdx].mappedUser = g_PicoSlots[slotIdx].wgcUser;
                __lwsync();
                continue;
            }

            DWORD lastTry = g_PicoSlots[slotIdx].lastBindAttemptTick;
            if (lastTry != 0 && (now - lastTry) < 500u) {
                continue;
            }
            g_PicoSlots[slotIdx].lastBindAttemptTick = (now == 0) ? 1u : now;

            unsigned char boundUser = 0xFF;
            CallOrigXamUserBindDevice(
                PICO_VIRTUAL_BIND_ID_BASE + slotIdx,
                PICO_VIRTUAL_CONTEXT_BASE + slotIdx,
                0,
                false,
                &boundUser
            );
            if (boundUser < PICO_XINPUT_NUM_INTERFACES) {
                g_PicoSlots[slotIdx].mappedUser   = boundUser;
                g_PicoSlots[slotIdx].virtualBound = true;
                __lwsync();
                DbgPrint("Pico4XInput | Slot %u vinculado en XAM como User %u\n", slotIdx, (unsigned)boundUser);
            }
        }
    }
}

// Hilo de sistema dedicado para popups HUD y bind virtual en XAM sin tocar Usb: de almacenamiento (ABadAvatar)
static DWORD WINAPI NotificationWorkerThread(LPVOID lpParam) {
    (void)lpParam;

    // Esperar a que ABadAvatar / XAM inicialicen servicios de perfil y entrada sin desmontar Usb:
    Sleep(2000);
    g_XboxReadyForVirtualBind = true;

    // Seguir conciliando binds cada 50 ms mientras esperamos el HUD del Dashboard para notificaciones
    for (int i = 0; i < 50; i++) {
        ReconcileVirtualBindings();
        Sleep(50);
    }

    // Confirmar visualmente en pantalla que el plugin y los parches están activos
    XNotifyQueueUI(0x22, 0xFF, 2ULL, L"Pico4XInputPlugin v1.0.4 activo", NULL);
    DWORD nextNotifyAllowedTick = GetTickCount() + 2200u;

    while (true) {
        ReconcileVirtualBindings();

        if (g_NotifyReadIdx != g_NotifyWriteIdx && (int32_t)(GetTickCount() - nextNotifyAllowedTick) >= 0) {
            LONG r = g_NotifyReadIdx;
            __lwsync();
            XNotifyQueueUI(0x22, 0xFF, 2ULL, g_NotifyQueue[r].text, NULL);
            g_NotifyReadIdx = (r + 1) % MAX_PENDING_NOTIFICATIONS;
            nextNotifyAllowedTick = GetTickCount() + 2500u;
        }

        Sleep(50);
    }
    return 0;
}

static void StartNotificationWorkerThread(void) {
    HANDLE hThread = NULL;
    DWORD threadId = 0;
    ExCreateThread(
        &hThread,
        0,
        &threadId,
        (PVOID)XapiThreadStartup,
        (LPTHREAD_START_ROUTINE)NotificationWorkerThread,
        NULL,
        EX_CREATE_FLAG_SUSPENDED | EX_CREATE_FLAG_SYSTEM | 0x18000424
    );
    if (hThread) {
        XSetThreadProcessor(hThread, 4);
        SetThreadPriority(hThread, THREAD_PRIORITY_NORMAL);
        ResumeThread(hThread);
        CloseHandle(hThread);
    }
}

//-----------------------------------------------------------------------------
// Decodificador de paquete XInput de 20 bytes desde cada interfaz (0..3)
//-----------------------------------------------------------------------------
static const wchar_t* GetControllerKindName(uint8_t kind) {
    switch (kind) {
        case PICO_BT_KIND_XBOX:        return L"Xbox";
        case PICO_BT_KIND_PLAYSTATION: return L"PlayStation";
        case PICO_BT_KIND_NINTENDO:    return L"Nintendo";
        case PICO_BT_KIND_GENERIC:     return L"BT Generico";
        default:                       return L"Bluetooth";
    }
}

static DWORD ResolveUserForPicoSlot(uint8_t slotIdx);

static void SnoopPico20ByteReport(uint8_t slotIdx, const uint8_t* rawBuf) {
    if (!rawBuf || slotIdx >= PICO_XINPUT_NUM_INTERFACES) {
        return;
    }

    const PicoXInputReport20* pkt = (const PicoXInputReport20*)rawBuf;
    if (pkt->report_id != 0x00 || pkt->report_size != 0x14) {
        return;
    }

    PicoXInputSlot& slot = g_PicoSlots[slotIdx];

    // Verificar telemetría opcional enviada por nuestro firmware Bluepad32 en reserved[0..2]
    if (pkt->reserved[0] == PICO_REPORT_MAGIC_BYTE0) {
        bool nowConnected = (pkt->reserved[1] != 0);
        uint8_t kind      = pkt->reserved[2];
        slot.btConnected  = nowConnected;
        slot.btKind       = kind;

        if (nowConnected && !g_PrevBtConnected[slotIdx]) {
            g_PrevBtConnected[slotIdx] = true;
            slot.connectTick = GetTickCount();
            if (slot.connectTick == 0) slot.connectTick = 1;
            wchar_t msg[64];
            swprintf(msg, 64, L"Mando P%u conectado (%ls)", (unsigned)(slotIdx + 1), GetControllerKindName(kind));
            EnqueueHudNotification(msg);
        } else if (!nowConnected && g_PrevBtConnected[slotIdx]) {
            g_PrevBtConnected[slotIdx] = false;
            slot.connectTick = 0;
            wchar_t msg[64];
            swprintf(msg, 64, L"Mando P%u desconectado", (unsigned)(slotIdx + 1));
            EnqueueHudNotification(msg);
        }
    } else {
        // Compatibilidad con paquetes XInput estándar sin telemetría Bluepad32
        if (!slot.btConnected) {
            slot.connectTick = GetTickCount();
            if (slot.connectTick == 0) slot.connectTick = 1;
        }
        slot.btConnected = true;
    }

    XINPUT_GAMEPAD gp = {};
    uint16_t buttons = (uint16_t)pkt->buttons_0 | ((uint16_t)pkt->buttons_1 << 8);

    // Botón Guide (0x04 en buttons_1) -> abrir guía en el jugador asignado en Xbox 360
    if ((pkt->buttons_1 & 0x04) && XamInputSendXenonButtonPress) {
        static DWORD s_lastGuideTick[PICO_XINPUT_NUM_INTERFACES] = {};
        DWORD now = GetTickCount();
        if (now - s_lastGuideTick[slotIdx] >= 1000) {
            s_lastGuideTick[slotIdx] = now;
            XamInputSendXenonButtonPress(ResolveUserForPicoSlot(slotIdx));
        }
    }

    gp.wButtons      = buttons;
    gp.bLeftTrigger  = pkt->lt;
    gp.bRightTrigger = pkt->rt;
    gp.sThumbLX      = bswap16_s(pkt->lx);
    gp.sThumbLY      = bswap16_s(pkt->ly);
    gp.sThumbRX      = bswap16_s(pkt->rx);
    gp.sThumbRY      = bswap16_s(pkt->ry);

    if (memcmp(&slot.gamepadState, &gp, sizeof(XINPUT_GAMEPAD)) != 0) {
        slot.gamepadState = gp;
        __lwsync();
        slot.packetNumber++;
    } else {
        slot.gamepadState = gp;
    }
}

// Callbacks Snoop por cada slot (0..3) al completarse una transferencia Interrupt IN
static int HandleSlotTrbComplete(uint8_t slotIdx, DWORD trbPtr, int32_t status) {
    UsbTrb* trb = (UsbTrb*)trbPtr;
    usbd_trb_callback_t origCb = g_PicoSlots[slotIdx].origTrbCallback;

    if (trb && status == 0 && trb->buffer) {
        SnoopPico20ByteReport(slotIdx, (const uint8_t*)trb->buffer);

        // Si el slot ya está enlazado virtualmente via XamUserBindDeviceCallback, entregar trama neutra a Wgc
        // para seguir sondeando USB sin riesgo de dobles pulsaciones si Wgc hubiera retenido algún canal.
        if (g_PicoSlots[slotIdx].virtualBound && trb->length >= 20) {
            uint8_t* raw = (uint8_t*)trb->buffer;
            if (raw[0] == 0x00 && raw[1] == 0x14) {
                memset(raw + 2, 0, 12);
            }
        }
    }

    if (trb && origCb) {
        trb->callback = (DWORD)origCb;
        return origCb(trbPtr, status);
    }
    return 0;
}

static int PicoTrbCallback0(DWORD trbPtr, int32_t status) { return HandleSlotTrbComplete(0, trbPtr, status); }
static int PicoTrbCallback1(DWORD trbPtr, int32_t status) { return HandleSlotTrbComplete(1, trbPtr, status); }
static int PicoTrbCallback2(DWORD trbPtr, int32_t status) { return HandleSlotTrbComplete(2, trbPtr, status); }
static int PicoTrbCallback3(DWORD trbPtr, int32_t status) { return HandleSlotTrbComplete(3, trbPtr, status); }

static const usbd_trb_callback_t kSlotTrbCallbacks[PICO_XINPUT_NUM_INTERFACES] = {
    PicoTrbCallback0,
    PicoTrbCallback1,
    PicoTrbCallback2,
    PicoTrbCallback3
};

//-----------------------------------------------------------------------------
// Hooks de USBD: Detección exclusiva de Pico W (bcdDevice 0x0490) y coexistencia con mandos cableados 360
//-----------------------------------------------------------------------------
static int CountActiveWiredControllers(void) {
    int wiredCount = 0;
    for (int i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        if (g_WiredSlots[i].active) {
            wiredCount++;
        }
    }
    return wiredCount;
}

static int ResolvePicoSlotForUser(DWORD actualUser) {
    if (actualUser >= PICO_XINPUT_NUM_INTERFACES) {
        return -1;
    }

    // 1. Prioridad absoluta: índice exacto asignado por XAM cuando el slot usa bind virtual
    for (int i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        if (g_PicoSlots[i].interfaceActive &&
            g_PicoSlots[i].btConnected &&
            g_PicoSlots[i].virtualBound &&
            g_PicoSlots[i].mappedUser == actualUser) {
            return i;
        }
    }

    // 2. Si Wgc alcanzó a enlazar un slot antes que el bind virtual (EP OUT LED observado)
    for (int i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        if (g_PicoSlots[i].interfaceActive &&
            g_PicoSlots[i].btConnected &&
            g_PicoSlots[i].wgcUser == actualUser) {
            return i;
        }
    }

    // 3. Fallback determinístico solo si XamUserBindDeviceCallback no está disponible en este kernel
    if (XamUserBindDeviceCallback != nullptr) {
        return -1;
    }

    // Reservar los primeros índices para mandos Xbox 360 cableados reales conectados
    int wiredCount = CountActiveWiredControllers();
    if ((int)actualUser < wiredCount) {
        return -1;
    }

    int targetRank = (int)actualUser - wiredCount;
    int activeRank = 0;
    for (int i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        if (g_PicoSlots[i].interfaceActive) {
            if (activeRank == targetRank) {
                return i;
            }
            activeRank++;
        }
    }
    return -1;
}

static int ResolveConnectedPicoSlot(DWORD dwUserIndex, DWORD dwFlags) {
    DWORD actualUser = dwUserIndex & 0xFF;
    bool anyUser = (actualUser == 0xFF || actualUser == 0xFD || (dwFlags & 0x40000000u) != 0);
    if (anyUser) {
        for (DWORD u = 0; u < PICO_XINPUT_NUM_INTERFACES; u++) {
            int slotIdx = ResolvePicoSlotForUser(u);
            if (slotIdx >= 0 && g_PicoSlots[slotIdx].btConnected) {
                return slotIdx;
            }
        }
        return -1;
    }

    int slotIdx = ResolvePicoSlotForUser(actualUser);
    if (slotIdx >= 0 && g_PicoSlots[slotIdx].btConnected) {
        return slotIdx;
    }
    return -1;
}

static DWORD ResolveUserForPicoSlot(uint8_t slotIdx) {
    if (slotIdx >= PICO_XINPUT_NUM_INTERFACES) {
        return 0;
    }
    if (g_PicoSlots[slotIdx].virtualBound && g_PicoSlots[slotIdx].mappedUser < PICO_XINPUT_NUM_INTERFACES) {
        return g_PicoSlots[slotIdx].mappedUser;
    }
    if (g_PicoSlots[slotIdx].wgcUser < PICO_XINPUT_NUM_INTERFACES) {
        return g_PicoSlots[slotIdx].wgcUser;
    }
    int activeRank = 0;
    for (uint8_t i = 0; i < slotIdx; i++) {
        if (g_PicoSlots[i].interfaceActive) {
            activeRank++;
        }
    }
    int user = CountActiveWiredControllers() + activeRank;
    if (user < 0 || user >= PICO_XINPUT_NUM_INTERFACES) {
        return slotIdx;
    }
    return (DWORD)user;
}

static bool IsPicoWgcContext(unsigned int context) {
    DWORD now = GetTickCount();
    if (g_PicoOpenThreadId != 0 &&
        g_PicoOpenThreadId == GetCurrentThreadId() &&
        (now - g_PicoOpenTick) < 1500u) {
        return true;
    }

    if (context == 0) {
        return false;
    }

    for (uint8_t i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        deviceHandle* h = g_PicoSlots[i].devHandle;
        if (!g_PicoSlots[i].interfaceActive || !h) {
            continue;
        }
        if (context == (unsigned int)(uintptr_t)h) {
            return true;
        }
        if (MmIsAddressValidPtr && MmIsAddressValidPtr((PVOID)h)) {
            DWORD drvCtx = *(DWORD*)h;
            if (drvCtx != 0 && context == (unsigned int)drvCtx) {
                return true;
            }
        }
    }
    return false;
}

static int XamUserBindDeviceHook(
    unsigned int controllerId,
    unsigned int context,
    unsigned char category,
    bool disconnect,
    unsigned char* userIndex
) {
    // Permitir siempre nuestros enlaces virtuales propios (0xB5001000..0xB5001003)
    if (controllerId >= PICO_VIRTUAL_BIND_ID_BASE &&
        controllerId < (PICO_VIRTUAL_BIND_ID_BASE + PICO_XINPUT_NUM_INTERFACES)) {
        return CallOrigXamUserBindDevice(controllerId, context, category, disconnect, userIndex);
    }

    // Si Wgc intenta registrar directamente en XAM una interfaz de la Pico W (bcdDevice 0x0490),
    // dejamos que la llamada retorne éxito para Wgc pero liberamos de inmediato el UserIndex en XAM
    // para impedir duplicados o bloqueos entre slots 1..4 y el enlace virtual determinístico.
    if (!disconnect && IsPicoWgcContext(context)) {
        unsigned char tempUser = 0xFF;
        int res = CallOrigXamUserBindDevice(controllerId, context, category, false, &tempUser);
        if (tempUser < PICO_XINPUT_NUM_INTERFACES) {
            CallOrigXamUserBindDevice(controllerId, context, category, true, nullptr);
        }
        if (userIndex) {
            *userIndex = tempUser;
        }
        return res;
    }

    return CallOrigXamUserBindDevice(controllerId, context, category, disconnect, userIndex);
}

static int UsbdAddDeviceCompleteHook(deviceHandle* handle, int statusCode) {
    bool isPico = false;
    for (uint8_t i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        if (g_PicoSlots[i].devHandle == handle) {
            isPico = true;
            break;
        }
    }

    int res = UsbdAddDeviceCompleteDetour.GetOriginal<usb_add_device_complete_func_t>()(handle, statusCode);
    if (isPico && g_PicoOpenThreadId == GetCurrentThreadId()) {
        g_PicoOpenThreadId = 0;
    }
    return res;
}

static NTSTATUS UsbdOpenEndpointHook(
    deviceHandle* handle,
    int           transfertype,
    int           endpointAddress,
    int           maxPacketLength,
    int           interval,
    DWORD*        pEndpoint
) {
    NTSTATUS status = UsbdOpenEndpointDetour.GetOriginal<usb_open_endpoint_func_t>()(
        handle, transfertype, endpointAddress, maxPacketLength, interval, pEndpoint
    );

    if (!NT_ERROR(status) && handle && pEndpoint && UsbdGetDeviceDescriptor) {
        usb_device_descriptor* devDesc = UsbdGetDeviceDescriptor(handle);
        if (devDesc) {
            uint16_t vid = bswap16(devDesc->idVendor);
            uint16_t pid = bswap16(devDesc->idProduct);
            uint16_t bcd = bswap16(devDesc->bcdDevice);
            uint8_t  epAddr = (uint8_t)(endpointAddress & 0xFF);

            // 2. Detectar conexión USB exclusiva de la Raspberry Pi Pico W (VID 0x045E, PID 0x028E, bcdDevice 0x0490)
            if (vid == PICO_XINPUT_VID && pid == PICO_XINPUT_PID && bcd == PICO_XINPUT_BCD_DEVICE) {
                g_PicoOpenThreadId = GetCurrentThreadId();
                g_PicoOpenTick     = GetTickCount();

                if (!g_NotifiedDeviceConnected) {
                    g_NotifiedDeviceConnected = true;
                    EnqueueHudNotification(L"Dispositivo USB conectado");
                }

                // 3. Detectar apertura de cada Endpoint IN XInput: 0x81, 0x82, 0x83, 0x84
                if (epAddr >= 0x81 && epAddr <= 0x84) {
                    uint8_t slotIdx = (uint8_t)(epAddr - 0x81); // 0, 1, 2, 3

                    PicoXInputSlot& slot = g_PicoSlots[slotIdx];
                    if (slot.devHandle != handle) {
                        slot.epOutHandle = 0;
                    }
                    slot.endpointInAddr      = epAddr;
                    slot.devHandle           = handle;
                    slot.epInHandle          = *pEndpoint;
                    slot.connectTick         = 0;
                    slot.lastBindAttemptTick = 0;
                    slot.origTrbCallback     = nullptr;
                    slot.wgcUser             = 0xFF;
                    if (!slot.virtualBound) {
                        slot.mappedUser = 0xFF;
                    }
                    slot.btConnected     = false;
                    slot.btKind          = PICO_BT_KIND_NONE;
                    slot.packetNumber    = 1;
                    memset(&slot.gamepadState, 0, sizeof(slot.gamepadState));
                    g_PrevBtConnected[slotIdx] = false;
                    slot.interfaceActive = true;

                    g_ActiveInterfacesBitmask |= (1 << slotIdx);

                    DbgPrint("Pico4XInput | Interfaz %u activa (EP IN 0x%02X, handle=0x%08X, mask=0x%X)\n",
                             slotIdx, epAddr, *pEndpoint, g_ActiveInterfacesBitmask);

                    // Al confirmar que las 4 interfaces (0x81, 0x82, 0x83 y 0x84) están activas:
                    if ((g_ActiveInterfacesBitmask & 0x0F) == 0x0F && !g_NotifiedAllFourInterfaces) {
                        g_NotifiedAllFourInterfaces = true;
                        EnqueueHudNotification(L"4 interfaces XInput conectadas");
                    }
                } else if (epAddr >= 0x01 && epAddr <= 0x04) {
                    uint8_t slotIdx = (uint8_t)(epAddr - 0x01); // 0, 1, 2, 3
                    g_PicoSlots[slotIdx].epOutHandle = *pEndpoint;
                    g_PicoSlots[slotIdx].devHandle   = handle;
                }
            }
            // Mando Xbox 360 cableado u oficial (bcdDevice != 0x0490): registrarlo sin modificar sus paquetes
            else if (vid == PICO_XINPUT_VID && pid == PICO_XINPUT_PID && epAddr == 0x81) {
                if (g_PicoOpenThreadId == GetCurrentThreadId()) {
                    g_PicoOpenThreadId = 0;
                }
                for (uint8_t i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
                    if (!g_WiredSlots[i].active || g_WiredSlots[i].devHandle == handle) {
                        g_WiredSlots[i].active     = true;
                        g_WiredSlots[i].devHandle  = handle;
                        g_WiredSlots[i].epInHandle = *pEndpoint;
                        g_WiredSlots[i].mappedUser = 0xFF;
                        break;
                    }
                }
            }
        }
    }

    return status;
}

static uint8_t DecodeXboxLedToUserIndex(uint8_t ledCode) {
    switch (ledCode) {
        case 0x02:
        case 0x06:
            return 0;
        case 0x03:
        case 0x07:
            return 1;
        case 0x04:
        case 0x08:
            return 2;
        case 0x05:
        case 0x09:
            return 3;
        default:
            return 0xFF;
    }
}

static int UsbdQueueAsyncTransferHook(deviceHandle* handle, void* trbVoid) {
    UsbTrb* trb = (UsbTrb*)trbVoid;
    if (trb && trb->endpoint != 0) {
        // Capturar TRBs IN y LEDs OUT de nuestra Pico W sin usar trb->controllerIndex (ID de bus OHCI)
        for (uint8_t i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
            if (!g_PicoSlots[i].interfaceActive || g_PicoSlots[i].devHandle != handle) {
                continue;
            }
            if (g_PicoSlots[i].epInHandle == trb->endpoint) {
                if (trb->callback != 0 && trb->callback != (DWORD)kSlotTrbCallbacks[i]) {
                    g_PicoSlots[i].origTrbCallback = (usbd_trb_callback_t)trb->callback;
                    trb->callback = (DWORD)kSlotTrbCallbacks[i];
                }
                break;
            }
            if (g_PicoSlots[i].epOutHandle != 0 &&
                g_PicoSlots[i].epOutHandle == trb->endpoint &&
                trb->buffer != nullptr &&
                trb->length >= 3) {
                const uint8_t* outBuf = (const uint8_t*)trb->buffer;
                if (outBuf[0] == 0x01 && outBuf[1] == 0x03) {
                    uint8_t u = DecodeXboxLedToUserIndex(outBuf[2]);
                    if (u < PICO_XINPUT_NUM_INTERFACES && !g_PicoSlots[i].virtualBound) {
                        g_PicoSlots[i].wgcUser = u;
                    }
                }
                break;
            }
        }
    }

    return UsbdQueueAsyncTransferDetour.GetOriginal<usb_queue_async_transfer_func_t>()(handle, trbVoid);
}

static NTSTATUS UsbdRemoveDeviceCompleteHook(deviceHandle* handle) {
    bool removedPico = false;
    for (uint8_t i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        if (g_WiredSlots[i].active && g_WiredSlots[i].devHandle == handle) {
            if (g_WiredSlots[i].mappedUser < PICO_XINPUT_NUM_INTERFACES) {
                g_WiredUserMask &= (uint8_t)~(1u << g_WiredSlots[i].mappedUser);
            }
            g_WiredSlots[i].active     = false;
            g_WiredSlots[i].devHandle  = nullptr;
            g_WiredSlots[i].epInHandle = 0;
            g_WiredSlots[i].mappedUser = 0xFF;
        }

        if (g_PicoSlots[i].interfaceActive && g_PicoSlots[i].devHandle == handle) {
            g_PicoSlots[i].interfaceActive     = false;
            g_PicoSlots[i].btConnected         = false;
            g_PicoSlots[i].btKind              = PICO_BT_KIND_NONE;
            g_PicoSlots[i].connectTick         = 0;
            g_PicoSlots[i].lastBindAttemptTick = 0;
            g_PicoSlots[i].wgcUser             = 0xFF;
            if (!g_PicoSlots[i].virtualBound) {
                g_PicoSlots[i].mappedUser      = 0xFF;
            }
            g_PicoSlots[i].devHandle           = nullptr;
            g_PicoSlots[i].epInHandle          = 0;
            g_PicoSlots[i].epOutHandle         = 0;
            g_PicoSlots[i].origTrbCallback     = nullptr;
            g_PrevBtConnected[i]               = false;
            g_ActiveInterfacesBitmask         &= ~(1 << i);
            removedPico = true;
        }
    }

    if (removedPico && g_ActiveInterfacesBitmask == 0) {
        g_NotifiedDeviceConnected   = false;
        g_NotifiedAllFourInterfaces = false;
        EnqueueHudNotification(L"Dispositivo USB desconectado");
    }

    return UsbdRemoveDeviceCompleteDetour.GetOriginal<usb_remove_device_complete_func_t>()(handle);
}

//-----------------------------------------------------------------------------
// 4. Detours en XInputdReadState (Kernel) y XamInput* (Dashboard, Guía, Keystrokes y Juegos)
//-----------------------------------------------------------------------------
static NTSTATUS XInputdReadStateHook(
    DWORD           dwDeviceContext,
    PDWORD          pdwPacketNumber,
    PXINPUT_GAMEPAD pInputData,
    PBOOL           pbUnknown
) {
    if (dwDeviceContext >= PICO_VIRTUAL_CONTEXT_BASE &&
        dwDeviceContext < (PICO_VIRTUAL_CONTEXT_BASE + PICO_XINPUT_NUM_INTERFACES)) {
        uint8_t slotIdx = (uint8_t)(dwDeviceContext - PICO_VIRTUAL_CONTEXT_BASE);
        if (g_PicoSlots[slotIdx].interfaceActive && g_PicoSlots[slotIdx].btConnected) {
            DWORD pktNum = g_PicoSlots[slotIdx].packetNumber;
            __lwsync();
            if (pdwPacketNumber) {
                *pdwPacketNumber = pktNum;
            }
            if (pInputData) {
                *pInputData = g_PicoSlots[slotIdx].gamepadState;
            }
            if (pbUnknown) {
                *pbUnknown = FALSE;
            }
            return 0; // STATUS_SUCCESS
        }
        if (pbUnknown) {
            *pbUnknown = FALSE;
        }
        return (NTSTATUS)0xC000009D; // STATUS_DEVICE_NOT_CONNECTED
    }

    return XInputdReadStateDetour.GetOriginal<xinputd_read_state_func_t>()(
        dwDeviceContext, pdwPacketNumber, pInputData, pbUnknown
    );
}

static DWORD XamInputGetStateHook(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_STATE pState) {
    DWORD origStatus = XamInputGetStateDetour.GetOriginal<decltype(&XamInputGetStateHook)>()(
        dwUserIndex, dwFlags, pState
    );

    DWORD actualUser = dwUserIndex & 0xFF;
    bool anyUser = (actualUser == 0xFF || actualUser == 0xFD || (dwFlags & 0x40000000u) != 0);
    if (anyUser && origStatus == ERROR_SUCCESS) {
        return origStatus;
    }

    int slotIdx = ResolveConnectedPicoSlot(dwUserIndex, dwFlags);
    if (slotIdx >= 0) {
        if (!pState) {
            return ERROR_BAD_ARGUMENTS;
        }
        DWORD pktNum = g_PicoSlots[slotIdx].packetNumber;
        __lwsync();
        pState->dwPacketNumber = pktNum;
        pState->Gamepad        = g_PicoSlots[slotIdx].gamepadState;
        return ERROR_SUCCESS;
    }

    return origStatus;
}

static DWORD XamInputGetCapabilitiesExHook(
    DWORD unk,
    DWORD dwUserIndex,
    DWORD dwFlags,
    PXINPUT_CAPABILITIES_EX pCapabilities
) {
    DWORD origStatus = XamInputGetCapabilitiesDetour.GetOriginal<decltype(&XamInputGetCapabilitiesExHook)>()(
        unk, dwUserIndex, dwFlags, pCapabilities
    );

    DWORD actualUser = dwUserIndex & 0xFF;
    bool anyUser = (actualUser == 0xFF || actualUser == 0xFD || (dwFlags & 0x40000000u) != 0);
    if (anyUser && origStatus == ERROR_SUCCESS) {
        return origStatus;
    }

    int slotIdx = ResolveConnectedPicoSlot(dwUserIndex, dwFlags);
    if (slotIdx >= 0) {
        if (!pCapabilities) {
            return ERROR_BAD_ARGUMENTS;
        }

        memset(pCapabilities, 0, sizeof(XINPUT_CAPABILITIES_EX));
        pCapabilities->Type    = XINPUT_DEVTYPE_GAMEPAD;
        pCapabilities->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
        pCapabilities->Flags   = 0;

        pCapabilities->Gamepad.wButtons      = 0xF3FF;
        pCapabilities->Gamepad.bLeftTrigger  = 0xFF;
        pCapabilities->Gamepad.bRightTrigger = 0xFF;
        pCapabilities->Gamepad.sThumbLX      = (SHORT)0xFFFF;
        pCapabilities->Gamepad.sThumbLY      = (SHORT)0xFFFF;
        pCapabilities->Gamepad.sThumbRX      = (SHORT)0xFFFF;
        pCapabilities->Gamepad.sThumbRY      = (SHORT)0xFFFF;

        pCapabilities->Vibration.wLeftMotorSpeed  = 0xFFFF;
        pCapabilities->Vibration.wRightMotorSpeed = 0xFFFF;
        return ERROR_SUCCESS;
    }

    return origStatus;
}

static DWORD XamInputSetStateHook(
    DWORD dwUserIndex,
    DWORD dwFlags,
    PXINPUT_STATE pInputState,
    BYTE bAmplitude,
    BYTE bFrequency,
    BYTE bOffset
) {
    DWORD origStatus = XamInputSetStateDetour.GetOriginal<decltype(&XamInputSetStateHook)>()(
        dwUserIndex, dwFlags, pInputState, bAmplitude, bFrequency, bOffset
    );

    if (origStatus != ERROR_SUCCESS &&
        ResolveConnectedPicoSlot(dwUserIndex, dwFlags) >= 0) {
        return ERROR_SUCCESS;
    }

    return origStatus;
}

//-----------------------------------------------------------------------------
// 1. Parche de UsbdIsDeviceAuthenticated y WgcAddDevice en Memoria
//-----------------------------------------------------------------------------
static void ApplyUsbdSecPatch(void) {
    HANDLE hKernel = NULL;
    PDWORD pdwUsbdAuthFunction = NULL;
    g_IsDevkit = (*(uint32_t*)(0x8010D334) == 0x00000000);

    if (XboxKrnlVersion->Build >= 13604) {
        XexGetModuleHandle("xboxkrnl.exe", &hKernel);
        XexGetProcedureAddress(hKernel, 745, &pdwUsbdAuthFunction);
    } else if (XboxKrnlVersion->Build == 9199) {
        pdwUsbdAuthFunction = (PDWORD)USBDISDEVICEAUTHENTICATED_9199;
    } else if (XboxKrnlVersion->Build == 7258) {
        pdwUsbdAuthFunction = (PDWORD)USBDISDEVICEAUTHENTICATED_7258;
    } else if (XboxKrnlVersion->Build == 6717) {
        pdwUsbdAuthFunction = (PDWORD)USBDISDEVICEAUTHENTICATED_6717;
    } else if (XboxKrnlVersion->Build == 1888) {
        pdwUsbdAuthFunction = (PDWORD)USBDISDEVICEAUTHENTICATED_1888;
    }

    if (pdwUsbdAuthFunction != NULL) {
        pdwUsbdAuthFunction[0] = LI(3, 1);
        pdwUsbdAuthFunction[1] = BLR;
        FlushCodeCachePPC(pdwUsbdAuthFunction, 8);
    }

    if (g_IsDevkit && XboxKrnlVersion->Build >= 17489) {
        POKE_B(WGCADDDEVICE_INST_17489_DEV, WGCADDDEVICE_INST_17489_DEV + 0x10);
        POKE_NOP(WGCBINDTOUSER_INST_17489_DEV);
        FlushCodeCachePPC((void*)WGCADDDEVICE_INST_17489_DEV, 16);
        FlushCodeCachePPC((void*)WGCBINDTOUSER_INST_17489_DEV, 8);
    } else if (XboxKrnlVersion->Build == 17559) {
        POKE_B(WGCADDDEVICE_INST_17559, WGCADDDEVICE_INST_17559 + 0x10);
        FlushCodeCachePPC((void*)WGCADDDEVICE_INST_17559, 16);
    } else if (XboxKrnlVersion->Build == 15574) {
        POKE_B(WGCADDDEVICE_INST_15574, WGCADDDEVICE_INST_15574 + 0x10);
        FlushCodeCachePPC((void*)WGCADDDEVICE_INST_15574, 16);
    } else if (XboxKrnlVersion->Build == 13604) {
        POKE_B(WGCADDDEVICE_INST_13604, WGCADDDEVICE_INST_13604 + 0x10);
        FlushCodeCachePPC((void*)WGCADDDEVICE_INST_13604, 16);
    }
}

//-----------------------------------------------------------------------------
// Instalación de Hooks USBD, XamInput y Parche de Notificaciones XAM
//-----------------------------------------------------------------------------
static bool InitKernelAndXamHooks(void) {
    HANDLE hKernel = NULL;
    HANDLE hXam    = NULL;

    XexGetModuleHandle("xboxkrnl.exe", &hKernel);
    XexGetModuleHandle("xam.xex", &hXam);

    if (!hKernel || !hXam) {
        return false;
    }

    // Exportaciones de xboxkrnl.exe
    XexGetProcedureAddress(hKernel, 102, &KeGetCurrentProcessTypePtr);
    XexGetProcedureAddress(hKernel, 154, &KeSetCurrentProcessTypePtr);
    XexGetProcedureAddress(hKernel, 191, &MmIsAddressValidPtr);
    XexGetProcedureAddress(hKernel, 486, &XInputdReadStatePtr);
    XexGetProcedureAddress(hKernel, 740, &UsbdAddDeviceCompleteOrigPtr);
    XexGetProcedureAddress(hKernel, 747, &UsbdOpenEndpointOrigPtr);
    XexGetProcedureAddress(hKernel, 748, &UsbdQueueAsyncTransferOrigPtr);
    XexGetProcedureAddress(hKernel, 751, &UsbdRemoveDeviceCompletePtr);
    XexGetProcedureAddress(hKernel, 759, &UsbdGetDeviceDescriptor);

    // Exportaciones de xam.xex
    XexGetProcedureAddress(hXam, 401,  &XamInputGetStatePtr);
    XexGetProcedureAddress(hXam, 402,  &XamInputSetStatePtr);
    XexGetProcedureAddress(hXam, 685,  &XamInputGetCapabilitiesExPtr);
    XexGetProcedureAddress(hXam, 1183, &NotificationPatchPtr);
    XexGetProcedureAddress(hXam, 1286, &XamInputSendXenonButtonPress);

    // Resolver XamUserBindDeviceCallback verificando firma exacta de instrucciones PPC:
    // Retail 17559: 0x816D9060 | Devkit >= 17489: 0x817A34B8 (fuente: hiddriver360)
    if (!g_IsDevkit && XboxKrnlVersion->Build == 17559) {
        const DWORD* bindInsns = (const DWORD*)0x816D9060;
        if (bindInsns[0] == 0x7C8B2378u &&
            bindInsns[1] == 0x7CA42B78u &&
            bindInsns[2] == 0x54CA063Fu) {
            XamUserBindDeviceCallback = (xam_user_bind_device_callback_func_t)0x816D9060;
        }
    } else if (g_IsDevkit && XboxKrnlVersion->Build >= 17489) {
        const DWORD* bindInsns = (const DWORD*)0x817A34B8;
        if (bindInsns[0] == 0x7C8B2378u &&
            bindInsns[1] == 0x7CA42B78u &&
            bindInsns[2] == 0x54CA063Fu) {
            XamUserBindDeviceCallback = (xam_user_bind_device_callback_func_t)0x817A34B8;
        }
    }

    if (XamUserBindDeviceCallback) {
        const DWORD* bindInsns = (const DWORD*)XamUserBindDeviceCallback;
        if ((bindInsns[3] & 0xFC000000u) != 0x4C000000u) {
            XamUserBindDeviceDetour = Detour((void*)XamUserBindDeviceCallback, (void*)XamUserBindDeviceHook);
            g_XamUserBindDetourInstalled = XamUserBindDeviceDetour.Install();
            FlushCodeCachePPC((void*)XamUserBindDeviceCallback, 32);
        }
    }

    // Habilitar tipo de notificación personalizado y duración en XAM (igual que hiddriver360)
    if (g_IsDevkit) {
        *(uint16_t*)0x8176A7C6 = 80;
        *(uint16_t*)0x8176A7CA = 1500;
    } else {
        *(uint16_t*)0x816AB7A6 = 80;
        *(uint16_t*)0x816AB7AA = 1500;
    }

    // Desbloquear XNotifyQueueUI desde plugins en segundo plano sin necesitar JRPC2
    if (NotificationPatchPtr && *(short*)((uintptr_t)NotificationPatchPtr + 48) == 0x409A) {
        *(short*)((uintptr_t)NotificationPatchPtr + 48) = 0x4800;
        FlushCodeCachePPC((void*)((uintptr_t)NotificationPatchPtr + 48), 8);
    }

    // Instalar Detours en USBD para interceptar las 4 interfaces XInput (0x81..0x84) antes de re-enumerar USB
    if (UsbdOpenEndpointOrigPtr) {
        UsbdOpenEndpointDetour = Detour((void*)UsbdOpenEndpointOrigPtr, (void*)UsbdOpenEndpointHook);
        UsbdOpenEndpointDetour.Install();
        FlushCodeCachePPC((void*)UsbdOpenEndpointOrigPtr, 32);
    }

    if (UsbdQueueAsyncTransferOrigPtr) {
        UsbdQueueAsyncTransferDetour = Detour((void*)UsbdQueueAsyncTransferOrigPtr, (void*)UsbdQueueAsyncTransferHook);
        UsbdQueueAsyncTransferDetour.Install();
        FlushCodeCachePPC((void*)UsbdQueueAsyncTransferOrigPtr, 32);
    }

    if (UsbdAddDeviceCompleteOrigPtr) {
        UsbdAddDeviceCompleteDetour = Detour((void*)UsbdAddDeviceCompleteOrigPtr, (void*)UsbdAddDeviceCompleteHook);
        UsbdAddDeviceCompleteDetour.Install();
        FlushCodeCachePPC((void*)UsbdAddDeviceCompleteOrigPtr, 32);
    }

    if (UsbdRemoveDeviceCompletePtr) {
        UsbdRemoveDeviceCompleteDetour = Detour((void*)UsbdRemoveDeviceCompletePtr, (void*)UsbdRemoveDeviceCompleteHook);
        UsbdRemoveDeviceCompleteDetour.Install();
        FlushCodeCachePPC((void*)UsbdRemoveDeviceCompletePtr, 32);
    }

    // Instalar Detour en XInputdReadState (Dashboard, Guía, Keystrokes y núcleo XInput)
    if (XInputdReadStatePtr) {
        XInputdReadStateDetour = Detour(XInputdReadStatePtr, (void*)XInputdReadStateHook);
        XInputdReadStateDetour.Install();
        FlushCodeCachePPC(XInputdReadStatePtr, 32);
    }

    // Instalar Detours en XamInputGetState y XamInputGetCapabilitiesEx
    if (XamInputGetStatePtr) {
        XamInputGetStateDetour = Detour(XamInputGetStatePtr, (void*)XamInputGetStateHook);
        XamInputGetStateDetour.Install();
        FlushCodeCachePPC(XamInputGetStatePtr, 32);
    }

    if (XamInputGetCapabilitiesExPtr) {
        XamInputGetCapabilitiesDetour = Detour(XamInputGetCapabilitiesExPtr, (void*)XamInputGetCapabilitiesExHook);
        XamInputGetCapabilitiesDetour.Install();
        FlushCodeCachePPC(XamInputGetCapabilitiesExPtr, 32);
    }

    if (XamInputSetStatePtr) {
        XamInputSetStateDetour = Detour(XamInputSetStatePtr, (void*)XamInputSetStateHook);
        XamInputSetStateDetour.Install();
        FlushCodeCachePPC(XamInputSetStatePtr, 32);
    }

    // Inicializar estado de slots antes de iniciar el hilo HUD (sin reiniciar UsbdPowerDownNotification para no congelar ABadAvatar)
    for (uint8_t i = 0; i < PICO_XINPUT_NUM_INTERFACES; i++) {
        g_PicoSlots[i].mappedUser  = 0xFF;
        g_PicoSlots[i].wgcUser     = 0xFF;
        g_WiredSlots[i].mappedUser = 0xFF;
    }

    // Iniciar el hilo de sistema encargado únicamente de las notificaciones HUD
    StartNotificationWorkerThread();

    return true;
}

//-----------------------------------------------------------------------------
// Punto de entrada del Plugin XEX (DllMain)
//-----------------------------------------------------------------------------
BOOL APIENTRY DllMain(HANDLE hInstDLL, DWORD dwReason, LPVOID lpReserved) {
    (void)lpReserved;

    if (dwReason == DLL_PROCESS_ATTACH) {
        ApplyUsbdSecPatch();
        InitKernelAndXamHooks();

        if (hInstDLL) {
            ((LDR_DATA_TABLE_ENTRY*)hInstDLL)->LoadCount = 1;
        }
        return TRUE;
    }

    return TRUE;
}
