@echo off
rem Builds the single-file native Win32 C++20 installer (UnboundSetup.exe, x64).
rem Usage:
rem   installer\build.bat <dinput8.dll> <dxvk_d3d9.dll> [unbound.ini] [output.exe] [city.exe]
rem   Build the separate sound library first. See tools/openal/README.md.
rem   city.exe defaults to the one beside dinput8.dll.
rem Defaults:
rem   unbound.ini -> repo root unbound.ini
rem   output.exe  -> build\installer\UnboundSetup.exe
setlocal enabledelayedexpansion

set "INST_DIR=%~dp0"
if "%INST_DIR:~-1%"=="\" set "INST_DIR=%INST_DIR:~0,-1%"
for %%I in ("%INST_DIR%\..") do set "REPO_DIR=%%~fI"

set "P_DINPUT8=%~1"
set "P_DXVK=%~2"
set "P_INI=%~3"
set "OUT_EXE=%~4"
set "P_CITY=%~5"
if not defined P_CITY set "P_CITY=%~dp1city.exe"

if "%P_DINPUT8%"=="" goto :usage
if "%P_DXVK%"=="" goto :usage
if "%P_INI%"=="" set "P_INI=%REPO_DIR%\unbound.ini"
if "%OUT_EXE%"=="" set "OUT_EXE=%REPO_DIR%\build\installer\UnboundSetup.exe"

for %%F in ("%P_DINPUT8%") do set "P_DINPUT8=%%~fF"
for %%F in ("%P_DXVK%") do set "P_DXVK=%%~fF"
for %%F in ("%P_CITY%") do set "P_CITY=%%~fF"
for %%F in ("%P_INI%") do set "P_INI=%%~fF"
for %%F in ("%OUT_EXE%") do (
    set "OUT_EXE=%%~fF"
    set "OUT_DIR=%%~dpF"
)
if "%OUT_DIR:~-1%"=="\" set "OUT_DIR=%OUT_DIR:~0,-1%"

if not exist "%P_DINPUT8%" (echo ERROR: dinput8.dll not found: "%P_DINPUT8%" & exit /b 1)
if not exist "%P_DXVK%" (echo ERROR: d3d9.dll ^(DXVK^) not found: "%P_DXVK%" & exit /b 1)
if not exist "%P_CITY%" (echo ERROR: city.exe not found: "%P_CITY%" & exit /b 1)
if not exist "%P_INI%" (echo ERROR: unbound.ini not found: "%P_INI%" & exit /b 1)

set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSW%" (echo ERROR: vswhere.exe not found & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
if "%VS%"=="" (echo ERROR: Visual Studio Build Tools not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1 || (echo ERROR: failed to initialize x64 compiler & exit /b 1)

set "OBJ_DIR=%OUT_DIR%\_obj"
if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%OUT_DIR%\symbols" mkdir "%OUT_DIR%\symbols"

if not defined UNBOUND_PYTHON set "UNBOUND_PYTHON=python"
set "TEST_INPUT="
if /i "%~6"=="test" set "TEST_INPUT=test"
"%UNBOUND_PYTHON%" "%REPO_DIR%\tools\notices.py" "%OBJ_DIR%\LICENSES.txt" %TEST_INPUT% || exit /b 1

rem Escape backslashes for rc.exe string literals.
set "RC_DINPUT8=%P_DINPUT8:\=\\%"
set "RC_DXVK=%P_DXVK:\=\\%"
set "RC_CITY=%P_CITY:\=\\%"
set "RC_INI=%P_INI:\=\\%"
set "RC_INST=%INST_DIR:\=\\%"
set "RC_OBJ=%OBJ_DIR:\=\\%"

> "%OBJ_DIR%\payload.rc" (
    echo IDR_PAYLOAD_DINPUT8 RCDATA "!RC_DINPUT8!"
    echo IDR_PAYLOAD_DXVK    RCDATA "!RC_DXVK!"
    echo IDR_PAYLOAD_SOUND   RCDATA "!RC_OBJ!\\OpenAL32.dll"
    echo IDR_FSR4_LOADER     RCDATA "!RC_OBJ!\\amd_fidelityfx_loader_vk.dll"
    echo IDR_FSR4_UPSCALER   RCDATA "!RC_OBJ!\\amd_fidelityfx_upscaler_vk.dll"
    echo IDR_FSR4_HELPER     RCDATA "!RC_OBJ!\\upscale64.exe"
    echo IDR_FSR4_HASHES     RCDATA "!RC_OBJ!\\fsr4.sha256"
    echo IDR_PAYLOAD_CONFIG  RCDATA "!RC_INST!\\sound.conf"
    echo IDR_PAYLOAD_CITY    RCDATA "!RC_CITY!"
    echo IDR_PAYLOAD_INI     RCDATA "!RC_INI!"
    echo IDR_PAYLOAD_LICENCES RCDATA "!RC_OBJ!\\LICENSES.txt"
)

call "%INST_DIR%\version.bat" || exit /b 1
powershell.exe -NoProfile -NonInteractive -Command "$ErrorActionPreference='Stop'; [IO.File]::WriteAllText(($env:OBJ_DIR+'\setup.generated.manifest'), [IO.File]::ReadAllText(($env:INST_DIR+'\installer.manifest')).Replace('@VERSION@', $env:APP_VERSION))" || exit /b 1
rc /nologo /d RC_VERSION=%RC_VERSION% /i "%INST_DIR%" /i "%OBJ_DIR%" /fo "%OBJ_DIR%\installer.res" "%INST_DIR%\installer.rc" || exit /b 1

set "TEST_DEF="
if /i "%~6"=="test" set "TEST_DEF=/DUB_INSTALLER_TEST"
cl /nologo /std:c++20 /utf-8 /O2 /Oi /MT /EHsc /W4 /WX- /MP /Z7 /DNDEBUG /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS %TEST_DEF% ^
   /I"%INST_DIR%" /Fo"%OBJ_DIR%\\" /Fd"%OBJ_DIR%\vc.pdb" ^
   "%INST_DIR%\util.cpp" ^
   "%INST_DIR%\ini_merge.cpp" ^
   "%INST_DIR%\manifest.cpp" ^
   "%INST_DIR%\detect.cpp" ^
   "%INST_DIR%\engine.cpp" ^
   "%INST_DIR%\ui.cpp" ^
   "%INST_DIR%\main.cpp" ^
   "%OBJ_DIR%\installer.res" ^
   /link /SUBSYSTEM:WINDOWS /DEBUG /INCREMENTAL:NO /PDBALTPATH:UnboundSetup.pdb /PDBSTRIPPED:"%OUT_DIR%\symbols\UnboundSetup.pdb" /OPT:REF /OPT:ICF /OUT:"%OUT_EXE%" ^
   kernel32.lib user32.lib gdi32.lib gdiplus.lib comctl32.lib shell32.lib ole32.lib oleacc.lib uuid.lib advapi32.lib bcrypt.lib dwmapi.lib uxtheme.lib version.lib || exit /b 1

echo built "%OUT_EXE%"
exit /b 0

:usage
echo Usage: installer\build.bat ^<dinput8.dll^> ^<dxvk_d3d9.dll^> [unbound.ini] [output.exe] [city.exe]
exit /b 1
