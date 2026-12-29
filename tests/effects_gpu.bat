@echo off
rem effects_gpu.bat dll <name> <folder with src\render>: one version of the drawn effects as build\fx\<name>\fx.dll
rem effects_gpu.bat exe: the program that times and compares them, build\fx\effects_gpu.exe (see tests\effects_gpu.cpp)
setlocal enabledelayedexpansion
cd /d "%~dp0.."
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1
if not exist build\fx mkdir build\fx
if "%1"=="exe" (cl /nologo /std:c++20 /O2 /Zi /MT /EHsc /W4 /arch:SSE2 /D_CRT_SECURE_NO_WARNINGS tests\effects_gpu.cpp /Fobuild\fx\ /Fdbuild\fx\effects_gpu.pdb /Febuild\fx\effects_gpu.exe & exit /b !errorlevel!)
set "O=build\fx\%2"
if not exist %O%\shaders mkdir %O%\shaders
set "FXC="
for /f "delims=" %%x in ('where fxc.exe 2^>nul') do if not defined FXC set "FXC=%%x"
if not defined FXC for /d %%d in ("%ProgramFiles(x86)%\Windows Kits\10\bin\10.*") do if exist "%%d\x86\fxc.exe" set "FXC=%%d\x86\fxc.exe"
for %%s in (%3\src\render\shaders\ao_*.hlsl %3\src\render\shaders\smaa_*.hlsl %3\src\render\shaders\fullscreen_vs.hlsl) do (
  set "NAME=%%~ns"
  set "PROF=ps_3_0"
  if /i "!NAME:~-3!"=="_vs" set "PROF=vs_3_0"
  "!FXC!" /nologo /O3 /T !PROF! /E main /Vn g_sh_!NAME! /Fh "%O%\shaders\!NAME!.h" "%%s" >nul || exit /b 1
)
cl /nologo /std:c++20 /O2 /Zi /Fd%O%\vc.pdb /MT /EHsc /W4 /arch:SSE2 /LD /D_CRT_SECURE_NO_WARNINGS /I%3\src\render /I%O% /Isrc tests\effects_gpu_dll.cpp %3\src\render\ambient.cpp %3\src\render\smooth_edges.cpp /Fo%O%\ /Fe%O%\fx.dll /link kernel32.lib user32.lib || exit /b 1
