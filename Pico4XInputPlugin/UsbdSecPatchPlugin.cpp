//=============================================================================
// UsbdSecPatchPlugin.cpp (Pico W 4-Player HID-to-XAM Hub Plugin for Xbox 360)
// Basado en:
//   - EinTim23/hiddriver360 (HidAddDevice/HidRemoveDevice, XInputdReadState,
//     XamUserBindDeviceCallback, XamInputGetCapabilitiesEx & Detours PowerPC)
//   - InvoxiPlayGames/UsbdSecPatch (UsbdIsDeviceAuthenticated & WgcAddDevice)
// Target: Xbox 360 (PowerPC / XDK 21256.3 / Retail 17559 + ABadAvatar & Devkit 17489)
//=============================================================================

#include <xtl.h>
#include <ppcintrinsics.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include "ppcasm.h"
#include "Detours.h"
#include "usb.h"
#include "UnifiedRouter.h"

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
// Direcciones de parche UsbdSecPatch (conservado para mandos cableados extra)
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

//-----------------------------------------------------------------------------
// Identificadores USB del Hub HID 4P en Raspberry Pi Pico W (cero Wgc)
//-----------------------------------------------------------------------------
#define PICO_HUB_USB_VID                   0x1209
#define PICO_HUB_USB_PID                   0x3604
#define SONY_USB_VID                       0x054C
#define SONY_DS3_USB_PID                   0x0268
#define SONY_PS3NAV_USB_PID                0x042F
#define PICO_NUM_SLOTS                     4

#define PICO_HUB_MAGIC0                    0xB3
#define PICO_HUB_MAGIC1                    0x34 // '4'
#define PICO_HUB_OUT_MAGIC1                0x4F // 'O'

#define PICO_HUB_OUT_CMD_LED               0x01
#define PICO_HUB_OUT_CMD_RUMBLE            0x02

// IDs y Contextos verificados de hiddriver360 para XamUserBindDeviceCallback / XInputdReadState
#define PICO_VIRTUAL_BIND_ID_BASE          0xA7553952u
#define PICO_VIRTUAL_CONTEXT_BASE          0x10000005u

#define PICO_BT_KIND_NONE                  0
#define PICO_BT_KIND_XBOX                  1
#define PICO_BT_KIND_PLAYSTATION           2
#define PICO_BT_KIND_NINTENDO              3
#define PICO_BT_KIND_GENERIC               4

#define USB_ENDPOINT_TYPE_CONTROL          0x00
#define USB_ENDPOINT_TYPE_ISOCHRONOUS      0x01
#define USB_ENDPOINT_TYPE_BULK             0x02
#define USB_ENDPOINT_TYPE_INTERRUPT        0x03
#define USB_DIRECTION_IN                   1
#define USB_DIRECTION_OUT                  0

// Constantes de hilos del Kernel de Xbox 360
#define EX_CREATE_FLAG_SUSPENDED           0x00000001
#define EX_CREATE_FLAG_SYSTEM              0x00000002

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
// Estructuras USBD / HID Driver Extension (idénticas a xboxkrnl / hiddriver360)
//-----------------------------------------------------------------------------
struct PicoControllerExtension;

struct deviceHandle {
    PicoControllerExtension* driver;
};

struct UsbTrb {
    DWORD endpoint;        // 0x00
    DWORD callback;        // 0x04
    DWORD savedEndpoint;   // 0x08
    BYTE  padding[4];      // 0x0C
    BYTE  flags;           // 0x10
    BYTE  controllerIndex; // 0x11
    BYTE  pad2;            // 0x12
    BYTE  endpointIndex;   // 0x13
    void* buffer;          // 0x14
    DWORD length;          // 0x18
};
C_ASSERT(sizeof(UsbTrb) == 0x1C);

struct UsbPacket {
    BYTE  bmRequestType;
    BYTE  bRequest;
    WORD  wValue;
    WORD  wIndex;
    WORD  wLength;
};
C_ASSERT(sizeof(UsbPacket) == 0x08);

struct UsbControlTrb {
    UsbTrb    trb;         // 0x00..0x1B
    BYTE      pad[4];      // 0x1C..0x1F
    UsbPacket packet;      // 0x20..0x27
};
C_ASSERT(sizeof(UsbControlTrb) == 0x28);

#pragma pack(push, 2)
struct PicoControllerExtension {
    deviceHandle* deviceHandle;        // 0x00 (4 bytes)
    UsbTrb        interruptTrb;        // 0x04 (28 bytes - EP IN 0x81 64B)
    BYTE          interfaceNumber;     // 0x20
    BYTE          gap20[3];            // 0x21..0x23
    UsbControlTrb controlTrb;          // 0x24 (40 bytes - EP0 SET_CONFIGURATION)
    BYTE          gap4C[4];            // 0x4C..0x4F
    DWORD         cleanupHandler;      // 0x50
    BYTE          gap54[24];           // 0x54..0x6B
    DWORD         queue;               // 0x6C
    BYTE          alwaysOne;           // 0x70
    BYTE          alwaysOneTwo;        // 0x71
    BYTE          unknownFlag;         // 0x72
    BYTE          alwaysZero;          // 0x73
    volatile BYTE cleanupDone;         // 0x74
    BYTE          initTransferPending; // 0x75
    BYTE          alwaysZeroTwo;       // 0x76
    BYTE          deviceType;          // 0x77
    BYTE          alwaysZeroThree;     // 0x78
    BYTE          alwaysZeroFour;      // 0x79
    BYTE          pad7A[2];            // 0x7A..0x7B

    // Extensión propia para salida asíncrona EP OUT 0x01, autodiagnóstico OHCI y buffers alineados
    UsbTrb        interruptOutTrb;
    volatile bool epOutOpen;
    volatile bool epOutBusy;
    volatile bool inTransferArmed;
    volatile BYTE ps3PairStage;
    volatile DWORD lastInCompleteTick;
    DWORD          lastInRearmTick;
    DWORD          lastOutSubmitTick;
    UsbTrb         closeReq[2];
    volatile LONG  closePending;
    DWORD          cleanupReadyTick;
    __declspec(align(16)) uint8_t inBuffer[64];
    __declspec(align(16)) uint8_t outBuffer[32];
};
#pragma pack(pop)

C_ASSERT(offsetof(PicoControllerExtension, interruptTrb) == 4);
C_ASSERT(offsetof(PicoControllerExtension, controlTrb) == 36);
C_ASSERT(offsetof(PicoControllerExtension, cleanupDone) == 0x74);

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

//-----------------------------------------------------------------------------
// Protocolo binario de 64 bytes (Pico W -> Xbox 360) y 8 bytes (Xbox 360 -> Pico W)
//-----------------------------------------------------------------------------
#pragma pack(push, 1)
struct PicoSlotState14 {
    uint8_t  buttons_0; // DPAD, Start, Back, L3, R3
    uint8_t  buttons_1; // LB, RB, Guide(0x04), A, B, X, Y
    uint8_t  lt;
    uint8_t  rt;
    int16_t  lx;        // LE
    int16_t  ly;        // LE
    int16_t  rx;        // LE
    int16_t  ry;        // LE
    uint8_t  bt_kind;
    uint8_t  seq;
};
C_ASSERT(sizeof(PicoSlotState14) == 14);

struct PicoHubReport64 {
    uint8_t         magic0;          // 0xB3
    uint8_t         magic1;          // 0x34 ('4')
    uint8_t         connected_mask;  // bit 0..3 -> Slots 1..4
    uint8_t         reserved_hdr;
    PicoSlotState14 slots[PICO_NUM_SLOTS];
    uint8_t         reserved_tail[4];
};
C_ASSERT(sizeof(PicoHubReport64) == 64);

struct PicoHubOutCmd8 {
    uint8_t magic0;      // 0xB3
    uint8_t magic1;      // 0x4F ('O')
    uint8_t slot_idx;    // 0..3
    uint8_t cmd_type;    // 0x01=LED jugador Xbox, 0x02=Rumble
    uint8_t arg0;
    uint8_t arg1;
    uint8_t reserved[2];
};
C_ASSERT(sizeof(PicoHubOutCmd8) == 8);
#pragma pack(pop)

//-----------------------------------------------------------------------------
// Estado global de los 4 slots Bluetooth y pool estático USBD (cero heap leaks)
//-----------------------------------------------------------------------------
#define PICO_EXT_POOL_SIZE      8
#define PICO_PS3_PAIR_POOL_SIZE 4

struct PicoVirtualSlot {
    volatile bool     btConnected;
    volatile bool     virtualBound;
    bool              lookupSupported;
    uint8_t           lostBindStrikes;
    volatile uint8_t  btKind;
    volatile uint8_t  mappedUser;          // 0..3 asignado por XamUserBindDeviceCallback, o 0xFF
    volatile uint8_t  lastKnownUser;       // Último usuario válido (respaldo instantáneo durante re-bind de xbGuard)
    DWORD             lastBindAttemptTick;
    DWORD             lastLookupCheckTick;
    volatile DWORD    lastKernelReadTick;
    volatile bool     ledSyncPending;
    volatile bool     rumbleDirty;
    volatile uint8_t  wantRumbleStrong;
    volatile uint8_t  wantRumbleWeak;
    DWORD             lastRumbleSendTick;
    bool              prevGuidePressed;
    DWORD             lastGuideTick;
    volatile DWORD    packetNumber;
    XINPUT_GAMEPAD    gamepadState;
} __declspec(align(4));

static PicoControllerExtension  g_PicoExtPool[PICO_EXT_POOL_SIZE]      = {};
static volatile uint32_t        g_NextExtIdx                           = 0;
static PicoControllerExtension* g_ActivePicoExt                        = nullptr;
static volatile bool            g_PicoUsbActive                        = false;
static volatile DWORD           g_LastXamInputPollTick                 = 0;

static PicoControllerExtension  g_Ps3PairPool[PICO_PS3_PAIR_POOL_SIZE] = {};
static volatile uint32_t        g_NextPs3PairIdx                       = 0;
static uint8_t                  g_PicoBtMacHalf0[3]                    = {};
static uint8_t                  g_PicoBtMacHalf1[3]                    = {};
static bool                     g_HasMacHalf0                          = false;
static bool                     g_HasMacHalf1                          = false;
static uint8_t                  g_PicoBtMac[6]                         = {};
static volatile bool            g_PicoBtMacValid                       = false;

static PicoVirtualSlot          g_PicoSlots[PICO_NUM_SLOTS]      = {};
static volatile bool            g_PrevBtConnected[PICO_NUM_SLOTS] = {};
static volatile bool            g_NotifiedDeviceConnected        = false;
static volatile bool            g_NotifiedHubReady               = false;

