#include "logger.h"

#include <stdarg.h>
#include <stdio.h>

#ifdef _XBOX
#include <xtl.h>
typedef void (*XNotifyQueueUI_t)(DWORD dwType, DWORD dwUserIndex, DWORD dwPriority, LPCWSTR pwszStringParam, ULONGLONG qwParam);
extern "C" {
    DWORD   __stdcall XexGetModuleHandle(LPCSTR moduleName, PHANDLE hand);
    DWORD   __stdcall XexGetProcedureAddress(HANDLE hand, DWORD dwOrdinal, PVOID Address);
    BOOLEAN __stdcall MmIsAddressValid(PVOID VirtualAddress);
}
#endif

namespace {
char g_logPath[260] = "";
bool g_logAllowDiskErrors = false;

// Ring de log en RAM (16 KB, legible por XBDM sin tocar FATX ni USB Mass Storage durante ABadAvatar/Aurora)
static const unsigned int kRamLogSize = 16384u;
static char g_ramLogRing[kRamLogSize];
static volatile LONG g_ramLogHead = 0;

void AppendRamLog(const char* line, size_t len) {
    if (!line || len == 0) return;
    LONG pos = InterlockedExchangeAdd(&g_ramLogHead, static_cast<LONG>(len));
    for (size_t i = 0; i < len; ++i) {
        g_ramLogRing[(static_cast<unsigned int>(pos) + i) & (kRamLogSize - 1u)] = line[i];
    }
}

void WriteLogLine(const char* level, bool isError, const char* fmt, va_list args) {
    char payload[440];
    _vsnprintf(payload, sizeof(payload) - 1, fmt, args);
    payload[sizeof(payload) - 1] = '\0';

    char formatted[512];
#ifdef _XBOX
    int n = _snprintf(formatted, sizeof(formatted) - 1, "[%s] [%lu] %s\n",
                      level, static_cast<unsigned long>(GetTickCount()), payload);
#else
    int n = _snprintf(formatted, sizeof(formatted) - 1, "[%s] %s\n", level, payload);
#endif
    if (n > 0) {
        formatted[sizeof(formatted) - 1] = '\0';
        AppendRamLog(formatted, static_cast<size_t>(n < 511 ? n : 511));
    }

    // Nunca escribir logs continuos en USB (evita saturar/congelar Mass0 de ABadAvatar y Aurora).
    // Solo se persisten errores críticos si el directorio reside en disco duro interno (Hdd:).
    if (!isError || !g_logAllowDiskErrors || g_logPath[0] == '\0') {
        return;
    }
    FILE* f = fopen(g_logPath, "a");
    if (f) {
        fputs(formatted, f);
        fclose(f);
    }
}
} // namespace

void LogInit(const char* logFilePath) {
    if (!logFilePath || logFilePath[0] == '\0') {
        return;
    }
    _snprintf(g_logPath, sizeof(g_logPath), "%s", logFilePath);
    g_logPath[sizeof(g_logPath) - 1] = '\0';
    // Permitir escritura de errores solo en Hdd: (jamás en Usb0..Usb3 de ABadAvatar)
    g_logAllowDiskErrors = (_strnicmp(g_logPath, "Hdd", 3) == 0);
}

void LogInfo(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLogLine("INFO", false, fmt, args);
    va_end(args);
}

void LogError(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLogLine("ERROR", true, fmt, args);
    va_end(args);
}

void ShowConsoleNotification(const wchar_t* message) {
#ifdef _XBOX
    if (!message || message[0] == L'\0') {
        return;
    }
    __try {
        HANDLE hXam = NULL;
        if (XexGetModuleHandle("xam.xex", &hXam) == 0 && hXam != NULL) {
            XNotifyQueueUI_t pfnNotify = NULL;
            // Ordinal 656 de xam.xex = XNotifyQueueUI (sin dependencia de xbdm ni JRPC2)
            if (XexGetProcedureAddress(hXam, 656, &pfnNotify) == 0 &&
                pfnNotify != NULL && MmIsAddressValid(reinterpret_cast<PVOID>(pfnNotify))) {
                // XAM puede leer el texto de forma asincrona: copiar a ring estatico.
                static wchar_t s_notifyRing[8][256];
                static volatile LONG s_notifyIdx = 0;
                const LONG idx = InterlockedIncrement(&s_notifyIdx) & 7;
                wchar_t* dst = s_notifyRing[idx];
                int i = 0;
                for (; i < 255 && message[i] != L'\0'; ++i) {
                    dst[i] = message[i];
                }
                dst[i] = L'\0';
                pfnNotify(0x22, 0xFFu, 2, dst, 0);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Nunca permitir que una notificación bloquee o crashee la consola
    }
#else
    (void)message;
#endif
}
