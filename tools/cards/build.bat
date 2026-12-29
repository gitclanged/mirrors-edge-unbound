@echo off
setlocal
cd /d "%~dp0..\.."
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1 || exit /b 1
if not exist build\cards mkdir build\cards
cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /D_CRT_SECURE_NO_WARNINGS tools\cards\cards.cpp /Fobuild\cards\ /Febuild\cards\cards.exe user32.lib gdi32.lib || exit /b 1
echo built build\cards\cards.exe
