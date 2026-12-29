@echo off
rem Read the same version as the proxy and installer C++ sources.
set "APP_VERSION="
for /f "usebackq tokens=2,3" %%k in ("%~dp0..\src\core\version.h") do if "%%k"=="UB_VERSION" set "APP_VERSION=%%~l"
if not defined APP_VERSION exit /b 1
set "RC_VERSION=%APP_VERSION:.=,%,0"
exit /b 0