//-----------------------------------------------------------------------------
// Cola sin bloqueos para Notificaciones HUD XNotifyQueueUI
//-----------------------------------------------------------------------------
#define MAX_PENDING_NOTIFICATIONS 16

struct PendingNotifyItem {
    wchar_t text[64];
};

static PendingNotifyItem g_NotifyQueue[MAX_PENDING_NOTIFICATIONS] = {};
static volatile LONG     g_NotifyWriteIdx = 0;
static volatile LONG     g_NotifyReadIdx  = 0;

static void EnqueueHudNotification(const wchar_t* msg) {
    if (!msg) return;
    LONG w = g_NotifyWriteIdx;
    LONG nextW = (w + 1) % MAX_PENDING_NOTIFICATIONS;
    if (nextW == g_NotifyReadIdx) {
        return;
    }
    wcsncpy(g_NotifyQueue[w].text, msg, 63);
    g_NotifyQueue[w].text[63] = L'\0';
    __lwsync();
    g_NotifyWriteIdx = nextW;
}

//-----------------------------------------------------------------------------
// Punteros a Funciones del Kernel y XAM
//-----------------------------------------------------------------------------
typedef usb_device_descriptor*    (*usb_device_descriptor_func_t)(deviceHandle* handle);
typedef usb_interface_descriptor* (*usb_interface_descriptor_func_t)(deviceHandle* handle);
typedef usb_endpoint_descriptor*  (*usb_endpoint_descriptor_func_t)(deviceHandle* handle, int index, int transfertype, int direction);
typedef int                       (*usb_add_device_complete_func_t)(deviceHandle* handle, int statusCode);
typedef NTSTATUS                  (*usb_open_default_endpoint_func_t)(deviceHandle* handle, DWORD* pEndpoint);
typedef NTSTATUS                  (*usb_open_endpoint_func_t)(deviceHandle* handle, int transfertype, int endpointAddress, int maxPacketLength, int interval, DWORD* pEndpoint);
typedef int                       (*usb_queue_async_transfer_func_t)(deviceHandle* handle, void* trb);
typedef int                       (*usb_queue_close_endpoint_func_t)(deviceHandle* handle, UsbTrb* trb);
typedef int                       (*usb_close_default_endpoint_func_t)(deviceHandle* handle, DWORD* pEndpoint);
typedef NTSTATUS                  (*usb_reset_device_func_t)(void* handle);
typedef void*                     (*usb_get_root_hub_node_func_t)(DWORD controllerIndex);
typedef void*                     (*usb_get_port_node_func_t)(void* hubNode, DWORD portIndex);
typedef NTSTATUS                  (NTAPI *xex_get_module_handle_func_t)(PSZ moduleName, PHANDLE hand);
typedef NTSTATUS                  (NTAPI *xex_get_procedure_address_func_t)(HANDLE hand, DWORD dwOrdinal, PVOID pvAddress);
typedef int                       (*hid_add_device_func_t)(deviceHandle* handle);
typedef int                       (*hid_remove_device_func_t)(deviceHandle* handle);
typedef DWORD                     (*xam_input_send_xenon_button_press_func_t)(DWORD dwUserIndex);
typedef NTSTATUS                  (*xinputd_read_state_func_t)(DWORD DeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pbUnknown);
typedef int                       (*xam_user_bind_device_callback_func_t)(unsigned int controllerId, unsigned int context, unsigned char category, bool disconnect, unsigned char* userIndex);
typedef NTSTATUS                  (NTAPI *xam_user_lookup_device_func_t)(DWORD dwDeviceContext, DWORD dwCategory, PDWORD pdwUserIndex);

static usb_device_descriptor_func_t             UsbdGetDeviceDescriptor      = nullptr;
static usb_interface_descriptor_func_t          UsbdGetInterfaceDescriptor   = nullptr;
static usb_endpoint_descriptor_func_t           UsbdGetEndpointDescriptor    = nullptr;
static usb_add_device_complete_func_t           UsbdAddDeviceComplete        = nullptr;
static usb_open_default_endpoint_func_t         UsbdOpenDefaultEndpoint      = nullptr;
static usb_open_endpoint_func_t                 UsbdOpenEndpoint             = nullptr;
static usb_queue_async_transfer_func_t          UsbdQueueAsyncTransfer       = nullptr;
static usb_queue_close_endpoint_func_t          UsbdQueueCloseEndpoint        = nullptr;
static usb_close_default_endpoint_func_t        UsbdQueueCloseDefaultEndpoint = nullptr;
static usb_reset_device_func_t                  UsbdResetDevice               = nullptr;
static usb_get_root_hub_node_func_t             UsbdGetRootHubDeviceNode      = nullptr;
static usb_get_port_node_func_t                 UsbdGetPortDeviceNode         = nullptr;
static void*                                    XexGetModuleHandlePtr         = nullptr;
static void*                                    XexGetProcedureAddressPtr     = nullptr;
static HANDLE                                   g_UnifiedModuleHandle         = nullptr;
static xam_input_send_xenon_button_press_func_t g_pfnXamInputSendXenonButtonPress = nullptr;

extern "C" VOID XamInputSendXenonButtonPress(DWORD dwUserIndex) {
    if (g_pfnXamInputSendXenonButtonPress) {
        g_pfnXamInputSendXenonButtonPress(dwUserIndex);
    }
}
static xam_user_bind_device_callback_func_t     XamUserBindDeviceCallback    = nullptr;
static xam_user_lookup_device_func_t            XamUserLookupDevice          = nullptr;

static void* HidAddDeviceTargetPtr         = nullptr;
static void* HidRemoveDeviceTargetPtr      = nullptr;
static void* XInputdReadStatePtr           = nullptr;
static void* XamInputGetStatePtr           = nullptr;
static void* XamInputGetCapabilitiesExPtr  = nullptr;
static void* XamInputSetStatePtr           = nullptr;
static void* NotificationPatchPtr          = nullptr;

static bool          g_IsDevkit                = false;
static volatile bool g_XboxReadyForVirtualBind = false;
static volatile bool g_notifyUiSafe            = false;
static UnifiedReentGuardTable g_ReentRead      = {};
static UnifiedReentGuardTable g_ReentGetState  = {};
static UnifiedReentGuardTable g_ReentGetCaps   = {};
static UnifiedReentGuardTable g_ReentSetState  = {};

// Instancias de Detours PowerPC
static Detour HidAddDeviceDetour;
static Detour HidRemoveDeviceDetour;
static Detour XInputdReadStateDetour;
static Detour XamInputGetStateDetour;
static Detour XamInputGetCapabilitiesDetour;
static Detour XamInputSetStateDetour;
static Detour XexGetModuleHandleDetour;
static Detour XexGetProcedureAddressDetour;

//-----------------------------------------------------------------------------
// Utilidades de Caché de Instrucciones PowerPC y Endianness
//-----------------------------------------------------------------------------
static void FlushCodeCachePPC(void* addr, uint32_t len) {
    Unified_FlushPowerPCCache(addr, len);
    KeSweepIcacheRange(addr, len);
}

static inline uint16_t bswap16(uint16_t val) {
    return (uint16_t)((val >> 8) | (val << 8));
}

static inline int16_t bswap16_s(int16_t val) {
    uint16_t u = (uint16_t)val;
    return (int16_t)((u >> 8) | (u << 8));
}

static const wchar_t* GetControllerKindName(uint8_t kind) {
    switch (kind) {
        case PICO_BT_KIND_XBOX:        return L"Xbox";
        case PICO_BT_KIND_PLAYSTATION: return L"PlayStation";
        case PICO_BT_KIND_NINTENDO:    return L"Nintendo";
        case PICO_BT_KIND_GENERIC:     return L"BT Generico";
        default:                       return L"Bluetooth";
    }
}

//-----------------------------------------------------------------------------
// Envío asíncrono de comandos EP OUT 0x01 (LED de jugador Xbox + Rumble)
//-----------------------------------------------------------------------------
static int32_t OnPicoInterruptOutComplete(DWORD trbPtr, int32_t status) {
    (void)status;
    if (!trbPtr) {
        return 0;
    }
    PicoControllerExtension* ext = (PicoControllerExtension*)((BYTE*)(uintptr_t)trbPtr - offsetof(PicoControllerExtension, interruptOutTrb));
    ext->epOutBusy = false;
    __lwsync();
    return 0;
}

static bool TrySendPicoOutCommand(uint8_t slotIdx, uint8_t cmdType, uint8_t arg0, uint8_t arg1) {
    PicoControllerExtension* ext = g_ActivePicoExt;
    if (!g_PicoUsbActive || !ext || !ext->deviceHandle || ext->cleanupDone || !ext->epOutOpen) {
        return false;
    }

    DWORD now = GetTickCount();
    if (ext->epOutBusy) {
        if ((now - ext->lastOutSubmitTick) < 250u) {
            return false;
        }
        // Liberar bandera si una transferencia OUT previa quedó inconclusa durante una pausa de xbGuard
        ext->epOutBusy = false;
    }

    ext->epOutBusy         = true;
    ext->lastOutSubmitTick = now;
    __lwsync();

    PicoHubOutCmd8* cmd = (PicoHubOutCmd8*)ext->outBuffer;
    memset(cmd, 0, sizeof(PicoHubOutCmd8));
    cmd->magic0   = PICO_HUB_MAGIC0;
    cmd->magic1   = PICO_HUB_OUT_MAGIC1;
    cmd->slot_idx = slotIdx;
    cmd->cmd_type = cmdType;
    cmd->arg0     = arg0;
    cmd->arg1     = arg1;

    ext->interruptOutTrb.buffer        = ext->outBuffer;
    ext->interruptOutTrb.length        = sizeof(PicoHubOutCmd8);
    ext->interruptOutTrb.flags         = 1;
    ext->interruptOutTrb.callback      = (DWORD)OnPicoInterruptOutComplete;
    ext->interruptOutTrb.savedEndpoint = ext->interruptOutTrb.endpoint;

    if (UsbdQueueAsyncTransfer(ext->deviceHandle, &ext->interruptOutTrb) < 0) {
        ext->epOutBusy = false;
        return false;
    }
    return true;
}

static int OnPicoInterruptInComplete(DWORD trbPtr, int32_t status);
static void StartPs3UsbMacPairingSequence(PicoControllerExtension* ext);

