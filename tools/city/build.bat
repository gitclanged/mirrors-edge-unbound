@echo off
setlocal
rem build.bat <source without .cpp> <output folder> [output name]      64-bit console program
set "NAME=%~3"
if not defined NAME set "NAME=%~1"
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1
if errorlevel 1 exit /b 1
if not exist "%~2" mkdir "%~2"
set "RESOURCE="
if /i not "%NAME%"=="city" goto compile
call "%~dp0..\..\installer\version.bat" || exit /b 1
set RESOURCE="%~2\city.res"
rc /nologo /d RC_VERSION=%RC_VERSION% /i "%~dp0..\..\src\core" /fo %RESOURCE% "%~dp0city.rc" || exit /b 1
:compile
cl /nologo /D_CRT_SECURE_NO_WARNINGS /std:c++20 /EHsc /O2 /MT /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo"%~2\%NAME%.obj" /Fe"%~2\%NAME%.exe" "%~dp0%~1.cpp" %RESOURCE% /link /MANIFEST:EMBED /MANIFESTINPUT:"%~dp0utf8.manifest"
exit /b %errorlevel%
