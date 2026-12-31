@echo off
rem Builds upscale64.exe (64-bit windowless Vulkan upscaler helper for FSR 4, DLSS, XeSS).
rem Usage: tools\upscale\helper\build.bat [out-dir] [release]
rem Pass external SDK root via UPSCALE_KITS, Vulkan include via VULKAN_INCLUDE, glslang via GLSLANG.
setlocal
cd /d "%~dp0..\..\.."
set "OUT=%~1"
if "%OUT%"=="" set "OUT=build"
if not exist "%OUT%" mkdir "%OUT%" || exit /b 1
if not exist "%OUT%\upscale_obj" mkdir "%OUT%\upscale_obj" || exit /b 1

set "DEFS="
if /i "%~2"=="release" set "DEFS=/DUB_RELEASE"
rem The extra providers require a separate build until validated on their target cards.
if /i "%~3"=="extras" set "DEFS=%DEFS% /DUB_UPSCALE_EXPERIMENTAL"

set "KITS=%UPSCALE_KITS%"
if "%KITS%"=="" set "KITS=build\kits"

set "FSR4_API_INC=%KITS%\fsr4-2.4.0\Kits\FidelityFX\api\include"
set "FSR4_UPS_INC=%KITS%\fsr4-2.4.0\Kits\FidelityFX\upscalers\include"
if not exist "%FSR4_API_INC%\ffx_api.h" (
  set "FSR4_API_INC=%KITS%\fsr4\api\include"
  set "FSR4_UPS_INC=%KITS%\fsr4\upscalers\include"
)

if not exist "%FSR4_API_INC%\ffx_api.h" (echo ERROR: Set UPSCALE_KITS to the folder containing fsr4-2.4.0. Missing FidelityFX API headers. & exit /b 1)
if not exist "%FSR4_UPS_INC%\ffx_upscale.h" (echo ERROR: Missing FidelityFX 2.4.0 upscaler headers in UPSCALE_KITS. & exit /b 1)

set "XESS_INC=%KITS%\xess-3.0.2\sdk\inc"
if not exist "%XESS_INC%\xess\xess_vk.h" set "XESS_INC=%KITS%\xess\inc"

set "DLSS_INC=%KITS%\dlss-310.9.16\include"
set "DLSS_LIB=%KITS%\dlss-310.9.16\lib\Windows_x86_64\x64\nvsdk_ngx_s.lib"
if not exist "%DLSS_INC%\nvsdk_ngx_vk.h" (
  set "DLSS_INC=%KITS%\dlss\include"
  set "DLSS_LIB=%KITS%\dlss\lib\Windows_x86_64\x64\nvsdk_ngx_s.lib"
)

if /i not "%~3"=="extras" set "DLSS_LIB="

set "NGX_LINK="
if defined DLSS_LIB set NGX_LINK="%DLSS_LIB%"
set "VK_INC=%VULKAN_INCLUDE%"
if "%VK_INC%"=="" if defined VULKAN_SDK set "VK_INC=%VULKAN_SDK%\Include"
if "%VK_INC%"=="" set "VK_INC=%KITS%\vulkan"

if not exist "%VK_INC%\vulkan\vulkan.h" (echo ERROR: Set VULKAN_INCLUDE to the Vulkan headers directory. & exit /b 1)
set "GLSL=%GLSLANG%"
if "%GLSL%"=="" for /f "delims=" %%g in ('where glslang.exe 2^>nul') do if not defined GLSL set "GLSL=%%g"
if "%GLSL%"=="" if exist "%KITS%\glslang.exe" set "GLSL=%KITS%\glslang.exe"
if "%GLSL%"=="" (echo no glslang.exe found & exit /b 1)

"%GLSL%" --quiet -V --vn g_spv_commit_latch -o "%OUT%\upscale_obj\commit_latch_spv.h" tools\upscale\helper\shaders\commit_latch.comp || exit /b 1

set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo no Visual Studio found & exit /b 1)

call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1 || (echo no x64 compiler & exit /b 1)
cl /nologo /std:c++20 /EHsc /O2 /Oi /MT /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS %DEFS% ^
  /I"tools\upscale" /I"%VK_INC%" /I"%FSR4_API_INC%" /I"%FSR4_UPS_INC%" /I"%XESS_INC%" /I"%DLSS_INC%" /I"%OUT%\upscale_obj" ^
  /Fo"%OUT%\upscale_obj\upscale64.obj" /Fe"%OUT%\upscale64.exe" tools\upscale\helper\upscale64.cpp ^
  %NGX_LINK% ^
  kernel32.lib user32.lib advapi32.lib ole32.lib shell32.lib ^
  /link /SUBSYSTEM:WINDOWS /INCREMENTAL:NO /OPT:REF /OPT:ICF /PDBALTPATH:upscale64.pdb || exit /b 1

echo built %OUT%\upscale64.exe
exit /b 0
