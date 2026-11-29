@echo off
setlocal
echo ============================================
echo   Lull - Native C++ Build Script
echo ============================================

REM Close a running Lull so the .exe can be replaced
if exist Lull.exe Lull.exe --exit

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

if exist Lull.rc (
    rc /nologo /fo Lull.res Lull.rc
    if errorlevel 1 exit /b 1
)
cl /nologo /O2 /MT /EHsc /W3 /utf-8 /DUNICODE /D_UNICODE Lull.cpp Lull.res /Fe:Lull.exe /link /SUBSYSTEM:WINDOWS
if errorlevel 1 (
    echo FAILED compiling Lull.exe!
    exit /b 1
)
del /q *.obj 2>nul
echo   BUILD SUCCESSFUL!
endlocal
