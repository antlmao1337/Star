@echo off
setlocal

set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo [ERROR] Could not find Visual Studio 2022 vcvars64.bat at "%VCVARS%".
    exit /b 1
)

call "%VCVARS%" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC x64 environment.
    exit /b 1
)

if not exist "%~dp0build" mkdir "%~dp0build"
if not exist "%~dp0build\asi_obj" mkdir "%~dp0build\asi_obj"

set "VHSDK=%~dp0sdk\vicehook"
if not exist "%VHSDK%\inc\natives.h" (
    echo [ERROR] ViceHook SDK not found at "%VHSDK%".
    exit /b 1
)

lib /nologo /machine:x64 /def:"%VHSDK%\ViceHook.def" /out:"%~dp0build\ViceHook.lib" >nul
if errorlevel 1 (
    echo [ERROR] Failed to build ViceHook.lib from ViceHook.def.
    exit /b 1
)

cl /nologo /std:c++20 /W4 /EHsc /O2 /MT /LD /permissive- /utf-8 ^
    /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS ^
    /I"%VHSDK%\inc" ^
    /I"%~dp0src" ^
    /I"%~dp0src\asi" ^
    /Fo"%~dp0build\asi_obj\\" ^
    "%~dp0src\StarData.cpp" ^
    "%~dp0src\asi\StarCatalog.cpp" ^
    "%~dp0src\asi\StarSpawner.cpp" ^
    "%~dp0src\asi\StarRadio.cpp" ^
    "%~dp0src\asi\StarHandling.cpp" ^
    "%~dp0src\asi\StarSandbox.cpp" ^
    "%~dp0src\asi\StarBlips.cpp" ^
    "%~dp0src\asi\StarBodyguards.cpp" ^
    "%~dp0src\asi\StarLoadouts.cpp" ^
    "%~dp0src\asi\StarNativeEngine.cpp" ^
    "%~dp0src\asi\StarAsiMain.cpp" ^
    /link /LIBPATH:"%~dp0build" ViceHook.lib user32.lib gdi32.lib /OUT:"%~dp0build\Star.asi"

exit /b %ERRORLEVEL%
