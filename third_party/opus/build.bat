@echo off
rem The CELT part of libopus 1.6.1. Only SigProc_FIX.h is a stand-in, the rest is unmodified. Builds <folder>\opus.lib inside an x86 compiler environment.
if not exist "%~1\opus" mkdir "%~1\opus"
cl /nologo /c /O2 /Oi /MT /W3 /wd4244 /wd4305 /arch:SSE2 /Z7 /MP /DNDEBUG /DOPUS_BUILD /DUSE_ALLOCA /DHAVE_LRINT /DHAVE_LRINTF /DPACKAGE_VERSION=\"1.6.1\" /Fo"%~1\opus\\" "%~dp0*.c" || exit /b 1
lib /nologo /out:"%~1\opus.lib" "%~1\opus\*.obj" || exit /b 1
