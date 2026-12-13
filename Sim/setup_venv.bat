@echo off
setlocal
set "SCRIPT_DIR=%~dp0"

where py >nul 2>nul
if %errorlevel%==0 (
    py -3 -m venv "%SCRIPT_DIR%.venv"
) else (
    python -m venv "%SCRIPT_DIR%.venv"
)

if errorlevel 1 (
    echo [ERROR] Python 3 bulunamadi. Lutfen Python 3.10+ kurup PATH'e ekleyin.
    exit /b 1
)

"%SCRIPT_DIR%.venv\Scripts\python.exe" -m pip install --upgrade pip
"%SCRIPT_DIR%.venv\Scripts\python.exe" -m pip install -r "%SCRIPT_DIR%requirements.txt"
if errorlevel 1 (
    echo [ERROR] Paket kurulumu basarisiz oldu.
    exit /b 1
)

echo.
echo [OK] Sim\.venv hazir!
endlocal
