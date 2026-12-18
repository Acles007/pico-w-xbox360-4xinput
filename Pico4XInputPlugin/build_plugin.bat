@echo off
setlocal enabledelayedexpansion

REM ============================================================================
REM Script de compilacion con Xbox 360 SDK (XDK 21256.3)
REM Plugin unificado v1.3.0: Pico4XInputPlugin + BT360 (AnyLink360) + X360REMAP
REM ============================================================================
if "%XEDK%"=="" (
    if exist "%~dp0..\XDK_extracted\XDK" (
        set "XEDK=%~dp0..\XDK_extracted\XDK"
    ) else if exist "%~dp0..\xbox360_4xinput_plugin\XDK_extracted\XDK" (
        set "XEDK=%~dp0..\xbox360_4xinput_plugin\XDK_extracted\XDK"
    ) else if exist "C:\Users\acles007\Documents\edgar\xbox360_4xinput_plugin\XDK_extracted\XDK" (
        set "XEDK=C:\Users\acles007\Documents\edgar\xbox360_4xinput_plugin\XDK_extracted\XDK"
    ) else if exist "C:\Program Files (x86)\Microsoft Xbox 360 SDK" (
        set "XEDK=C:\Program Files (x86)\Microsoft Xbox 360 SDK"
    ) else (
        echo [ERROR] No se encontro la variable de entorno XEDK. Instala Xbox 360 SDK 21256.3 primero.
        exit /b 1
    )
)

set OUTNAME=Pico4XInputPlugin
set BUILD_DIR=build

set INCLUDE=%XEDK%\include\xbox;%XEDK%\TechPreview\Jul12Compiler\include\xbox;.\xkelib;..\ref_plugins\x360remap\X360Remap;..\hiddriver360\hiddriver\rapidjson\msinttypes;.
set LIB=%XEDK%\lib\xbox;.\xkelib
set BINARYPATH=%XEDK%\bin\win32

if not exist "%BUILD_DIR%\core" mkdir "%BUILD_DIR%\core"
if not exist "%BUILD_DIR%\bt360" mkdir "%BUILD_DIR%\bt360"
if not exist "%BUILD_DIR%\x360remap" mkdir "%BUILD_DIR%\x360remap"

echo [1/5] Compilando nucleo Pico4XInputPlugin (PowerPC)...
"%BINARYPATH%\cl.exe" /c /Zi /nologo /W3 /WX- /Ox /Os /D NDEBUG /D _XBOX /GF /Gm- /MT /GS- /Gy /fp:fast /fp:except- /Zc:wchar_t /Zc:forScope /GR- /openmp- /Fo"%BUILD_DIR%\core\\" /Fd"%BUILD_DIR%\core\\" /FI"%XEDK%/include/xbox/xbox_intellisense_platform.h" /TP UsbdSecPatchPlugin.cpp Detours.cpp
if errorlevel 1 exit /b 1

echo [2/5] Compilando subsistema BT360 / AnyLink360 (PowerPC)...
"%BINARYPATH%\cl.exe" /c /Zi /nologo /W3 /WX- /Ox /Os /D NDEBUG /D _XBOX /D ANYLINK_INCLUDE_USBDSEC /GF /Gm- /MT /GS- /Gy /fp:fast /fp:except- /Zc:wchar_t /Zc:forScope /GR- /openmp- /Fo"%BUILD_DIR%\bt360\\" /Fd"%BUILD_DIR%\bt360\\" /FI"%XEDK%/include/xbox/xbox_intellisense_platform.h" /TP bt360\*.cpp
if errorlevel 1 exit /b 1

echo [3/5] Compilando subsistema X360REMAP (PowerPC)...
"%BINARYPATH%\cl.exe" /c /Zi /nologo /W1 /WX- /Ox /Os /D NDEBUG /D _XBOX /GF /Gm- /MT /GS- /Gy /fp:fast /fp:except- /Zc:wchar_t /Zc:forScope /GR- /openmp- /Fo"%BUILD_DIR%\x360remap\\" /Fd"%BUILD_DIR%\x360remap\\" /FI"%XEDK%/include/xbox/xbox_intellisense_platform.h" /TP x360remap\*.cpp
if errorlevel 1 exit /b 1

echo [4/5] Enlazando DLL PowerPC unificado...
"%BINARYPATH%\link.exe" /ERRORREPORT:PROMPT /OUT:"%BUILD_DIR%/%OUTNAME%.exe" /INCREMENTAL:NO /NOLOGO xapilib.lib xboxkrnl.lib xkelib.lib /NODEFAULTLIB:xav.lib /MANIFESTUAC:"level='asInvoker' uiAccess='false'" /DEBUG /PDB:"%BUILD_DIR%/%OUTNAME%.pdb" /STACK:"262144","262144" /OPT:REF /OPT:ICF /TLBID:1 /RELEASE /IMPLIB:"%BUILD_DIR%/%OUTNAME%.lib" "%BUILD_DIR%\core\*.obj" "%BUILD_DIR%\bt360\*.obj" "%BUILD_DIR%\x360remap\*.obj" /ignore:4089 /dll /entry:"_DllMainCRTStartup" /ALIGN:128,4096 /XEX:NO
if errorlevel 1 exit /b 1

echo [5/5] Generando %OUTNAME%.xex con imagexex...
"%BINARYPATH%\imagexex.exe" /nologo /config:"xex.xml" /out:"%OUTNAME%.xex" "%BUILD_DIR%/%OUTNAME%.exe"
if errorlevel 1 exit /b 1

echo [OK] Plugin unificado generado exitosamente: %OUTNAME%.xex
endlocal
