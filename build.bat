@echo off
setlocal
REM Stillframe build script.  "build.bat analyze" also runs Microsoft's static code analysis.
echo ============================================
echo   Stillframe - Native C++ Build Script
echo ============================================

if exist Stillframe.exe Stillframe.exe --exit

set "VCVARS="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
) do (
    if exist %%P (
        set "VCVARS=%%~P"
        goto :found
    )
)
echo ERROR: Visual Studio x64 build environment (vcvars64.bat) not found!
exit /b 1

:found
call "%VCVARS%" >nul

REM Security hardening:
REM   /sdl        extra compile-time and run-time security checks
REM   /GS         stack buffer overrun detection
REM   /guard:cf   Control Flow Guard
REM   /CETCOMPAT  Intel CET shadow stack compatible
REM   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT  ASLR + DEP
set "CFLAGS=/nologo /O2 /MT /std:c++20 /EHsc /W4 /WX- /sdl /GS /guard:cf /utf-8 /DUNICODE /D_UNICODE"
set "LFLAGS=/SUBSYSTEM:WINDOWS /GUARD:CF /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT"
if /I "%~1"=="analyze" set "CFLAGS=%CFLAGS% /analyze /analyze:external-"

rc /nologo /fo Stillframe.res Stillframe.rc
if errorlevel 1 exit /b 1
cl %CFLAGS% Stillframe.cpp Stillframe.res /Fe:Stillframe.exe /link %LFLAGS%
if errorlevel 1 (
    echo FAILED compiling Stillframe.exe!
    exit /b 1
)
REM Web wallpaper host (needs the WebView2 SDK; the app build restores it from NuGet)
set "WV2="
for /d %%V in ("%USERPROFILE%\.nuget\packages\microsoft.web.webview2\*") do set "WV2=%%V\build\native"
if not defined WV2 (
    echo WARNING: WebView2 SDK not found - skipping StillframeWeb.exe. Build app\ once to restore it.
) else (
    cl %CFLAGS% /I"%WV2%\include" StillframeWeb.cpp Stillframe.res /Fe:StillframeWeb.exe /link %LFLAGS% /LIBPATH:"%WV2%\x64"
    if errorlevel 1 (
        echo FAILED compiling StillframeWeb.exe!
        exit /b 1
    )
)
del /q *.obj *.res *.nativecodeanalysis.xml 2>nul
echo   BUILD SUCCESSFUL!
endlocal
