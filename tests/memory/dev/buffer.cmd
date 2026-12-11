@echo off
rem Float dev build: one YouTube video kept playing with smaller buffers and a 480p cap (#13 P3, see README-dev.txt).
rem   buffer.cmd               YouTube (Big Buck Bunny), 6 minutes each
rem   buffer.cmd 10 "URL"      the video at URL, 10 minutes each
rem Five runs: Float's defaults, MediaBufferMB=32 / 48, BufferAhead=15, MaxVideoHeight=480.
setlocal
cd /d "%~dp0"
powershell -NoProfile -Command "Get-ChildItem -Recurse | Unblock-File" >nul 2>nul
set PS=powershell
where pwsh >nul 2>nul && set PS=pwsh
set MIN=%~1
if "%MIN%"=="" set MIN=6
set CONFIGS=default,default+mse32,default+mse48,default+ahead15,default+maxh480
if "%~2"=="" (
  %PS% -NoProfile -ExecutionPolicy Bypass -File "tests\memory\run.ps1" -Exe "Float.exe" -Out "results-buffer" -Online -Minutes %MIN% -Scenarios youtube -Configs %CONFIGS% -Budget none
) else (
  %PS% -NoProfile -ExecutionPolicy Bypass -File "tests\memory\run.ps1" -Exe "Float.exe" -Out "results-buffer" -Minutes %MIN% -Url "%~2" -Scenarios custom -Configs %CONFIGS% -Budget none
)
if exist "results-buffer\results.md" start "" notepad "results-buffer\results.md"
pause
