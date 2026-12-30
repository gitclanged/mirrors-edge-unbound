@echo off
rem Builds dinput8.dll (x86) and city.exe (x64). An argument picks another output folder. Needs Visual Studio 2022 or its Build Tools with the C++ workload.
rem build.bat <folder> release   omits the test tools. Needs Python 3.
setlocal enabledelayedexpansion
cd /d "%~dp0"
set "B=%~1"
if "%B%"=="" set "B=build"
set "MODE=test"
set "DEFS="
set "PUBLIC_SYMBOLS="
if not "%~2"=="" if /i not "%~2"=="release" (echo Usage: build.bat [folder] [release] & exit /b 1)
if /i "%~2"=="release" (
  set "MODE=release"
  if not exist "%B%\symbols" mkdir "%B%\symbols" || exit /b 1
  set PUBLIC_SYMBOLS=/PDBSTRIPPED:"%B%\symbols\dinput8.pdb"
  set "DEFS=/DUB_RELEASE"
  set "PY=python"
  where python >nul 2>&1 || set "PY=py -3"
  if defined UNBOUND_PYTHON set PY="%UNBOUND_PYTHON%"
  !PY! tools\parts_check.py --prepare "%B%" || exit /b 1
)
setlocal
if "%MODE%"=="release" (
  set "CL=/Z7 /Iinstaller /FIcity_release.h"
  set LINK=/DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF /PDBALTPATH:city.pdb /PDBSTRIPPED:"%B%\symbols\city.pdb"
)
call tools\city\build.bat main "%B%" city || exit /b 1
endlocal
echo built %B%\city.exe
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1 || (echo no compiler & exit /b 1)
if not exist "%B%\obj" mkdir "%B%\obj"
call installer\version.bat || exit /b 1
rc /nologo /d RC_VERSION=%RC_VERSION% /i src\core /fo "%B%\obj\dinput8.res" src\core\dinput8.rc || exit /b 1
if exist src\render\shaders\*.hlsl (
  if not exist "%B%\shaders" mkdir "%B%\shaders"
  set "FXC="
  for /f "delims=" %%x in ('where fxc.exe 2^>nul') do if not defined FXC set "FXC=%%x"
  if not defined FXC for /d %%d in ("%ProgramFiles(x86)%\Windows Kits\10\bin\10.*") do if exist "%%d\x86\fxc.exe" set "FXC=%%d\x86\fxc.exe"
  if not defined FXC (echo no fxc.exe & exit /b 1)
  for %%s in (src\render\shaders\*.hlsl) do (
    set "NAME=%%~ns"
    set "PROF=ps_3_0"
    if /i "!NAME:~-3!"=="_vs" set "PROF=vs_3_0"
    "!FXC!" /nologo /O3 /T !PROF! /E main /Vn g_sh_!NAME! /Fh "%B%\shaders\!NAME!.h" "%%s" || exit /b 1
  )
)
rem Response file also keeps long absolute paths out of cmd's command length limit.
> "%B%\obj\proxy.rsp" echo "%B%\obj\dinput8.res"
for /d %%d in (src\*) do (
  set "SKIP="
  if "%MODE%"=="release" if /i "%%~nxd"=="harness" set "SKIP=1"
  if not defined SKIP if exist "%%d\*.cpp" (
    if not exist "%B%\obj\%%~nxd" mkdir "%B%\obj\%%~nxd"
    set "SOURCES="
    for %%f in ("%%d\*.cpp") do (
      set "SOURCE=%%f"
      if "%MODE%"=="release" for %%r in (rate\engine62.cpp rate\engine62_scene.cpp) do if /i "%%~nxd\%%~nxf"=="%%r" set "SOURCE=%B%\release-src\%%r"
      set SOURCES=!SOURCES! "!SOURCE!"
      >> "%B%\obj\proxy.rsp" echo "%B%\obj\%%~nxd\%%~nf.obj"
    )
    cl /nologo /c /std:c++20 /O2 /Oi /MT /EHsc /W4 /WX- /wd4100 /wd4201 /arch:SSE2 /Zi /MP /DNDEBUG %DEFS% /D_CRT_SECURE_NO_WARNINGS /I"%%d" /Isrc /I"%B%" /Fo"%B%\obj\%%~nxd\\" /Fd"%B%\obj\vc.pdb" !SOURCES! || exit /b 1
  )
)
rem The Opus encoder for the wireless DualSense speaker. pad_test and the tests link the same library.
call third_party\opus\build.bat "%B%\obj" || exit /b 1
cl /nologo /c /O2 /Oi /MT /W4 /WX- /arch:SSE2 /Zi /MP /DNDEBUG /Fo"%B%\obj\\" /Fd"%B%\obj\vc.pdb" third_party\minhook\src\buffer.c third_party\minhook\src\hook.c third_party\minhook\src\trampoline.c third_party\minhook\src\hde\hde32.c || exit /b 1
link /nologo /DLL /DEF:src\core\dinput8.def /OUT:"%B%\dinput8.dll" /IMPLIB:"%B%\dinput8.lib" /PDB:"%B%\dinput8.pdb" /PDBALTPATH:dinput8.pdb %PUBLIC_SYMBOLS% /DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF @"%B%\obj\proxy.rsp" "%B%\obj\buffer.obj" "%B%\obj\hook.obj" "%B%\obj\trampoline.obj" "%B%\obj\hde32.obj" "%B%\obj\opus.lib" kernel32.lib user32.lib winmm.lib advapi32.lib || exit /b 1
> "%B%\obj\mode.txt" echo %MODE%
echo built %B%\dinput8.dll
