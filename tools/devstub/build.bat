@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1
if not exist ..\..\build mkdir ..\..\build
cl /nologo /O1 /MT /LD stub.cpp /Fo..\..\build\ /link /DEF:..\..\src\core\dinput8.def /OUT:..\..\build\devstub.dll /IMPLIB:..\..\build\devstub.lib kernel32.lib >nul || exit /b 1
echo built devstub
if /i not "%~1"=="test" exit /b 0
cl /nologo /O2 /EHsc /std:c++20 /MT test.cpp /Fo..\..\build\ /Fe..\..\build\devstub_test.exe /link shell32.lib || exit /b 1
cd ..\..
build\devstub_test.exe "%~2"
exit /b %errorlevel%
