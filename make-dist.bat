@echo off
setlocal
REM Builds everything the installer needs into dist\
REM   dist\Stillframe.exe      the always-running player (native C++)
REM   dist\app\                the Stillframe window (WinUI 3, self-contained)
cd /d "%~dp0"

call "%~dp0build.bat" analyze || exit /b 1

set "MSBUILD="
for %%P in (
    "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe"
    "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\amd64\MSBuild.exe"
) do if exist %%P set "MSBUILD=%%~P"
if not defined MSBUILD (
    echo ERROR: MSBuild from Visual Studio not found.
    exit /b 1
)

if exist dist rmdir /s /q dist
mkdir dist
"%MSBUILD%" app\StillframeApp.csproj /restore /p:Configuration=Release /p:Platform=x64 /v:m /nologo || exit /b 1
REM The regular build output is already self-contained; Publish drops the .xbf/.pri files
REM that unpackaged WinUI needs, so copy the build output instead.
robocopy "app\bin\x64\Release\net10.0-windows10.0.22621.0\win-x64" "dist\app" /E /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 exit /b 1

copy /y Stillframe.exe dist\ >nul
if exist StillframeWeb.exe copy /y StillframeWeb.exe dist\ >nul

REM Taskbar engine (Ledge), built from ..\Ledge and run by Stillframe in embedded mode
if exist "%~dp0..\Ledge\build.bat" (
    pushd "%~dp0..\Ledge"
    call "%~dp0..\Ledge\build.bat" || (popd & exit /b 1)
    popd
    mkdir dist\taskbar
    copy /y "%~dp0..\Ledge\Ledge.exe" dist\taskbar\ >nul
    copy /y "%~dp0..\Ledge\LedgeTap.dll" dist\taskbar\ >nul
) else (
    echo WARNING: ..\Ledge not found - building without the taskbar engine.
)
copy /y README.md dist\ >nul

REM Built-in scenes, with freshly rendered thumbnails (this also checks they all compile)
mkdir dist\scenes
for %%S in (scenes\*.hlsl) do (
    "%~dp0Stillframe.exe" --snapshot "%%~fS" "%%~dpnS.png" 640 360 4
    if errorlevel 1 (
        echo FAILED: scene %%~nxS does not compile
        exit /b 1
    )
    copy /y "%%S" dist\scenes\ >nul
    copy /y "%%~dpnS.png" dist\scenes\ >nul
)
echo.
echo   dist\ is ready.
endlocal
