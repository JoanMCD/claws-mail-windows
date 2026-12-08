@echo off
rem Runs a command inside the MSYS2 UCRT64 build environment.
rem Usage: msys.bat "bash windows/scripts/build.sh par all"
set MSYSTEM=UCRT64
set CHERE_INVOKING=1
"C:\dev\claws-msys64\usr\bin\bash.exe" -lc %*
