@echo off
setlocal
cd /d "%~dp0"
set "PYTHONUTF8=1"
set "P4PY=%IDF_PYTHON_ENV_PATH%\Scripts\python.exe"
if not exist "%P4PY%" set "P4PY=C:\Espressif\tools\python\v6.1\venv\Scripts\python.exe"
if not exist "%P4PY%" set "P4PY=python"
"%P4PY%" -B configure.py --gui
if errorlevel 1 (
  echo Use an ESP-IDF 6.1 terminal: python configure.py --gui
  pause
)
endlocal
