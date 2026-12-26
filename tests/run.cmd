@echo off
setlocal
cd /d "%~dp0.."
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist "build\tests\inc" mkdir "build\tests\inc"
copy /y "sdk\vicehook\inc\*.h" "build\tests\inc\" >nul || exit /b 1
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; $file='build\tests\inc\main.h'; (Get-Content -LiteralPath $file -Raw -Encoding UTF8).Replace('__declspec(dllimport)','') | Set-Content -LiteralPath $file -Encoding UTF8" || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_CRT_SECURE_NO_WARNINGS ^
  /Ibuild\tests\inc /Isrc /Isrc\asi /Fobuild\tests\ /Febuild\tests\OverlayTests.exe ^
  tests\OverlayTests.cpp src\StarData.cpp src\asi\StarCatalog.cpp src\asi\StarNativeEngine.cpp src\asi\StarSpawner.cpp ^
  src\asi\StarRadio.cpp src\asi\StarHandling.cpp src\asi\StarSandbox.cpp src\asi\StarBlips.cpp src\asi\StarBodyguards.cpp src\asi\StarLoadouts.cpp ^
  /link user32.lib gdi32.lib || exit /b 1
build\tests\OverlayTests.exe
exit /b %ERRORLEVEL%
