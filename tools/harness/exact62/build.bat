@echo off
rem Run build.bat at the repository root first. Neither output is a player DLL.
setlocal enabledelayedexpansion
cd /d "%~dp0..\..\.."
set "B=build\exact62"
if not exist build\obj\harness\play.obj exit /b 1
for %%d in (reference candidate) do if not exist "%B%\%%d" mkdir "%B%\%%d" || exit /b 1
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1 || exit /b 1
cl /nologo /c /std:c++20 /O2 /MT /EHsc /W4 /WX /wd4100 /wd4201 /arch:SSE2 /DNDEBUG /Isrc /Fo"%B%\\" tools\harness\exact62\capture.cpp tools\harness\exact62\reference.cpp tools\harness\exact62\frames.cpp || exit /b 1
set "common=/nologo /DLL /DEF:src\core\dinput8.def /OPT:REF /OPT:ICF %B%\capture.obj %B%\frames.obj build\obj\buffer.obj build\obj\hook.obj build\obj\trampoline.obj build\obj\hde32.obj kernel32.lib user32.lib winmm.lib advapi32.lib"
> "%B%\reference.rsp" (
  echo %B%\reference.obj
  for %%m in (dllmain core viewport script step_hooks) do echo build\obj\core\%%m.obj
  for %%m in (events start) do echo build\obj\harness\%%m.obj
)
findstr /i /v /l "harness\play.obj" build\obj\proxy.rsp > "%B%\candidate.rsp" || exit /b 1
for %%d in (reference candidate) do link %common% /OUT:%B%\%%d\dinput8.dll @"%B%\%%d.rsp" || exit /b 1
