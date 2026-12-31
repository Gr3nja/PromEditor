@echo off
rem  PromEditor build script (MSVC)
rem    Scripts\build.bat       : build -> build\PromEditor.exe
rem    Scripts\build.bat run   : build and launch
rem  Set NOPAUSE=1 to skip the final pause.
setlocal
rem  nmake reads env vars: an RC variable would override rc.exe
set "RC="
cd /d "%~dp0.."
set "EXITCODE=0"
set "VCVARS="
set "SCI=third_party\scintilla"
set "LEX=third_party\lexilla"
set "VT=third_party\libvterm"

rem --- add new .c files here only ---
set "SOURCES=src\main.c src\tree.c src\ui.c src\lang.c src\caption.c src\autoedit.c src\find.c src\tabs.c src\session.c src\backup.c src\run.c src\image.c src\colors.c src\gotoline.c src\minimap.c src\terminal.c"

for %%F in (%SOURCES% src\app.rc src\promeditor.ico %SCI%\win32\scintilla.mak %LEX%\src\lexilla.mak %VT%\src\vterm.c) do if not exist "%%F" (
    echo [ERROR] %%F not found.
    set "EXITCODE=1"
)
if "%EXITCODE%"=="1" goto :done

where cl >nul 2>nul
if not errorlevel 1 goto :compile

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS goto :novs
call "%VCVARS%" >nul
where cl >nul 2>nul
if not errorlevel 1 goto :compile

:novs
echo [ERROR] MSVC not found. Install "Desktop development with C++",
echo         or run this from "x64 Native Tools Command Prompt for VS".
set "EXITCODE=1"
goto :done

:compile
if not exist build mkdir build

rem --- do NOT force-kill the editor: unsaved work would be lost ---
tasklist /fi "imagename eq PromEditor.exe" | find /i "PromEditor.exe" >nul
if not errorlevel 1 (
    echo [ERROR] PromEditor is running. Save your work and close it.
    set "EXITCODE=1"
    goto :done
)

rem --- build the libraries once ---
if not exist "%SCI%\bin\Scintilla.dll" (
    pushd %SCI%\win32
    nmake /nologo -f scintilla.mak
    if errorlevel 1 (popd & goto :fail)
    popd
)
if not exist "%LEX%\bin\Lexilla.dll" (
    pushd %LEX%\src
    nmake /nologo -f lexilla.mak
    if errorlevel 1 (popd & goto :fail)
    popd
)

rem --- terminal emulation (libvterm) ---
if not exist build\vterm mkdir build\vterm
cl /nologo /c /O2 /w /utf-8 /I%VT%\include /Fobuild\vterm\ %VT%\src\*.c
if errorlevel 1 goto :fail

rem --- application icon ---
rc /nologo /fo build\app.res src\app.rc
if errorlevel 1 goto :fail

cl /nologo /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /I%SCI%\include /I%LEX%\include /I%VT%\include /Fobuild\ /Febuild\PromEditor.exe %SOURCES% build\vterm\*.obj build\app.res user32.lib gdi32.lib comdlg32.lib comctl32.lib ole32.lib uuid.lib uxtheme.lib dwmapi.lib shell32.lib windowscodecs.lib msimg32.lib imm32.lib /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED
if errorlevel 1 goto :fail
copy /y "%SCI%\bin\Scintilla.dll" build\ >nul || goto :fail
copy /y "%LEX%\bin\Lexilla.dll" build\ >nul || goto :fail
copy /y "%SCI%\License.txt" build\Scintilla-License.txt >nul || goto :fail
copy /y "%LEX%\License.txt" build\Lexilla-License.txt >nul || goto :fail

copy /y "%VT%\LICENSE" build\libvterm-License.txt >nul || goto :fail

echo [OK] build\PromEditor.exe
if /i "%~1"=="run" start "" "build\PromEditor.exe"
goto :done

:fail
echo [ERROR] Build failed.
set "EXITCODE=1"

:done
echo %cmdcmdline% | find /i "/c" >nul
if not errorlevel 1 if not "%EXITCODE%"=="0" if not defined NOPAUSE pause
endlocal & exit /b %EXITCODE%