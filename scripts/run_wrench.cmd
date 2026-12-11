@echo off
setlocal
pushd "%~dp0.."
set "WRENCH=build\windows-gcc-debug\editor\wrench\wrench.exe"
if not exist "%WRENCH%" (
    echo Wrench not found at %WRENCH%. Run scripts\build_windows.ps1 first.
    popd
    exit /b 1
)
start "" "%WRENCH%" %*
popd
exit /b 0
