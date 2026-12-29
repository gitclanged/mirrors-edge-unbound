@echo off
rem Every offline test and the comparison of all patches with the game file. The work is in tools\offline_tests.bat.
call "%~dp0tools\offline_tests.bat" %*
exit /b %errorlevel%
