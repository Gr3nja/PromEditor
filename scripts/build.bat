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
set "LG=third_party\libgit2"
set "WV=third_party\webview2"
set "WVVER=1.0.4078.44"

rem --- add new .c files here only ---
set "SOURCES=src\main.c src\tree.c src\ui.c src\lang.c src\caption.c src\autoedit.c src\find.c src\tabs.c src\session.c src\backup.c src\run.c src\image.c src\colors.c src\gotoline.c src\minimap.c src\terminal.c src\dialog.c src\git.c src\changes.c src\gitpanel.c src\gitdiff.c src\diffview.c src\github.c src\gitsync.c src\account.c src\repos.c src\gitview.c src\publish.c src\preview.c src\welcome.c src\settings.c src\theme.c src\palette.c src\browser.c src\errline.c"

for %%F in (%SOURCES% src\app.rc src\promeditor.ico %SCI%\win32\scintilla.mak %LEX%\src\lexilla.mak %VT%\src\vterm.c %LG%\CMakeLists.txt) do if not exist "%%F" (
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

rem --- WebView2 SDK (headers and the static loader), downloaded once from NuGet ---
if exist "%WV%\build\native\x64\WebView2LoaderStatic.lib" goto :wv_ok
echo Downloading WebView2 SDK %WVVER% ...
if not exist "%WV%" mkdir "%WV%"
curl -fsSL -o "%WV%\sdk.nupkg" "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/%WVVER%"
if errorlevel 1 goto :fail
"%SystemRoot%\System32\tar.exe" -xf "%WV%\sdk.nupkg" -C "%WV%"
if errorlevel 1 goto :fail
del "%WV%\sdk.nupkg"
:wv_ok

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

rem --- git (libgit2), built once with CMake ---
if exist "build\libgit2\git2.dll" goto :libgit2_ok
where cmake >nul 2>nul
if errorlevel 1 (
    echo [ERROR] CMake not found. In the Visual Studio Installer add
    echo         "C++ CMake tools for Windows".
    goto :fail
)
cmake -S %LG% -B build\libgit2 -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DBUILD_TESTS=OFF -DBUILD_CLI=OFF -DUSE_HTTPS=WinHTTP
if errorlevel 1 goto :fail
cmake --build build\libgit2
if errorlevel 1 goto :fail
:libgit2_ok

rem --- terminal emulation (libvterm) ---
if not exist build\vterm mkdir build\vterm
cl /nologo /c /O2 /w /utf-8 /I%VT%\include /Fobuild\vterm\ %VT%\src\*.c
if errorlevel 1 goto :fail

rem --- application icon ---
rc /nologo /fo build\app.res src\app.rc
if errorlevel 1 goto :fail

cl /nologo /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /I%SCI%\include /I%LEX%\include /I%VT%\include /I%LG%\include /I%WV%\build\native\include /Fobuild\ /Febuild\PromEditor.exe %SOURCES% build\vterm\*.obj build\app.res build\libgit2\git2.lib user32.lib gdi32.lib comdlg32.lib comctl32.lib ole32.lib uuid.lib uxtheme.lib dwmapi.lib shell32.lib windowscodecs.lib msimg32.lib imm32.lib winhttp.lib advapi32.lib version.lib shlwapi.lib %WV%\build\native\x64\WebView2LoaderStatic.lib /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED
if errorlevel 1 goto :fail
copy /y "%SCI%\bin\Scintilla.dll" build\ >nul || goto :fail
copy /y "%LEX%\bin\Lexilla.dll" build\ >nul || goto :fail
copy /y "%SCI%\License.txt" build\Scintilla-License.txt >nul || goto :fail
copy /y "%LEX%\License.txt" build\Lexilla-License.txt >nul || goto :fail

copy /y "%VT%\LICENSE" build\libvterm-License.txt >nul || goto :fail

copy /y "build\libgit2\git2.dll" build\ >nul || goto :fail
copy /y "%LG%\COPYING" build\libgit2-License.txt >nul || goto :fail

copy /y "%WV%\LICENSE.txt" build\WebView2-License.txt >nul || goto :fail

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