//-----------------------------------------------------------------------------
// Conciliación dinámica de enlaces virtuales en XAM + Autodiagnóstico xbGuard
//-----------------------------------------------------------------------------
static void ReconcileVirtualBindingsAndFeedback(void) {
    DWORD now = GetTickCount();
    bool usbLive = g_PicoUsbActive;
    PicoControllerExtension* activeExt = g_ActivePicoExt;

    // Si había un mando PS3 conectado por cable USB esperando conocer la MAC BT de la Pico W, iniciarlo ahora
    if (g_PicoBtMacValid) {
        for (uint32_t i = 0; i < PICO_PS3_PAIR_POOL_SIZE; i++) {
            PicoControllerExtension* ps3Ext = &g_Ps3PairPool[i];
            if (ps3Ext->deviceHandle && !ps3Ext->cleanupDone && ps3Ext->ps3PairStage == 99u) {
                StartPs3UsbMacPairingSequence(ps3Ext);
            }
        }
    }

    // Watchdog OHCI EP IN 0x81: re-armar únicamente si UsbdQueueAsyncTransfer falló (!inTransferArmed)
    // durante un pico de carga de xbGuard, sin encolar jamás dos veces un UsbTrb ya activo en USBD.
    if (usbLive && activeExt && activeExt->deviceHandle && !activeExt->cleanupDone) {
        if (!activeExt->inTransferArmed && (now - activeExt->lastInRearmTick) >= 200u) {
            activeExt->lastInRearmTick            = now;
            activeExt->inTransferArmed            = true;
            __lwsync();
            activeExt->interruptTrb.savedEndpoint = activeExt->interruptTrb.endpoint;
            activeExt->interruptTrb.length        = sizeof(PicoHubReport64);
            activeExt->interruptTrb.buffer        = activeExt->inBuffer;
            activeExt->interruptTrb.callback      = (DWORD)OnPicoInterruptInComplete;
            activeExt->interruptTrb.flags         = 1;
            if (UsbdQueueAsyncTransfer(activeExt->deviceHandle, &activeExt->interruptTrb) < 0) {
                activeExt->inTransferArmed = false;
                __lwsync();
            }
        }
    }

    if (!g_XboxReadyForVirtualBind || !XamUserBindDeviceCallback) {
        return;
    }

    for (uint8_t slotIdx = 0; slotIdx < PICO_NUM_SLOTS; slotIdx++) {
        PicoVirtualSlot& slot = g_PicoSlots[slotIdx];
        bool bt     = usbLive && slot.btConnected;
        bool vbound = slot.virtualBound;

        // Verificar cada 500 ms mediante el XamInputGetState original que XAM conserve vivo el enlace del mando.
        // Jamás desvincula un mando activo; solo re-enlaza si xbGuard borró la tabla de dispositivos de XAM (4 fallos seguidos = 2 s).
        if (bt && vbound && slot.mappedUser < PICO_NUM_SLOTS && (now - slot.lastLookupCheckTick) >= 500u) {
            slot.lastLookupCheckTick = now;
            if (XamInputGetStatePtr != nullptr) {
                XINPUT_STATE probeState = {};
                DWORD probeRc = Unified_OrigXamInputGetState(slot.mappedUser, 0, &probeState);
                if (probeRc == ERROR_SUCCESS) {
                    slot.lostBindStrikes = 0;
                } else if (probeRc == ERROR_DEVICE_NOT_CONNECTED) {
                    if (++slot.lostBindStrikes >= 4u) {
                        slot.lostBindStrikes     = 0;
                        slot.virtualBound        = false;
                        slot.mappedUser          = 0xFF;
                        slot.lastBindAttemptTick = 0;
                        __lwsync();
                        vbound = false;
                        DbgPrint("Pico4XInput | Slot %u re-enlazando tras reinicio XAM de xbGuard...\n",
                                 (unsigned)(slotIdx + 1));
                    }
                }
            }
        }

        if (!bt && vbound) {
            slot.virtualBound    = false;
            slot.lookupSupported = false;
            slot.lostBindStrikes = 0;
            slot.mappedUser      = 0xFF;
            slot.lastKnownUser   = 0xFF;
            slot.ledSyncPending  = false;
            slot.rumbleDirty     = false;
            __lwsync();

            XamUserBindDeviceCallback(
                PICO_VIRTUAL_BIND_ID_BASE + slotIdx,
                PICO_VIRTUAL_CONTEXT_BASE + slotIdx,
                0,
                true,
                nullptr
            );
            DbgPrint("Pico4XInput | Slot %u liberado de XAM\n", (unsigned)(slotIdx + 1));
        }

        if (bt && !vbound) {
            DWORD lastTry = slot.lastBindAttemptTick;
            if (lastTry != 0 && (now - lastTry) < 250u) {
                continue;
            }
            slot.lastBindAttemptTick = (now == 0) ? 1u : now;

            unsigned char boundUser = 0xFF;
            XamUserBindDeviceCallback(
                PICO_VIRTUAL_BIND_ID_BASE + slotIdx,
                PICO_VIRTUAL_CONTEXT_BASE + slotIdx,
                0,
                false,
                &boundUser
            );

            if (boundUser < PICO_NUM_SLOTS) {
                slot.mappedUser          = boundUser;
                slot.lastKnownUser       = boundUser;
                slot.lastKernelReadTick  = now;
                slot.lastLookupCheckTick = now;
                slot.lookupSupported     = false;
                slot.lostBindStrikes     = 0;
                slot.packetNumber       += 2u;
                __lwsync();
                slot.virtualBound   = true;
                slot.ledSyncPending = true;
                DbgPrint("Pico4XInput | Slot %u enlazado en XAM -> Player %u\n",
                         (unsigned)(slotIdx + 1), (unsigned)(boundUser + 1));
            }
        }

        // Sincronizar indicador LED/RGB del mando con el número de jugador real asignado por Xbox 360
        if (slot.virtualBound && slot.ledSyncPending && slot.mappedUser < PICO_NUM_SLOTS) {
            if (TrySendPicoOutCommand(slotIdx, PICO_HUB_OUT_CMD_LED, slot.mappedUser, 0)) {
                slot.ledSyncPending = false;
            }
        }

        // Despachar vibración pendiente hacia la Pico W con control de tasa de baja latencia (25 ms = 40 Hz)
        if (slot.virtualBound && slot.rumbleDirty) {
            uint8_t strong = slot.wantRumbleStrong;
            uint8_t weak   = slot.wantRumbleWeak;
            if ((strong == 0 && weak == 0) || (now - slot.lastRumbleSendTick) >= 25u) {
                if (TrySendPicoOutCommand(slotIdx, PICO_HUB_OUT_CMD_RUMBLE, strong, weak)) {
                    slot.rumbleDirty        = false;
                    slot.lastRumbleSendTick = now;
                }
            }
        }
    }
}

extern "C" BOOLEAN __stdcall MmIsAddressValid(PVOID VirtualAddress);

