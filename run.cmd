@echo off
setlocal
pushd "%~dp0" || exit /b 1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1" %*
if errorlevel 1 (
    popd
    exit /b 1
)
roomsync-web.exe
set "roomsync_status=%ERRORLEVEL%"
popd
exit /b %roomsync_status%
