@echo off
setlocal
set "SCRIPT_DIR=%~dp0"
if not exist "%SCRIPT_DIR%.venv\Scripts\python.exe" (
    echo [ERROR] Sim\.venv bulunamadi. Once Sim\setup_venv.bat dosyasini calistirin.
    exit /b 1
)
"%SCRIPT_DIR%.venv\Scripts\python.exe" "%SCRIPT_DIR%receive_from_unreal.py" %*
endlocal