static void ProbeColdBootHubTree(void* hubNode, int depth) {
    if (!hubNode || depth > 3 || !UsbdGetPortDeviceNode || !UsbdGetDeviceDescriptor || !UsbdResetDevice) {
        return;
    }
    for (DWORD port = 0; port < 8u; ++port) {
        void* devNode = nullptr;
        __try {
            devNode = UsbdGetPortDeviceNode(hubNode, port);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            devNode = nullptr;
        }
        if (!devNode || !MmIsAddressValid(devNode)) {
            continue;
        }
        usb_device_descriptor* dd = nullptr;
        __try {
            dd = UsbdGetDeviceDescriptor((deviceHandle*)devNode);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            dd = nullptr;
        }
        if (!dd || !MmIsAddressValid(dd) || dd->bLength < 18u || dd->bDescriptorType != 1u) {
            continue;
        }

        uint16_t vid = bswap16(dd->idVendor);
        uint16_t pid = bswap16(dd->idProduct);

        // Recorrer hubs USB (0x09) sin resetearlos jamás
        if (dd->bDeviceClass == 0x09u) {
            ProbeColdBootHubTree(devNode, depth + 1);
            continue;
        }

        // Jamás tocar dispositivos Microsoft (0x045E), Mass Storage (0x08 -> Usb: de ABadAvatar) ni dongles BT (0xE0)
        if (vid == 0x045Eu || dd->bDeviceClass == 0x08u || dd->bDeviceClass == 0xE0u) {
            continue;
        }

        // 1. Si la Raspberry Pi Pico W ya estaba conectada antes de ABadAvatar/xbGuard, re-enumerar quirúrgicamente solo su nodo
        if (vid == PICO_HUB_USB_VID && pid == PICO_HUB_USB_PID) {
            if (!g_PicoUsbActive) {
                __try {
                    UsbdResetDevice(devNode);
                } __except (EXCEPTION_EXECUTE_HANDLER) {}
                Sleep(120);
            }
            continue;
        }

        // 2. Si hay un teclado, ratón o mando HID USB conectado antes del arranque y aún no reclamado por X360REMAP
        bool isHidCandidate = (dd->bDeviceClass == 0x03u);
        if (!isHidCandidate && dd->bDeviceClass == 0x00u && UsbdGetInterfaceDescriptor != nullptr) {
            __try {
                usb_interface_descriptor* itf = UsbdGetInterfaceDescriptor((deviceHandle*)devNode);
                if (itf && MmIsAddressValid(itf) && itf->bInterfaceClass == 0x03u) {
                    isHidCandidate = true;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        if (isHidCandidate && !X360Remap_IsDeviceClaimed(devNode)) {
            __try {
                UsbdResetDevice(devNode);
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
            Sleep(80);
        }
    }
}

static void ProbeColdBootUsbHidDevices(void) {
    if (!UsbdGetRootHubDeviceNode || !UsbdGetPortDeviceNode || !UsbdResetDevice) {
        return;
    }
    for (DWORD ctrl = 0; ctrl < 2u; ++ctrl) {
        void* rootHub = nullptr;
        __try {
            rootHub = UsbdGetRootHubDeviceNode(ctrl);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            rootHub = nullptr;
        }
        if (rootHub && MmIsAddressValid(rootHub)) {
            ProbeColdBootHubTree(rootHub, 0);
        }
    }
}

// Hilo de sistema persistente de baja latencia (200 Hz / 5 ms, inmune a cambios de título y xbGuard)
static DWORD WINAPI NotificationWorkerThread(LPVOID lpParam) {
    (void)lpParam;

    // Esperar inicialización base de XAM tras ABadAvatar sin reiniciar Usbd ni desmontar Usb:
    Sleep(1500);
    g_XboxReadyForVirtualBind = true;

    // Inicializar X360REMAP fuera de DllMain cuando el sistema de archivos y XAM ya están listos
    X360Remap_Init();

    // Detectar automáticamente Pico W y teclados/ratones/HID USB ya conectados desde antes del arranque (sin desconectar/conectar)
    ProbeColdBootUsbHidDevices();

    // Conciliar mandos cada 5 ms mientras se estabiliza el HUD del Dashboard / xbGuard (2.5 s)
    for (int i = 0; i < 500; i++) {
        ReconcileVirtualBindingsAndFeedback();
        Sleep(5);
    }

    XNotifyQueueUI(0x22, 0xFF, 2ULL, L"Pico4XInputPlugin v1.3.1 activo", NULL);
    DWORD nextNotifyAllowedTick = GetTickCount() + 2200u;
    bool secondColdProbeDone = false;
    DWORD secondColdProbeTick = GetTickCount() + 4500u;

    while (true) {
        ReconcileVirtualBindingsAndFeedback();

        // Segundo barrido quirúrgico a los ~8.5 s por si ABadAvatar o xbGuard demoraron la liberación del bus
        if (!secondColdProbeDone && (int32_t)(GetTickCount() - secondColdProbeTick) >= 0) {
            secondColdProbeDone = true;
            if (!g_PicoUsbActive) {
                ProbeColdBootUsbHidDevices();
            }
        }

        if (g_NotifyReadIdx != g_NotifyWriteIdx && (int32_t)(GetTickCount() - nextNotifyAllowedTick) >= 0) {
            LONG r = g_NotifyReadIdx;
            __lwsync();
            XNotifyQueueUI(0x22, 0xFF, 2ULL, g_NotifyQueue[r].text, NULL);
            g_NotifyReadIdx = (r + 1) % MAX_PENDING_NOTIFICATIONS;
            nextNotifyAllowedTick = GetTickCount() + 2400u;
        }

        Sleep(5);
    }
    return 0;
}

static void StartNotificationWorkerThread(void) {
    HANDLE hThread = NULL;
    DWORD threadId = 0;
    ExCreateThread(
        &hThread,
        PLUGIN_THREAD_STACK,
        &threadId,
        (PVOID)XapiThreadStartup,
        (LPTHREAD_START_ROUTINE)NotificationWorkerThread,
        NULL,
        EX_CREATE_FLAG_SUSPENDED | EX_CREATE_FLAG_SYSTEM | 0x18000424
    );
    if (hThread) {
        XSetThreadProcessor(hThread, 4);
        SetThreadPriority(hThread, THREAD_PRIORITY_ABOVE_NORMAL);
        ResumeThread(hThread);
        CloseHandle(hThread);
    }
}

//-----------------------------------------------------------------------------
// Procesador de trama atómica de 64 bytes (trato 100% simétrico para Slots 1..4)
//-----------------------------------------------------------------------------
static void ProcessPico64ByteHubReport(const uint8_t* rawBuf) {
    if (!rawBuf) {
        return;
    }

    const PicoHubReport64* pkt = (const PicoHubReport64*)rawBuf;
    if (pkt->magic0 != PICO_HUB_MAGIC0 || pkt->magic1 != PICO_HUB_MAGIC1) {
        return;
    }

    // Reconstruir y verificar por XOR la dirección MAC Bluetooth local de 6 bytes de la Pico W
    if ((pkt->reserved_hdr & 0xFEu) == 0x80u) {
        if ((pkt->reserved_hdr & 0x01u) == 0u) {
            g_PicoBtMacHalf0[0] = pkt->reserved_tail[0];
            g_PicoBtMacHalf0[1] = pkt->reserved_tail[1];
            g_PicoBtMacHalf0[2] = pkt->reserved_tail[2];
            g_HasMacHalf0       = true;
        } else {
            g_PicoBtMacHalf1[0] = pkt->reserved_tail[0];
            g_PicoBtMacHalf1[1] = pkt->reserved_tail[1];
            g_PicoBtMacHalf1[2] = pkt->reserved_tail[2];
            g_HasMacHalf1       = true;
        }
        if (g_HasMacHalf0 && g_HasMacHalf1) {
            uint8_t xorCalc = (uint8_t)(g_PicoBtMacHalf0[0] ^ g_PicoBtMacHalf0[1] ^ g_PicoBtMacHalf0[2] ^
                                        g_PicoBtMacHalf1[0] ^ g_PicoBtMacHalf1[1] ^ g_PicoBtMacHalf1[2]);
            uint8_t nonZero = (uint8_t)(g_PicoBtMacHalf0[0] | g_PicoBtMacHalf0[1] | g_PicoBtMacHalf0[2] |
                                        g_PicoBtMacHalf1[0] | g_PicoBtMacHalf1[1] | g_PicoBtMacHalf1[2]);
            if (nonZero != 0 && xorCalc == pkt->reserved_tail[3]) {
                g_PicoBtMac[0] = g_PicoBtMacHalf0[0];
                g_PicoBtMac[1] = g_PicoBtMacHalf0[1];
                g_PicoBtMac[2] = g_PicoBtMacHalf0[2];
                g_PicoBtMac[3] = g_PicoBtMacHalf1[0];
                g_PicoBtMac[4] = g_PicoBtMacHalf1[1];
                g_PicoBtMac[5] = g_PicoBtMacHalf1[2];
                __lwsync();
                g_PicoBtMacValid = true;
            }
        }
    }

    DWORD now = GetTickCount();

    for (uint8_t slotIdx = 0; slotIdx < PICO_NUM_SLOTS; slotIdx++) {
        PicoVirtualSlot& slot = g_PicoSlots[slotIdx];
        const PicoSlotState14& src = pkt->slots[slotIdx];
        bool nowConnected = ((pkt->connected_mask & (1u << slotIdx)) != 0);

        slot.btConnected = nowConnected;
        slot.btKind      = src.bt_kind;

        if (nowConnected && !g_PrevBtConnected[slotIdx]) {
            g_PrevBtConnected[slotIdx] = true;
            slot.prevGuidePressed      = false;
            wchar_t msg[64];
            swprintf(msg, 64, L"Mando Slot %u conectado (%ls)",
                     (unsigned)(slotIdx + 1), GetControllerKindName(src.bt_kind));
            EnqueueHudNotification(msg);
        } else if (!nowConnected && g_PrevBtConnected[slotIdx]) {
            g_PrevBtConnected[slotIdx] = false;
            slot.prevGuidePressed      = false;
            slot.lastKnownUser         = 0xFF;
            memset(&slot.gamepadState, 0, sizeof(XINPUT_GAMEPAD));
            __lwsync();
            slot.packetNumber++;
            wchar_t msg[64];
            swprintf(msg, 64, L"Mando Slot %u desconectado", (unsigned)(slotIdx + 1));
            EnqueueHudNotification(msg);
            continue;
        }

        if (!nowConnected) {
            continue;
        }

        uint16_t rawButtons = (uint16_t)src.buttons_0 | ((uint16_t)src.buttons_1 << 8);
        bool guideNow = ((src.buttons_1 & 0x04) != 0);

        // Botón Guide/Home por flanco de subida en el jugador exacto asignado en Xbox 360
        if (guideNow && !slot.prevGuidePressed && g_pfnXamInputSendXenonButtonPress) {
            if ((now - slot.lastGuideTick) >= 250u) {
                slot.lastGuideTick = now;
                DWORD guideUser = (slot.virtualBound && slot.mappedUser < PICO_NUM_SLOTS)
                                      ? (DWORD)slot.mappedUser
                                      : ((slot.lastKnownUser < PICO_NUM_SLOTS) ? (DWORD)slot.lastKnownUser : (DWORD)slotIdx);
                g_pfnXamInputSendXenonButtonPress(guideUser);
            }
        }
        slot.prevGuidePressed = guideNow;

        XINPUT_GAMEPAD gp = {};
        gp.wButtons      = (WORD)(rawButtons & 0xF3FFu);
        gp.bLeftTrigger  = src.lt;
        gp.bRightTrigger = src.rt;
        gp.sThumbLX      = bswap16_s(src.lx);
        gp.sThumbLY      = bswap16_s(src.ly);
        gp.sThumbRX      = bswap16_s(src.rx);
        gp.sThumbRY      = bswap16_s(src.ry);

        if (memcmp(&slot.gamepadState, &gp, sizeof(XINPUT_GAMEPAD)) != 0) {
            slot.gamepadState = gp;
            __lwsync();
            slot.packetNumber++;
        }
    }
}

//-----------------------------------------------------------------------------
// Driver USB HID directo en USBD (basado en hiddriver360: cero interferencia de Wgc)
//-----------------------------------------------------------------------------
static void SendControlRequest(
    deviceHandle*  devHandle,
    UsbControlTrb* controlTrb,
    uint8_t        bmRequestType,
    uint8_t        bRequest,
    uint16_t       wValue,
    uint16_t       wIndex,
    uint16_t       wLength,
    void*          data,
    DWORD          completionCallback
) {
    controlTrb->packet.bmRequestType = bmRequestType;
    controlTrb->packet.bRequest      = bRequest;
    controlTrb->packet.wValue        = bswap16(wValue);
    controlTrb->packet.wIndex        = bswap16(wIndex);
    controlTrb->packet.wLength       = bswap16(wLength);
    controlTrb->trb.buffer           = data;
    controlTrb->trb.length           = wLength;
    controlTrb->trb.flags            = 1;
    controlTrb->trb.callback         = completionCallback;
    controlTrb->trb.savedEndpoint    = controlTrb->trb.endpoint;
    UsbdQueueAsyncTransfer(devHandle, controlTrb);
}

static int OnPicoInterruptInComplete(DWORD trbPtr, int32_t status) {
    if (!trbPtr) {
        return 0;
    }

    PicoControllerExtension* ext = (PicoControllerExtension*)((BYTE*)(uintptr_t)trbPtr - offsetof(PicoControllerExtension, interruptTrb));
    if (!ext || !ext->deviceHandle || !ext->deviceHandle->driver || ext->cleanupDone) {
        return 0;
    }

    ext->lastInCompleteTick = GetTickCount();

    if (status == 0) {
        ProcessPico64ByteHubReport(ext->inBuffer);
    }

    ext->inTransferArmed            = true;
    __lwsync();
    ext->interruptTrb.savedEndpoint = ext->interruptTrb.endpoint;
    ext->interruptTrb.length        = sizeof(PicoHubReport64);
    ext->interruptTrb.buffer        = ext->inBuffer;
    ext->interruptTrb.callback      = (DWORD)OnPicoInterruptInComplete;
    ext->interruptTrb.flags         = 1;

    int rc = UsbdQueueAsyncTransfer(ext->deviceHandle, &ext->interruptTrb);
    if (rc < 0) {
        ext->inTransferArmed = false;
        __lwsync();
    }
    return rc;
}

static int32_t OnPicoSetConfigComplete(DWORD trbPtr, int32_t status) {
    if (!trbPtr) {
        return -1;
    }

    PicoControllerExtension* ext = (PicoControllerExtension*)((BYTE*)(uintptr_t)trbPtr - offsetof(PicoControllerExtension, controlTrb));
    if (!ext || !ext->deviceHandle || ext->cleanupDone) {
        return -1;
    }

    if (status != 0) {
        DbgPrint("Pico4XInput | SET_CONFIGURATION fallo con status 0x%X\n", status);
        return status;
    }

    usb_endpoint_descriptor* epInDesc = UsbdGetEndpointDescriptor(
        ext->deviceHandle, 0, USB_ENDPOINT_TYPE_INTERRUPT, USB_DIRECTION_IN
    );
    if (!epInDesc) {
        DbgPrint("Pico4XInput | No se encontro descriptor EP IN\n");
        return -1;
    }

    uint16_t inMaxPkt = bswap16(epInDesc->wMaxPacketSize) & 0x7FF;
    if (inMaxPkt < sizeof(PicoHubReport64)) {
        inMaxPkt = sizeof(PicoHubReport64);
    }

    NTSTATUS stIn = UsbdOpenEndpoint(
        ext->deviceHandle,
        USB_ENDPOINT_TYPE_INTERRUPT,
        epInDesc->bEndpointAddress,
        inMaxPkt,
        epInDesc->bInterval,
        (DWORD*)&ext->interruptTrb
    );
    if (NT_ERROR(stIn)) {
        DbgPrint("Pico4XInput | Fallo al abrir EP IN 0x%02X: 0x%X\n", epInDesc->bEndpointAddress, stIn);
        return stIn;
    }

    // Abrir EP OUT 0x01 para feedback de LED de jugador y vibración hacia la Pico W
    usb_endpoint_descriptor* epOutDesc = UsbdGetEndpointDescriptor(
        ext->deviceHandle, 0, USB_ENDPOINT_TYPE_INTERRUPT, USB_DIRECTION_OUT
    );
    if (epOutDesc) {
        uint16_t outMaxPkt = bswap16(epOutDesc->wMaxPacketSize) & 0x7FF;
        NTSTATUS stOut = UsbdOpenEndpoint(
            ext->deviceHandle,
            USB_ENDPOINT_TYPE_INTERRUPT,
            epOutDesc->bEndpointAddress,
            outMaxPkt,
            epOutDesc->bInterval,
            (DWORD*)&ext->interruptOutTrb
        );
        if (!NT_ERROR(stOut)) {
            ext->interruptOutTrb.savedEndpoint = ext->interruptOutTrb.endpoint;
            ext->interruptOutTrb.flags         = 1;
            ext->epOutOpen                     = true;
            ext->epOutBusy                     = false;
        }
    }

    DWORD now = GetTickCount();
    memset(ext->inBuffer, 0, sizeof(ext->inBuffer));
    ext->lastInCompleteTick         = now;
    ext->lastInRearmTick            = now;
    ext->inTransferArmed            = true;
    ext->interruptTrb.savedEndpoint = ext->interruptTrb.endpoint;
    ext->interruptTrb.length        = sizeof(PicoHubReport64);
    ext->interruptTrb.callback      = (DWORD)OnPicoInterruptInComplete;
    ext->interruptTrb.buffer        = ext->inBuffer;
    ext->interruptTrb.flags         = 1;

    g_ActivePicoExt = ext;
    __lwsync();
    g_PicoUsbActive = true;

    if (!g_NotifiedHubReady) {
        g_NotifiedHubReady = true;
        EnqueueHudNotification(L"Pico W: Hub 4 jugadores listo");
    }

    int rc = UsbdQueueAsyncTransfer(ext->deviceHandle, &ext->interruptTrb);
    if (rc < 0) {
        ext->inTransferArmed = false;
        __lwsync();
    }
    return rc;
}

static PicoControllerExtension* AllocatePicoExtensionSlot(void) {
    const DWORD now = GetTickCount();
    for (uint32_t i = 0; i < PICO_EXT_POOL_SIZE; i++) {
        uint32_t idx = (g_NextExtIdx + i) % PICO_EXT_POOL_SIZE;
        PicoControllerExtension* candidate = &g_PicoExtPool[idx];
        const bool closeFinished = (InterlockedCompareExchange(&candidate->closePending, 0, 0) == 0);
        const bool delayElapsed  = (candidate->cleanupReadyTick == 0u || (int32_t)(now - candidate->cleanupReadyTick) >= 0);
        if (candidate != g_ActivePicoExt && closeFinished && delayElapsed &&
            (candidate->deviceHandle == nullptr || candidate->cleanupDone != 0)) {
            g_NextExtIdx = idx + 1u;
            return candidate;
        }
    }
    uint32_t fallbackIdx = g_NextExtIdx++ % PICO_EXT_POOL_SIZE;
    if (&g_PicoExtPool[fallbackIdx] == g_ActivePicoExt) {
        fallbackIdx = g_NextExtIdx++ % PICO_EXT_POOL_SIZE;
    }
    return &g_PicoExtPool[fallbackIdx];
}

static PicoControllerExtension* AllocatePs3PairExtensionSlot(void) {
    for (uint32_t i = 0; i < PICO_PS3_PAIR_POOL_SIZE; i++) {
        uint32_t idx = (g_NextPs3PairIdx + i) % PICO_PS3_PAIR_POOL_SIZE;
        PicoControllerExtension* candidate = &g_Ps3PairPool[idx];
        if (candidate->deviceHandle == nullptr || candidate->cleanupDone != 0) {
            g_NextPs3PairIdx = idx + 1u;
            return candidate;
        }
    }
    return &g_Ps3PairPool[g_NextPs3PairIdx++ % PICO_PS3_PAIR_POOL_SIZE];
}

static int32_t OnPs3UsbPairStepComplete(DWORD trbPtr, int32_t status) {
    if (!trbPtr) {
        return -1;
    }

    PicoControllerExtension* ext = (PicoControllerExtension*)((BYTE*)(uintptr_t)trbPtr - offsetof(PicoControllerExtension, controlTrb));
    if (!ext || !ext->deviceHandle || ext->cleanupDone) {
        return -1;
    }

    if (ext->ps3PairStage == 1u) {
        if (status != 0) {
            ext->ps3PairStage = 0u;
            return status;
        }
        if (!g_PicoBtMacValid) {
            ext->ps3PairStage = 99u;
            EnqueueHudNotification(L"Conecta la Pico W para vincular mando PS3");
            return 0;
        }
        StartPs3UsbMacPairingSequence(ext);
        return 0;
    }

    if (ext->ps3PairStage == 2u) {
        // Tras leer (o intentar leer) 0x03F2 para despertar chips clon Shanwan/Gasia,
        // grabar la dirección MAC Bluetooth de la Pico W mediante SET_REPORT Feature 0x03F5
        ext->ps3PairStage = 3u;
        memset(ext->outBuffer, 0, sizeof(ext->outBuffer));
        ext->outBuffer[0] = 0x01;
        ext->outBuffer[1] = 0x00;
        memcpy(&ext->outBuffer[2], g_PicoBtMac, 6);

        SendControlRequest(
            ext->deviceHandle,
            &ext->controlTrb,
            0x21, // Host-to-Device | Class | Interface
            0x09, // HID SET_REPORT
            0x03F5,
            ext->interfaceNumber,
            8,
            ext->outBuffer,
            (DWORD)OnPs3UsbPairStepComplete
        );
        return 0;
    }

    if (ext->ps3PairStage == 3u) {
        ext->ps3PairStage = 4u;
        if (status == 0) {
            EnqueueHudNotification(L"Mando PS3 vinculado! Desconecta cable y pulsa PS");
        } else {
            EnqueueHudNotification(L"Error USB al vincular mando PS3");
        }
        return 0;
    }

    return 0;
}

static void StartPs3UsbMacPairingSequence(PicoControllerExtension* ext) {
    if (!ext || !ext->deviceHandle || ext->cleanupDone || !g_PicoBtMacValid) {
        return;
    }
    ext->ps3PairStage = 2u;
    memset(ext->inBuffer, 0, sizeof(ext->inBuffer));
    SendControlRequest(
        ext->deviceHandle,
        &ext->controlTrb,
        0xA1, // Device-to-Host | Class | Interface
        0x01, // HID GET_REPORT
        0x03F2,
        ext->interfaceNumber,
        17,
        ext->inBuffer,
        (DWORD)OnPs3UsbPairStepComplete
    );
}

static int32_t ClosePicoEp0Complete(DWORD trbPtr, int32_t status) {
    (void)status;
    if (trbPtr) {
        PicoControllerExtension* ext = (PicoControllerExtension*)((BYTE*)(uintptr_t)trbPtr - offsetof(PicoControllerExtension, closeReq[0]));
        if (ext && ext->closePending > 0) InterlockedDecrement(&ext->closePending);
    }
    return 0;
}

static int32_t ClosePicoEp1Complete(DWORD trbPtr, int32_t status) {
    (void)status;
    if (trbPtr) {
        PicoControllerExtension* ext = (PicoControllerExtension*)((BYTE*)(uintptr_t)trbPtr - offsetof(PicoControllerExtension, closeReq[1]));
        if (ext && ext->closePending > 0) InterlockedDecrement(&ext->closePending);
    }
    return 0;
}

static int HidAddDeviceHook(deviceHandle* handle) {
    if (handle && UsbdGetDeviceDescriptor && UsbdGetInterfaceDescriptor) {
        usb_device_descriptor* devDesc    = UsbdGetDeviceDescriptor(handle);
        usb_interface_descriptor* itfDesc = UsbdGetInterfaceDescriptor(handle);

        if (devDesc && itfDesc) {
            uint16_t vid = bswap16(devDesc->idVendor);
            uint16_t pid = bswap16(devDesc->idProduct);

            // 1. Subsistema Pico W Hub (solo VID 0x1209 / PID 0x3604, clase HID 0x03)
            if (vid == PICO_HUB_USB_VID &&
                pid == PICO_HUB_USB_PID &&
                itfDesc->bInterfaceClass == 0x03) {
                PicoControllerExtension* ext = AllocatePicoExtensionSlot();
                memset(ext, 0, sizeof(PicoControllerExtension));

                ext->deviceHandle       = handle;
                ext->interfaceNumber    = itfDesc->bInterfaceNumber;
                ext->interruptTrb.flags = 1;
                handle->driver          = ext;

                if (!g_NotifiedDeviceConnected) {
                    g_NotifiedDeviceConnected = true;
                    EnqueueHudNotification(L"Pico W Hub USB conectado");
                }

                UsbdAddDeviceComplete(handle, 0);

                NTSTATUS status = UsbdOpenDefaultEndpoint(handle, (DWORD*)&ext->controlTrb);
                if (NT_ERROR(status)) {
                    DbgPrint("Pico4XInput | Fallo al abrir EP0: 0x%X\n", status);
                    return status;
                }

                SendControlRequest(
                    handle,
                    &ext->controlTrb,
                    0x00,
                    0x09, // USB_REQUEST_SET_CONFIGURATION
                    1,
                    0,
                    0,
                    nullptr,
                    (DWORD)OnPicoSetConfigComplete
                );
                return 0;
            }

            // 2. Emparejamiento automático por cable USB de mandos PS3 / clones PS3 solo cuando Pico W BT MAC está activa
            if (g_PicoBtMacValid &&
                vid == SONY_USB_VID &&
                (pid == SONY_DS3_USB_PID || pid == SONY_PS3NAV_USB_PID) &&
                itfDesc->bInterfaceClass == 0x03) {
                PicoControllerExtension* ps3Ext = AllocatePs3PairExtensionSlot();
                memset(ps3Ext, 0, sizeof(PicoControllerExtension));

                ps3Ext->deviceHandle    = handle;
                ps3Ext->interfaceNumber = itfDesc->bInterfaceNumber;
                ps3Ext->ps3PairStage    = 1u;
                handle->driver          = ps3Ext;

                UsbdAddDeviceComplete(handle, 0);

                NTSTATUS status = UsbdOpenDefaultEndpoint(handle, (DWORD*)&ps3Ext->controlTrb);
                if (NT_ERROR(status)) {
                    ps3Ext->ps3PairStage = 0u;
                    return status;
                }

                SendControlRequest(
                    handle,
                    &ps3Ext->controlTrb,
                    0x00,
                    0x09, // USB_REQUEST_SET_CONFIGURATION
                    1,
                    0,
                    0,
                    nullptr,
                    (DWORD)OnPs3UsbPairStepComplete
                );
                return 0;
            }

            // 3. Dongle Bluetooth USB (0xE0/0x01/0x01): ignorar en HID/X360Remap para que BT360 lo gestione por USBD
            if ((devDesc->bDeviceClass == 0xE0 && devDesc->bDeviceSubClass == 0x01 && devDesc->bDeviceProtocol == 0x01) ||
                itfDesc->bInterfaceClass == 0xE0) {
                return HidAddDeviceDetour.GetOriginal<hid_add_device_func_t>()(handle);
            }

            // 4. Subsistema X360REMAP: teclado, ratón y mandos USB HID genéricos
            return X360Remap_OnHidAddDevice(handle);
        }
    }

    return HidAddDeviceDetour.GetOriginal<hid_add_device_func_t>()(handle);
}

static int HidRemoveDeviceHook(deviceHandle* handle) {
    for (uint32_t i = 0; i < PICO_PS3_PAIR_POOL_SIZE; i++) {
        if (handle != nullptr && g_Ps3PairPool[i].deviceHandle == handle) {
            PicoControllerExtension* ps3Ext = &g_Ps3PairPool[i];
            ps3Ext->cleanupDone  = 1;
            ps3Ext->ps3PairStage = 0u;
            __lwsync();
            if (UsbdQueueCloseDefaultEndpoint && ps3Ext->controlTrb.trb.endpoint != 0) {
                memset(&ps3Ext->closeReq[0], 0, sizeof(UsbTrb));
                ps3Ext->closeReq[0].endpoint      = ps3Ext->controlTrb.trb.endpoint;
                ps3Ext->closeReq[0].savedEndpoint = ps3Ext->controlTrb.trb.endpoint;
                ps3Ext->closeReq[0].callback      = (DWORD)ClosePicoEp0Complete;
                InterlockedIncrement(&ps3Ext->closePending);
                UsbdQueueCloseDefaultEndpoint(handle, (DWORD*)&ps3Ext->closeReq[0]);
            }
            ps3Ext->cleanupReadyTick = GetTickCount() + 250u;
            ps3Ext->deviceHandle = nullptr;
            handle->driver       = nullptr;
            return 0;
        }
    }

    PicoControllerExtension* matchedExt = nullptr;
    for (uint32_t i = 0; i < PICO_EXT_POOL_SIZE; i++) {
        if (handle != nullptr && g_PicoExtPool[i].deviceHandle == handle) {
            matchedExt = &g_PicoExtPool[i];
            break;
        }
    }

    if (!matchedExt) {
        if (X360Remap_OnHidRemoveDevice(handle)) {
            return 0;
        }
        return HidRemoveDeviceDetour.GetOriginal<hid_remove_device_func_t>()(handle);
    }

    matchedExt->cleanupDone     = 1;
    matchedExt->inTransferArmed = false;
    matchedExt->epOutOpen       = false;
    matchedExt->epOutBusy       = false;
    __lwsync();

    // CleanUnplug (portado de X360REMAP): cerrar endpoints asíncronos con TRBs dedicados, sin UsbdRemoveDeviceComplete
    memset(matchedExt->closeReq, 0, sizeof(matchedExt->closeReq));
    LONG closeCount = 0;
    if (UsbdQueueCloseEndpoint && matchedExt->interruptTrb.endpoint != 0) closeCount++;
    if (UsbdQueueCloseDefaultEndpoint && matchedExt->controlTrb.trb.endpoint != 0) closeCount++;
    InterlockedExchange(&matchedExt->closePending, closeCount);
    __lwsync();
    if (UsbdQueueCloseEndpoint && matchedExt->interruptTrb.endpoint != 0) {
        matchedExt->closeReq[0].endpoint      = matchedExt->interruptTrb.endpoint;
        matchedExt->closeReq[0].savedEndpoint = matchedExt->interruptTrb.endpoint;
        matchedExt->closeReq[0].callback      = (DWORD)ClosePicoEp0Complete;
        UsbdQueueCloseEndpoint(handle, &matchedExt->closeReq[0]);
    }
    if (UsbdQueueCloseDefaultEndpoint && matchedExt->controlTrb.trb.endpoint != 0) {
        matchedExt->closeReq[1].endpoint      = matchedExt->controlTrb.trb.endpoint;
        matchedExt->closeReq[1].savedEndpoint = matchedExt->controlTrb.trb.endpoint;
        matchedExt->closeReq[1].callback      = (DWORD)ClosePicoEp1Complete;
        UsbdQueueCloseDefaultEndpoint(handle, (DWORD*)&matchedExt->closeReq[1]);
    }
    matchedExt->cleanupReadyTick = GetTickCount() + 250u;

    if (g_ActivePicoExt == matchedExt) {
        g_PicoUsbActive = false;
        g_ActivePicoExt = nullptr;
        for (uint8_t s = 0; s < PICO_NUM_SLOTS; s++) {
            g_PicoSlots[s].btConnected   = false;
            g_PicoSlots[s].lastKnownUser = 0xFF;
            g_PrevBtConnected[s]         = false;
        }
        g_NotifiedDeviceConnected = false;
        g_NotifiedHubReady        = false;
        EnqueueHudNotification(L"Pico W Hub USB desconectado");
    }

    matchedExt->deviceHandle = nullptr;
    handle->driver           = nullptr;
    return 0;
}

//-----------------------------------------------------------------------------
// Hooks de XInputdReadState (Kernel) y XamInput* (Dashboard, Guía, Juegos)
//-----------------------------------------------------------------------------
static int FindBoundPicoSlotForUser(DWORD dwUserIndex, DWORD dwFlags) {
    DWORD actualUser = dwUserIndex & 0xFF;
    bool anyUser = (actualUser == 0xFF || actualUser == 0xFD || (dwFlags & 0x40000000u) != 0);

    if (anyUser) {
        for (DWORD u = 0; u < PICO_NUM_SLOTS; u++) {
            for (int s = 0; s < PICO_NUM_SLOTS; s++) {
                if (g_PicoUsbActive &&
                    g_PicoSlots[s].btConnected &&
                    ((g_PicoSlots[s].virtualBound && g_PicoSlots[s].mappedUser == u) ||
                     (!g_PicoSlots[s].virtualBound && g_PicoSlots[s].lastKnownUser == u))) {
                    return s;
                }
            }
        }
        return -1;
    }

    if (actualUser >= PICO_NUM_SLOTS) {
        return -1;
    }

    for (int s = 0; s < PICO_NUM_SLOTS; s++) {
        if (g_PicoUsbActive &&
            g_PicoSlots[s].btConnected &&
            ((g_PicoSlots[s].virtualBound && g_PicoSlots[s].mappedUser == actualUser) ||
             (!g_PicoSlots[s].virtualBound && g_PicoSlots[s].lastKnownUser == actualUser))) {
            return s;
        }
    }
    return -1;
}

static NTSTATUS XInputdReadStateHook(
    DWORD           dwDeviceContext,
    PDWORD          pdwPacketNumber,
    PXINPUT_GAMEPAD pInputData,
    PBOOL           pbUnknown
) {
    const DWORD tid = GetCurrentThreadId();
    const bool entered = g_ReentRead.Enter(tid);

    // 1. Contextos de Pico W Hub (0x10000005 .. 0x10000008)
    if (dwDeviceContext >= PICO_CTX_BASE &&
        dwDeviceContext < (PICO_CTX_BASE + PICO_CTX_COUNT)) {
        if (!pInputData) {
            if (entered) g_ReentRead.Leave(tid);
            return ERROR_INVALID_PARAMETER;
        }

        uint8_t slotIdx = (uint8_t)(dwDeviceContext - PICO_CTX_BASE);
        if (!g_PicoUsbActive || !g_PicoSlots[slotIdx].btConnected || !g_PicoSlots[slotIdx].virtualBound) {
            if (pbUnknown) {
                *pbUnknown = FALSE;
            }
            if (entered) g_ReentRead.Leave(tid);
            return (NTSTATUS)0xC000009D; // STATUS_DEVICE_NOT_CONNECTED
        }

        g_PicoSlots[slotIdx].lastKernelReadTick = GetTickCount();
        __lwsync();
        *pInputData = g_PicoSlots[slotIdx].gamepadState;
        if (pdwPacketNumber) {
            // Incrementar siempre para evitar que XAM retenga un estado cero/obsoleto tras menús de xbGuard
            *pdwPacketNumber = ++g_PicoSlots[slotIdx].packetNumber;
        }
        if (pbUnknown) {
            *pbUnknown = FALSE;
        }
        if (entered) g_ReentRead.Leave(tid);
        return STATUS_SUCCESS;
    }

    // 2. Contextos de BT360 / AnyLink360 (0x10000009 .. 0x1000000C) - solo si hay dongle USB BT activo
    if (dwDeviceContext >= BT360_CTX_BASE &&
        dwDeviceContext < (BT360_CTX_BASE + BT360_CTX_COUNT)) {
        NTSTATUS st = (NTSTATUS)0xC000009D;
        if (entered && Bt360_IsDongleActive()) {
            st = Bt360_ReadState(dwDeviceContext, pdwPacketNumber, pInputData, pbUnknown);
        } else if (pbUnknown) {
            *pbUnknown = FALSE;
        }
        if (entered) g_ReentRead.Leave(tid);
        return st;
    }

    // 3. Contextos de X360REMAP (0x1000000D .. 0x10000010)
    if (dwDeviceContext >= X360REMAP_CTX_BASE &&
        dwDeviceContext < (X360REMAP_CTX_BASE + X360REMAP_CTX_COUNT)) {
        NTSTATUS st = ERROR_INVALID_PARAMETER;
        if (entered) {
            st = X360Remap_ReadState(dwDeviceContext, pdwPacketNumber, pInputData, pbUnknown);
        }
        if (entered) g_ReentRead.Leave(tid);
        return st;
    }

    // 4. Mandos reales cableados/inalámbricos Xbox 360
    NTSTATUS origStatus = XInputdReadStateDetour.GetOriginal<xinputd_read_state_func_t>()(
        dwDeviceContext, pdwPacketNumber, pInputData, pbUnknown
    );
    if (entered) {
        X360Remap_OnRealPadRead(dwDeviceContext, origStatus, pdwPacketNumber, pInputData);
        g_ReentRead.Leave(tid);
    }
    return origStatus;
}

static DWORD XamInputGetStateHook(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_STATE pState) {
    g_LastXamInputPollTick = GetTickCount();
    const DWORD tid = GetCurrentThreadId();
    const bool entered = g_ReentGetState.Enter(tid);

    DWORD origStatus = XamInputGetStateDetour.GetOriginal<decltype(&XamInputGetStateHook)>()(
        dwUserIndex, dwFlags, pState
    );

    if (origStatus == ERROR_SUCCESS) {
        if (entered) g_ReentGetState.Leave(tid);
        return origStatus;
    }

    if (entered) {
        // 1. Pico W Hub (solo si está conectado)
        int slotIdx = FindBoundPicoSlotForUser(dwUserIndex, dwFlags);
        if (slotIdx >= 0) {
            if (!pState) {
                g_ReentGetState.Leave(tid);
                return ERROR_BAD_ARGUMENTS;
            }
            __lwsync();
            pState->dwPacketNumber = ++g_PicoSlots[slotIdx].packetNumber;
            pState->Gamepad        = g_PicoSlots[slotIdx].gamepadState;
            g_ReentGetState.Leave(tid);
            return ERROR_SUCCESS;
        }

        // 2. BT360 (solo si hay dongle USB BT activo)
        if (Bt360_IsDongleActive()) {
            DWORD btSt = Bt360_GetState(dwUserIndex, dwFlags, pState);
            if (btSt == ERROR_SUCCESS) {
                g_ReentGetState.Leave(tid);
                return btSt;
            }
        }

        // 3. X360REMAP (teclado, ratón y mandos HID USB en Aurora / Dashboard / juegos)
        DWORD remapSt = X360Remap_GetState(dwUserIndex, dwFlags, pState);
        if (remapSt == ERROR_SUCCESS) {
            g_ReentGetState.Leave(tid);
            return remapSt;
        }
        g_ReentGetState.Leave(tid);
    }

    return origStatus;
}

static DWORD XamInputGetCapabilitiesExHook(
    DWORD unk,
    DWORD dwUserIndex,
    DWORD dwFlags,
    PXINPUT_CAPABILITIES_EX pCapabilities
) {
    const DWORD tid = GetCurrentThreadId();
    const bool entered = g_ReentGetCaps.Enter(tid);

    DWORD origStatus = XamInputGetCapabilitiesDetour.GetOriginal<decltype(&XamInputGetCapabilitiesExHook)>()(
        unk, dwUserIndex, dwFlags, pCapabilities
    );

    if (origStatus == ERROR_SUCCESS) {
        if (entered) g_ReentGetCaps.Leave(tid);
        return origStatus;
    }

    if (entered) {
        // 1. Pico W Hub
        int slotIdx = FindBoundPicoSlotForUser(dwUserIndex, dwFlags);
        if (slotIdx >= 0) {
            if (!pCapabilities) {
                g_ReentGetCaps.Leave(tid);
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
            g_ReentGetCaps.Leave(tid);
            return ERROR_SUCCESS;
        }

        // 2. BT360 (solo si hay dongle USB BT activo)
        if (Bt360_IsDongleActive()) {
            DWORD btCap = Bt360_GetCapabilitiesEx(unk, dwUserIndex, dwFlags, pCapabilities);
            if (btCap == ERROR_SUCCESS) {
                g_ReentGetCaps.Leave(tid);
                return btCap;
            }
        }

        // 3. X360REMAP
        DWORD remapCap = X360Remap_GetCapabilitiesEx(unk, dwUserIndex, dwFlags, pCapabilities);
        if (remapCap == ERROR_SUCCESS) {
            g_ReentGetCaps.Leave(tid);
            return remapCap;
        }
        g_ReentGetCaps.Leave(tid);
    }

    return origStatus;
}

static DWORD XamInputSetStateHook(
    DWORD             dwUserIndex,
    DWORD             dwFlags,
    PXINPUT_VIBRATION pVibration,
    BYTE              bAmplitude,
    BYTE              bFrequency,
    BYTE              bOffset
) {
    const DWORD tid = GetCurrentThreadId();
    const bool entered = g_ReentSetState.Enter(tid);

    DWORD origStatus = XamInputSetStateDetour.GetOriginal<decltype(&XamInputSetStateHook)>()(
        dwUserIndex, dwFlags, pVibration, bAmplitude, bFrequency, bOffset
    );

    if (entered && origStatus != ERROR_SUCCESS) {
        // 1. Pico W Hub
        int slotIdx = FindBoundPicoSlotForUser(dwUserIndex, dwFlags);
        if (slotIdx >= 0) {
            if (pVibration && dwFlags == 0) {
                g_PicoSlots[slotIdx].wantRumbleStrong = (uint8_t)(pVibration->wLeftMotorSpeed >> 8);
                g_PicoSlots[slotIdx].wantRumbleWeak   = (uint8_t)(pVibration->wRightMotorSpeed >> 8);
                __lwsync();
                g_PicoSlots[slotIdx].rumbleDirty = true;
            }
            g_ReentSetState.Leave(tid);
            return ERROR_SUCCESS;
        }

        // 2. BT360 (solo si hay dongle USB BT activo)
        if (Bt360_IsDongleActive()) {
            DWORD btSet = Bt360_SetState(dwUserIndex, dwFlags, pVibration);
            if (btSet == ERROR_SUCCESS) {
                g_ReentSetState.Leave(tid);
                return btSet;
            }
        }

        // 3. X360REMAP
        DWORD remapSet = X360Remap_SetState(dwUserIndex, dwFlags, pVibration, bAmplitude, bFrequency, bOffset);
        if (remapSet == ERROR_SUCCESS) {
            g_ReentSetState.Leave(tid);
            return remapSet;
        }
    }

    if (entered) g_ReentSetState.Leave(tid);
    return origStatus;
}

//-----------------------------------------------------------------------------
// Parche UsbdSecPatch (compatibilidad opcional con mandos cableados de terceros)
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
// Instalación de Hooks HID, Kernel XInputd y XAM
//-----------------------------------------------------------------------------
static NTSTATUS NTAPI XexGetModuleHandleHook(PSZ moduleName, PHANDLE hand) {
    if (moduleName && hand && g_UnifiedModuleHandle != nullptr) {
        if (_stricmp(moduleName, "AnyLink360.xex") == 0 ||
            _stricmp(moduleName, "AnyLink360") == 0 ||
            _stricmp(moduleName, "AnyLink360_RGH.xex") == 0 ||
            _stricmp(moduleName, "AnyLink360_RGH_JTAG.xex") == 0 ||
            _stricmp(moduleName, "AnyLink360_XeUnshackle.xex") == 0) {
            *hand = g_UnifiedModuleHandle;
            return STATUS_SUCCESS;
        }
    }
    return XexGetModuleHandleDetour.GetOriginal<xex_get_module_handle_func_t>()(moduleName, hand);
}

static NTSTATUS NTAPI XexGetProcedureAddressHook(HANDLE hand, DWORD dwOrdinal, PVOID pvAddress) {
    if (hand != nullptr && hand == g_UnifiedModuleHandle && pvAddress != nullptr) {
        void* fn = Bt360_ResolveIpcOrdinal(dwOrdinal);
        if (fn != nullptr) {
            *(void**)pvAddress = fn;
            return STATUS_SUCCESS;
        }
        *(void**)pvAddress = nullptr;
        return (NTSTATUS)0xC000007AL; // STATUS_PROCEDURE_NOT_FOUND
    }
    return XexGetProcedureAddressDetour.GetOriginal<xex_get_procedure_address_func_t>()(hand, dwOrdinal, pvAddress);
}

static bool InitKernelAndXamHooks(void) {
    HANDLE hKernel = NULL;
    HANDLE hXam    = NULL;

    XexGetModuleHandle("xboxkrnl.exe", &hKernel);
    XexGetModuleHandle("xam.xex", &hXam);

    if (!hKernel || !hXam) {
        return false;
    }

    // Exportaciones de xboxkrnl.exe
    XexGetProcedureAddress(hKernel, 405, &XexGetModuleHandlePtr);
    XexGetProcedureAddress(hKernel, 407, &XexGetProcedureAddressPtr);
    XexGetProcedureAddress(hKernel, 486, &XInputdReadStatePtr);
    XexGetProcedureAddress(hKernel, 740, &UsbdAddDeviceComplete);
    XexGetProcedureAddress(hKernel, 744, &UsbdGetEndpointDescriptor);
    XexGetProcedureAddress(hKernel, 746, &UsbdOpenDefaultEndpoint);
    XexGetProcedureAddress(hKernel, 747, &UsbdOpenEndpoint);
    XexGetProcedureAddress(hKernel, 748, &UsbdQueueAsyncTransfer);
    XexGetProcedureAddress(hKernel, 749, &UsbdQueueCloseDefaultEndpoint);
    XexGetProcedureAddress(hKernel, 750, &UsbdQueueCloseEndpoint);
    XexGetProcedureAddress(hKernel, 758, &UsbdResetDevice);
    XexGetProcedureAddress(hKernel, 759, &UsbdGetDeviceDescriptor);
    XexGetProcedureAddress(hKernel, 880, &UsbdGetRootHubDeviceNode);
    XexGetProcedureAddress(hKernel, 881, &UsbdGetPortDeviceNode);

    // Exportaciones de xam.xex
    XexGetProcedureAddress(hXam, 401,  &XamInputGetStatePtr);
    XexGetProcedureAddress(hXam, 402,  &XamInputSetStatePtr);
    XexGetProcedureAddress(hXam, 521,  &XamUserLookupDevice);
    XexGetProcedureAddress(hXam, 685,  &XamInputGetCapabilitiesExPtr);
    XexGetProcedureAddress(hXam, 1183, &NotificationPatchPtr);
    XexGetProcedureAddress(hXam, 1286, &g_pfnXamInputSendXenonButtonPress);

    // Inicializar estado limpio de los 4 slots virtuales
    for (uint8_t i = 0; i < PICO_NUM_SLOTS; i++) {
        g_PicoSlots[i].mappedUser    = 0xFF;
        g_PicoSlots[i].lastKnownUser = 0xFF;
        g_PicoSlots[i].packetNumber  = 1;
    }

    // Resolver direcciones verificadas de Retail 17559 y Devkit 17489 (fuente: hiddriver360)
    if (g_IsDevkit && XboxKrnlVersion->Build >= 17489) {
        if ((*(const DWORD*)0x8010D2D0 & 0xFFFF0000u) == 0x89430000u) {
            UsbdGetInterfaceDescriptor = (usb_interface_descriptor_func_t)0x8010D2D0;
        }
        const DWORD* bindInsns = (const DWORD*)0x817A34B8;
        if (bindInsns[0] == 0x7C8B2378u && bindInsns[1] == 0x7CA42B78u && bindInsns[2] == 0x54CA063Fu) {
            XamUserBindDeviceCallback = (xam_user_bind_device_callback_func_t)0x817A34B8;
        }
        if (*(const DWORD*)0x8011AE38 == 0x7D8802A6u) {
            HidAddDeviceTargetPtr = (void*)0x8011AE38;
        }
        if ((*(const DWORD*)0x8011ADF8 & 0xFFFF0000u) == 0x81630000u) {
            HidRemoveDeviceTargetPtr = (void*)0x8011ADF8;
        }
        *(uint16_t*)0x8176A7C6 = 80;
        *(uint16_t*)0x8176A7CA = 1500;
    } else if (!g_IsDevkit && XboxKrnlVersion->Build == 17559) {
        if ((*(const DWORD*)0x800D8500 & 0xFFFF0000u) == 0x89430000u) {
            UsbdGetInterfaceDescriptor = (usb_interface_descriptor_func_t)0x800D8500;
        }
        const DWORD* bindInsns = (const DWORD*)0x816D9060;
        if (bindInsns[0] == 0x7C8B2378u && bindInsns[1] == 0x7CA42B78u && bindInsns[2] == 0x54CA063Fu) {
            XamUserBindDeviceCallback = (xam_user_bind_device_callback_func_t)0x816D9060;
        }
        if (*(const DWORD*)0x800E4D68 == 0x7D8802A6u) {
            HidAddDeviceTargetPtr = (void*)0x800E4D68;
        }
        if ((*(const DWORD*)0x800E4D28 & 0xFFFF0000u) == 0x81630000u) {
            HidRemoveDeviceTargetPtr = (void*)0x800E4D28;
        }
        *(uint16_t*)0x816AB7A6 = 80;
        *(uint16_t*)0x816AB7AA = 1500;
    }

    // Desbloquear XNotifyQueueUI desde plugins en segundo plano sin necesitar JRPC2 (compatible también con parches previos de xbGuard)
    g_notifyUiSafe = true;
    if (NotificationPatchPtr) {
        short* patchSite = (short*)((uintptr_t)NotificationPatchPtr + 48);
        if (*patchSite == 0x409A) {
            *patchSite = 0x4800;
            FlushCodeCachePPC(patchSite, 8);
        }
    }

    g_ReentRead.Reset();
    g_ReentGetState.Reset();
    g_ReentGetCaps.Reset();
    g_ReentSetState.Reset();

    if (XexGetModuleHandlePtr && !Unified_HasForeignHookAt(XexGetModuleHandlePtr)) {
        XexGetModuleHandleDetour = Detour(XexGetModuleHandlePtr, (void*)XexGetModuleHandleHook);
        XexGetModuleHandleDetour.Install();
        FlushCodeCachePPC(XexGetModuleHandlePtr, 32);
    }

    if (XexGetProcedureAddressPtr && !Unified_HasForeignHookAt(XexGetProcedureAddressPtr)) {
        XexGetProcedureAddressDetour = Detour(XexGetProcedureAddressPtr, (void*)XexGetProcedureAddressHook);
        XexGetProcedureAddressDetour.Install();
        FlushCodeCachePPC(XexGetProcedureAddressPtr, 32);
    }

    if (HidAddDeviceTargetPtr) {
        HidAddDeviceDetour = Detour(HidAddDeviceTargetPtr, (void*)HidAddDeviceHook);
        HidAddDeviceDetour.Install();
        FlushCodeCachePPC(HidAddDeviceTargetPtr, 32);
    }

    if (HidRemoveDeviceTargetPtr) {
        HidRemoveDeviceDetour = Detour(HidRemoveDeviceTargetPtr, (void*)HidRemoveDeviceHook);
        HidRemoveDeviceDetour.Install();
        FlushCodeCachePPC(HidRemoveDeviceTargetPtr, 32);
    }

    if (XInputdReadStatePtr) {
        if (Unified_HasForeignHookAt(XInputdReadStatePtr)) {
            DbgPrint("Pico4XInput | Hook externo detectado en XInputdReadState (stealth-safe encadenado)\n");
        }
        XInputdReadStateDetour = Detour(XInputdReadStatePtr, (void*)XInputdReadStateHook);
        XInputdReadStateDetour.Install();
        FlushCodeCachePPC(XInputdReadStatePtr, 32);
    }

    if (XamInputGetStatePtr) {
        if (Unified_HasForeignHookAt(XamInputGetStatePtr)) {
            DbgPrint("Pico4XInput | Hook externo detectado en XamInputGetState (stealth-safe encadenado)\n");
        }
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

    // Iniciar hilo de sistema (sin UsbdPowerDownNotification para mantener Usb: de ABadAvatar intacto)
    StartNotificationWorkerThread();

    return true;
}

//-----------------------------------------------------------------------------
// Puentes exportados hacia UnifiedRouter.h (para BT360 y X360REMAP)
//-----------------------------------------------------------------------------
int Unified_OrigHidAddDevice(void* handle) {
    if (!HidAddDeviceTargetPtr) return -1;
    return HidAddDeviceDetour.GetOriginal<hid_add_device_func_t>()((deviceHandle*)handle);
}

int Unified_OrigHidRemoveDevice(void* handle) {
    if (!HidRemoveDeviceTargetPtr) return -1;
    return HidRemoveDeviceDetour.GetOriginal<hid_remove_device_func_t>()((deviceHandle*)handle);
}

NTSTATUS Unified_OrigXInputdReadState(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pbUnknown) {
    if (!XInputdReadStatePtr) return (NTSTATUS)0xC000009D;
    return XInputdReadStateDetour.GetOriginal<xinputd_read_state_func_t>()(dwDeviceContext, pdwPacketNumber, pInputData, pbUnknown);
}

DWORD Unified_OrigXamInputGetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_STATE pState) {
    if (!XamInputGetStatePtr) return ERROR_DEVICE_NOT_CONNECTED;
    return XamInputGetStateDetour.GetOriginal<decltype(&XamInputGetStateHook)>()(dwUserIndex, dwFlags, pState);
}

DWORD Unified_OrigXamInputGetCapabilitiesEx(DWORD unk, DWORD dwUserIndex, DWORD dwFlags, void* pCapabilities) {
    if (!XamInputGetCapabilitiesExPtr) return ERROR_DEVICE_NOT_CONNECTED;
    return XamInputGetCapabilitiesDetour.GetOriginal<decltype(&XamInputGetCapabilitiesExHook)>()(unk, dwUserIndex, dwFlags, (PXINPUT_CAPABILITIES_EX)pCapabilities);
}

DWORD Unified_OrigXamInputSetState(DWORD dwUserIndex, DWORD dwFlags, PXINPUT_VIBRATION pVibration, BYTE bAmplitude, BYTE bFrequency, BYTE bOffset) {
    if (!XamInputSetStatePtr) return ERROR_DEVICE_NOT_CONNECTED;
    return XamInputSetStateDetour.GetOriginal<decltype(&XamInputSetStateHook)>()(dwUserIndex, dwFlags, pVibration, bAmplitude, bFrequency, bOffset);
}

bool Unified_IsNotifyUiSafe() {
    return g_notifyUiSafe;
}

bool Unified_IsPicoBtMacReady() {
    return g_PicoBtMacValid;
}

void* Unified_GetXamUserBindDeviceCallbackPtr() {
    return (void*)XamUserBindDeviceCallback;
}

//-----------------------------------------------------------------------------
// Punto de entrada único del Plugin XEX Unificado (DllMain)
//-----------------------------------------------------------------------------
BOOL APIENTRY DllMain(HANDLE hInstDLL, DWORD dwReason, LPVOID lpReserved) {
    (void)lpReserved;

    if (dwReason == DLL_PROCESS_ATTACH) {
        g_UnifiedModuleHandle = hInstDLL;
        ApplyUsbdSecPatch();
        InitKernelAndXamHooks();
        Bt360_StartMonitor(hInstDLL);

        if (hInstDLL) {
            ((LDR_DATA_TABLE_ENTRY*)hInstDLL)->LoadCount = 1;
        }
        return TRUE;
    } else if (dwReason == DLL_PROCESS_DETACH) {
        Bt360_StopMonitor();
    }

    return TRUE;
}
