@echo off
setlocal enabledelayedexpansion

REM ============================================================================
REM Script de compilacion con Xbox 360 SDK (XDK 21256.3)
REM ============================================================================
if "%XEDK%"=="" (
    if exist "C:\Users\acles007\Documents\edgar\xbox360_4xinput_plugin\XDK_extracted\XDK" (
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

set INCLUDE=%XEDK%\include\xbox;%XEDK%\TechPreview\Jul12Compiler\include\xbox;.\xkelib;.
set LIB=%XEDK%\lib\xbox;.\xkelib
set BINARYPATH=%XEDK%\bin\win32

if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

echo [1/3] Compilando UsbdSecPatchPlugin.cpp y Detours.cpp (PowerPC)...
"%BINARYPATH%\cl.exe" /c /Zi /nologo /W3 /WX- /Ox /Os /D NDEBUG /D _XBOX /GF /Gm- /MT /GS- /Gy /fp:fast /fp:except- /Zc:wchar_t /Zc:forScope /GR- /openmp- /Fo"%BUILD_DIR%/" /Fd"%BUILD_DIR%/" /FI"%XEDK%/include/xbox/xbox_intellisense_platform.h" /TP UsbdSecPatchPlugin.cpp Detours.cpp
if errorlevel 1 exit /b 1

echo [2/3] Enlazando DLL PowerPC...
"%BINARYPATH%\link.exe" /ERRORREPORT:PROMPT /OUT:"%BUILD_DIR%/%OUTNAME%.exe" /INCREMENTAL:NO /NOLOGO xapilib.lib xboxkrnl.lib xkelib.lib /MANIFESTUAC:"level='asInvoker' uiAccess='false'" /DEBUG /PDB:"%BUILD_DIR%/%OUTNAME%.pdb" /STACK:"262144","262144" /OPT:REF /OPT:ICF /TLBID:1 /RELEASE /IMPLIB:"%BUILD_DIR%/%OUTNAME%.lib" "%BUILD_DIR%/UsbdSecPatchPlugin.obj" "%BUILD_DIR%/Detours.obj" /ignore:4089 /dll /entry:"_DllMainCRTStartup" /ALIGN:128,4096 /XEX:NO
if errorlevel 1 exit /b 1

echo [3/3] Generando %OUTNAME%.xex con imagexex...
"%BINARYPATH%\imagexex.exe" /nologo /config:"xex.xml" /out:"%OUTNAME%.xex" "%BUILD_DIR%/%OUTNAME%.exe"
if errorlevel 1 exit /b 1

echo [OK] Plugin generado exitosamente: %OUTNAME%.xex
endlocal
