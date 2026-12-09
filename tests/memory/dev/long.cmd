@echo off
rem Float dev build: memory while one video keeps playing (see README-dev.txt).
rem   long.cmd               YouTube (Big Buck Bunny, 10 min), measured for 9 minutes
rem   long.cmd 30 "URL"      the video at URL, measured for 30 minutes
rem Each twice: Float's defaults, and MediaBufferMB=0 (played video kept up to 150 MB).
setlocal
cd /d "%~dp0"
powershell -NoProfile -Command "Get-ChildItem -Recurse | Unblock-File" >nul 2>nul
set PS=powershell
where pwsh >nul 2>nul && set PS=pwsh
set MIN=%~1
if "%MIN%"=="" set MIN=9
if "%~2"=="" (
  %PS% -NoProfile -ExecutionPolicy Bypass -File "tests\memory\run.ps1" -Exe "Float.exe" -Out "results-long" -Online -Minutes %MIN% -Scenarios youtube -Configs default,default+mse0 -Budget none
) else (
  %PS% -NoProfile -ExecutionPolicy Bypass -File "tests\memory\run.ps1" -Exe "Float.exe" -Out "results-long" -Minutes %MIN% -Url "%~2" -Scenarios custom -Configs default,default+mse0 -Budget none
)
if exist "results-long\results.md" start "" notepad "results-long\results.md"
pause
