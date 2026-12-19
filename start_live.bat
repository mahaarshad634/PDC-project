@echo off
setlocal
cd /d "%~dp0"

set "SERVER_IP=%~1"
if not defined SERVER_IP set "SERVER_IP=127.0.0.1"

where g++ >nul 2>nul
if errorlevel 1 (
    echo g++ was not found. Install MSYS2 UCRT64 and add its bin folder to PATH.
    pause
    exit /b 1
)

echo Building the weather server...
g++ -std=c++17 -Wall -Wextra -Wpedantic -O2 server.cpp -o server.exe -lws2_32
if errorlevel 1 (
    echo Server build failed.
    pause
    exit /b 1
)

start "Smart Weather Server" /D "%~dp0" "%~dp0server.exe"
timeout /t 2 /nobreak >nul

where py >nul 2>nul
if not errorlevel 1 (
    py -3 live_client.py "%SERVER_IP%"
) else (
    python live_client.py "%SERVER_IP%"
)

pause
