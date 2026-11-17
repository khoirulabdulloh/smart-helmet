@echo off
rem ===========================================================================
rem  Starts the Smart Safety Helmet Control Room server and opens the dashboard.
rem  Double-click this file. Close the window (or press Ctrl+C) to stop the server.
rem ===========================================================================
title Smart Safety Helmet - Control Room server
cd /d "%~dp0"

where node >nul 2>nul
if errorlevel 1 (
  echo Node.js was not found. Install Node.js 22.5 or newer from https://nodejs.org
  pause
  exit /b 1
)

if not exist node_modules (
  echo First run: installing dependencies...
  call npm install
  if errorlevel 1 (
    echo npm install failed.
    pause
    exit /b 1
  )
)

rem Open the dashboard in the default browser a few seconds after the server starts
start "" /b cmd /c "timeout /t 5 /nobreak >nul & start http://localhost:8091"

echo.
echo Starting the server. Dashboard: http://localhost:8091  (Control Room tab)
echo Password: controlRoomPassword in server\config.json
echo.
call npm start

echo.
echo The server stopped.
pause
