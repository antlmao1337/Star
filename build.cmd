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

cl /nologo /std:c++20 /W4 /EHsc /O2 /permissive- /utf-8 ^
    /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
    /I"%~dp0src" ^
    /Fo"%~dp0build\\" ^
    /Fe"%~dp0build\Star.exe" ^
    "%~dp0src\main.cpp" ^
    "%~dp0src\ProcessMemory.cpp" ^
    "%~dp0src\GameWorld.cpp" ^
    "%~dp0src\ModFeatures.cpp" ^
    "%~dp0src\StarData.cpp" ^
    "%~dp0src\MenuUI.cpp" ^
    "%~dp0src\OverlayWindow.cpp" ^
    user32.lib gdi32.lib dwmapi.lib d2d1.lib dwrite.lib ole32.lib winmm.lib ^
    /link /SUBSYSTEM:WINDOWS

exit /b %ERRORLEVEL%
