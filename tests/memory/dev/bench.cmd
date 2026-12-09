@echo off
rem Float dev build: measures playback memory on this PC (see README-dev.txt).
rem Extra arguments go to run.ps1, e.g.  bench.cmd -Configs default
setlocal
cd /d "%~dp0"
powershell -NoProfile -Command "Get-ChildItem -Recurse | Unblock-File" >nul 2>nul
set PS=powershell
where pwsh >nul 2>nul && set PS=pwsh
%PS% -NoProfile -ExecutionPolicy Bypass -File "tests\memory\run.ps1" -Exe "Float.exe" -Out "results" -Online %*
if exist "results\results.md" start "" notepad "results\results.md"
pause
