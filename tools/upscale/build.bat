@echo off
rem Builds bridge_test_x86.exe and bridge_test_x64.exe.
rem Pass external SDK root via UPSCALE_KITS (or arg 2), Vulkan include via VULKAN_INCLUDE, glslang via GLSLANG.
setlocal
cd /d "%~dp0..\.."
set "OUT=%~1"
if "%OUT%"=="" set "OUT=build\upscale"
if not exist "%OUT%" mkdir "%OUT%" || exit /b 1

set "KITS=%~2"
if "%KITS%"=="" set "KITS=%UPSCALE_KITS%"
if "%KITS%"=="" set "KITS=build\kits"

set "FSR4_INC=%KITS%\fsr4-2.4.0\Kits\FidelityFX\api\include"
if not exist "%FSR4_INC%\ffx_api.h" set "FSR4_INC=%KITS%\fsr4\api\include"
set "XESS_INC=%KITS%\xess-3.0.2\sdk\inc"
if not exist "%XESS_INC%\xess\xess_vk.h" set "XESS_INC=%KITS%\xess\inc"
set "DLSS_INC=%KITS%\dlss-310.9.16\include"
set "DLSS_LIB=%KITS%\dlss-310.9.16\lib\Windows_x86_64\x64\nvsdk_ngx_s.lib"
if not exist "%DLSS_INC%\nvsdk_ngx_vk.h" (
  set "DLSS_INC=%KITS%\dlss\include"
  set "DLSS_LIB=%KITS%\dlss\lib\Windows_x86_64\x64\nvsdk_ngx_s.lib"
)

set "VK_INC=%VULKAN_INCLUDE%"
if "%VK_INC%"=="" if defined VULKAN_SDK set "VK_INC=%VULKAN_SDK%\Include"
if "%VK_INC%"=="" set "VK_INC=%KITS%\vulkan"

set "GLSL=%GLSLANG%"
if "%GLSL%"=="" for /f "delims=" %%g in ('where glslang.exe 2^>nul') do if not defined GLSL set "GLSL=%%g"
if "%GLSL%"=="" if exist "%KITS%\glslang.exe" set "GLSL=%KITS%\glslang.exe"
if "%GLSL%"=="" (echo no glslang.exe found & exit /b 1)

set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo no Visual Studio found & exit /b 1)

if exist tools\upscale\shaders\*.comp (
  for %%s in (tools\upscale\shaders\*.comp) do (
    "%GLSL%" -V --vn g_spv_%%~ns -o "%OUT%\%%~ns_spv.h" "%%s" || exit /b 1
  )
)

setlocal
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1 || (echo no x86 compiler & exit /b 1)
cl /nologo /std:c++20 /EHsc /O2 /Oi /MT /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS ^
  /I"%VK_INC%" /I"%OUT%" ^
  /Fo"%OUT%\bridge_test_x86.obj" /Fe"%OUT%\bridge_test_x86.exe" tools\upscale\bridge_test.cpp ^
  kernel32.lib user32.lib advapi32.lib /link /INCREMENTAL:NO || exit /b 1
endlocal

setlocal
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1 || (echo no x64 compiler & exit /b 1)
cl /nologo /std:c++20 /EHsc /O2 /Oi /MT /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS ^
  /I"%VK_INC%" /I"%FSR4_INC%" /I"%XESS_INC%" /I"%DLSS_INC%" /I"%OUT%" ^
  /Fo"%OUT%\bridge_test_x64.obj" /Fe"%OUT%\bridge_test_x64.exe" tools\upscale\bridge_test.cpp ^
  "%DLSS_LIB%" ^
  kernel32.lib user32.lib advapi32.lib ole32.lib shell32.lib /link /INCREMENTAL:NO || exit /b 1
endlocal

echo built %OUT%\bridge_test_x86.exe and %OUT%\bridge_test_x64.exe
exit /b 0
