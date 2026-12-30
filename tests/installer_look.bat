@echo off
rem Hidden interaction tests. Pass --pictures to also write build\installer_look\*.png.
setlocal
cd /d "%~dp0.."
set "OUT=build\tests\installer_look"
set "O=%OUT%\_obj"
rem Use the real resources and engine with tiny dummy payloads. No game, renderer or sound build needed.
set "DUMMY=installer\sound.conf"
call installer\build.bat "%DUMMY%" "%DUMMY%" unbound.ini "%OUT%\setup.exe" "%DUMMY%" test || exit /b 1
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1 || exit /b 1
if "%~1"=="--pictures" if not exist build\installer_look mkdir build\installer_look
cl /nologo /std:c++20 /utf-8 /MT /EHsc /W4 /WX /DUNICODE /D_UNICODE /Fo"%O%\look.obj" tests\installer_look.cpp ^
   "%O%\util.obj" "%O%\ini_merge.obj" "%O%\manifest.obj" "%O%\detect.obj" "%O%\engine.obj" "%O%\installer.res" ^
   /link /SUBSYSTEM:CONSOLE /OUT:%OUT%\look.exe kernel32.lib user32.lib gdi32.lib gdiplus.lib ^
   comctl32.lib shell32.lib ole32.lib oleacc.lib oleaut32.lib uuid.lib advapi32.lib bcrypt.lib version.lib || exit /b 1
"%OUT%\look.exe" %*
exit /b %errorlevel%
