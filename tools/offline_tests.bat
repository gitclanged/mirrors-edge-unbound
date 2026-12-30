@echo off
rem Builds and runs every tests\*_test.cpp after build.bat, then compares every patch with the original game file.
rem A test that needs the game file is skipped without one. Use --headless to omit the tests that need a graphics card.
rem With names it runs only those tests: test.bat sound_test menu_test
setlocal enabledelayedexpansion
cd /d "%~dp0.."
set "FIRSTPATH=%PATH%"
rem The x86 environment may hide Python from game_file.h during Steam discovery.
if not defined UNBOUND_PYTHON for /f "delims=" %%p in ('where python.exe 2^>nul') do if not defined UNBOUND_PYTHON set "UNBOUND_PYTHON=%%p"
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1 || exit /b 1
if not exist build\tests mkdir build\tests
cl /nologo /std:c++20 /O2 /EHsc /c tests\stubs.cpp /Fobuild\tests\stubs.obj || exit /b 1
set /a passed=0,skipped=0,failed=0
set "ONLY=%~1"
if defined ONLY if not "!ONLY:~0,2!"=="--" (
  for %%n in (%*) do call :test %%n
  echo !passed! passed, !skipped! skipped, !failed! failed
  if !failed! neq 0 exit /b 1
  exit /b 0
)
for %%f in (tests\*_test.cpp) do call :test %%~nf "%~1"
call :test installer_look
call :release
rem The x86 compiler environment can hide Git or Python from check.py.
set "PATH=%FIRSTPATH%"
set "PY=python"
where python >nul 2>&1 || set "PY=py -3"
if defined UNBOUND_PYTHON set PY="%UNBOUND_PYTHON%"
%PY% tools\check.py
call :result check.py !errorlevel!
echo !passed! passed, !skipped! skipped, !failed! failed
if !failed! neq 0 exit /b 1
exit /b 0

:test
if "%1"=="installer_look" (
  call tests\installer_look.bat
  call :result installer_look !errorlevel!
  exit /b 0
)
set "linkopt="
for /f "tokens=2* delims= " %%a in ('findstr /b /c:"// link:" tests\%1.cpp') do set "linkopt=%%b"
cl /nologo /std:c++20 /O2 /EHsc /W4 /wd4100 /wd4505 /arch:SSE2 /D_CRT_SECURE_NO_WARNINGS tests\%1.cpp build\tests\stubs.obj /Fobuild\tests\ /Febuild\tests\%1.exe /link /FORCE:MULTIPLE !linkopt! >build\tests\%1.log 2>&1
if errorlevel 1 (
  type build\tests\%1.log
  echo FAILED TO BUILD %1
  set /a failed+=1
  exit /b 0
)
if "%~2"=="--headless" for %%g in (floor_edge_test city_shader_test) do if "%1"=="%%g" (
  echo skipped %1, requires D3D9
  set /a skipped+=1
  exit /b 0
)
rem Tests of real threads and clocks can trip over a stalled computer. A real fault fails all three times.
set "code="
for %%t in (1 2 3) do if not "!code!"=="0" if not "!code!"=="77" (
  if defined code echo try %%t of %1
  build\tests\%1.exe >build\tests\%1.txt
  set "code=!errorlevel!"
  if not "!code!"=="0" type build\tests\%1.txt
)
call :result %1 !code!
exit /b 0

:release
rem Compile the loader again as players get it. The same settings files now have to win against every test override.
if not exist build\tests\release mkdir build\tests\release
cl /nologo /std:c++20 /O2 /EHsc /W4 /wd4100 /wd4505 /arch:SSE2 /D_CRT_SECURE_NO_WARNINGS /DUB_RELEASE tests\preset_upgrade_test.cpp tests\stubs.cpp /Fobuild\tests\release\ /Febuild\tests\release_parts.exe /link /FORCE:MULTIPLE >build\tests\release_parts.log 2>&1
if errorlevel 1 (
  type build\tests\release_parts.log
  echo FAILED TO BUILD release_parts
  set /a failed+=1
  exit /b 0
)
build\tests\release_parts.exe >build\tests\release_parts.txt
set "code=!errorlevel!"
if not "!code!"=="0" type build\tests\release_parts.txt
call :result release_parts !code!
exit /b 0

:result
if "%2"=="77" (
  echo skipped %1
  set /a skipped+=1
) else if "%2"=="0" (
  echo passed %1
  set /a passed+=1
) else (
  echo FAILED %1, exit %2
  set /a failed+=1
)
exit /b 0
