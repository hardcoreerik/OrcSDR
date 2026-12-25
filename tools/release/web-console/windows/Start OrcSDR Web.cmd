@echo off
rem Starts the OrcSDR web console. Settings are in settings.env next to this file.
rem Close this window to stop it.
setlocal
cd /d "%~dp0"
set "ORCSDR_PORT=3000"
for /f "usebackq tokens=1,* delims==" %%a in (`findstr /b /c:"PORT=" settings.env 2^>nul`) do set "ORCSDR_PORT=%%b"
echo OrcSDR web console: http://127.0.0.1:%ORCSDR_PORT%/
echo Recordings: %LOCALAPPDATA%\OrcSDR\captures  (change in settings.env)
echo Close this window to stop.
start "" /b cmd /c "timeout /t 3 >nul & start "" http://127.0.0.1:%ORCSDR_PORT%/"
"%~dp0runtime\node.exe" --env-file-if-exists="%~dp0settings.env" "%~dp0app\server.mjs"
