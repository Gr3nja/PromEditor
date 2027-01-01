@echo off
rem ============================================================
rem  Build PromEditor.exe, then the installer with Inno Setup.
rem  Needs Inno Setup 6.3 or later: https://jrsoftware.org/isdl.php
rem  Set NOPAUSE=1 to skip the final pause.
rem ============================================================
setlocal
cd /d "%~dp0.."
set "RC="
set "EXITCODE=0"
set "OUTDIR=%CD%\output"

rem --- build.bat must not pause; this script waits once at the end ---
set "OLDNOPAUSE=%NOPAUSE%"
set "NOPAUSE=1"
call scripts\build.bat
if errorlevel 1 goto :fail
set "NOPAUSE=%OLDNOPAUSE%"

set "ISCC="
for %%D in ("%ProgramFiles(x86)%\Inno Setup 6" "%ProgramFiles%\Inno Setup 6" "%LocalAppData%\Programs\Inno Setup 6" "%ProgramFiles(x86)%\Inno Setup 7" "%ProgramFiles%\Inno Setup 7" "%LocalAppData%\Programs\Inno Setup 7") do (
  if not defined ISCC if exist "%%~D\ISCC.exe" set "ISCC=%%~D\ISCC.exe"
)
if not defined ISCC (
  echo [ERROR] Inno Setup was not found: https://jrsoftware.org/isdl.php
  goto :fail
)
if not exist installer\PromEditor.iss (
  echo [ERROR] installer\PromEditor.iss not found.
  goto :fail
)
set "APPVER="
for /f "tokens=3" %%V in ('findstr /b /c:"#define MyAppVersion" installer\PromEditor.iss') do set "APPVER=%%~V"
if not defined APPVER (
  echo [ERROR] MyAppVersion was not found in installer\PromEditor.iss.
  goto :fail
)
if not exist "%OUTDIR%" mkdir "%OUTDIR%"

"%ISCC%" /Q /O"%OUTDIR%" installer\PromEditor.iss
if errorlevel 1 goto :fail
if not exist "%OUTDIR%\PromEditor_Setup_%APPVER%.exe" goto :fail
echo.
echo Installer OK: "%OUTDIR%\PromEditor_Setup_%APPVER%.exe"
goto :done

:fail
echo.
echo [ERROR] Installer build failed.
set "EXITCODE=1"
set "NOPAUSE=%OLDNOPAUSE%"

:done
rem --- keep the window open when launched by double-click ---
echo %cmdcmdline% | find /i "/c" >nul
if not errorlevel 1 if not defined NOPAUSE pause
endlocal & exit /b %EXITCODE%
