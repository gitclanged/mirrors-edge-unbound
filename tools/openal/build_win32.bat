@echo off
rem Apply the published fix to a clean OpenAL Soft 1.25.2 checkout.
setlocal
if "%~2"=="" (echo Usage: build_win32.bat source-dir output-dir & exit /b 1)
set "SRC=%~f1"
set "OUT=%~f2"
set "REV="
set "FIX=%~dp0openal-soft-1.25.2-spatial-crash.patch"
for /f %%h in ('git -C "%SRC%" rev-parse HEAD') do set "REV=%%h"
if not "%REV:~0,7%"=="b2c48f7" (echo Expected OpenAL Soft 1.25.2, commit b2c48f7 & exit /b 1)
git -C "%SRC%" apply --ignore-space-change --check --reverse "%FIX%" >nul 2>&1 || git -C "%SRC%" apply --ignore-space-change "%FIX%" || exit /b 1
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1 || exit /b 1
set "PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
cmake -S "%SRC%" -B "%OUT%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DFORCE_STATIC_VCRT=ON -DALSOFT_UTILS=OFF -DALSOFT_EXAMPLES=OFF -DALSOFT_TESTS=OFF -DALSOFT_INSTALL=OFF -DALSOFT_REQUIRE_WASAPI=ON -DALSOFT_REQUIRE_SSE2=ON -DALSOFT_EMBED_HRTF_DATA=ON || exit /b 1
cmake --build "%OUT%" -j 8 || exit /b 1
powershell.exe -NoProfile -NonInteractive -Command "$ErrorActionPreference='Stop'; (Get-FileHash -LiteralPath ($env:OUT+'\OpenAL32.dll')).Hash | Set-Content -Encoding ASCII -LiteralPath ($env:OUT+'\OpenAL32.sha256')" || exit /b 1
