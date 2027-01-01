@echo off
setlocal
REM Builds dist\ and installer\Output\Stillframe-Setup.exe.
REM
REM Code signing (optional). When a certificate is set up, every Stillframe program and the
REM installer are signed, which is what makes Windows SmartScreen trust the download over time.
REM Set ONE of these before running:
REM   set STILLFRAME_CERT_SHA1=<thumbprint>     a certificate in your Windows certificate store
REM                                             (also works for a USB token or Certum SimplySign)
REM   set STILLFRAME_SIGN_CMD=<full command>    any other signer, e.g. Azure Artifact Signing;
REM                                             the file to sign is appended at the end
REM See SIGNING.md.
cd /d "%~dp0"

call "%~dp0make-dist.bat" || exit /b 1

set "ISCC=C:\Program Files (x86)\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" echo ERROR: Inno Setup 6 not found.& exit /b 1

set "SIGNCMD="
if defined STILLFRAME_SIGN_CMD set "SIGNCMD=%STILLFRAME_SIGN_CMD%"
if defined SIGNCMD goto :sign
if not defined STILLFRAME_CERT_SHA1 goto :unsigned

REM Newest signtool.exe from the Windows SDK
set "KITS=%ProgramFiles(x86)%\Windows Kits\10\bin"
set "SIGNTOOL="
for /f "delims=" %%S in ('dir /b /s /o-n "%KITS%\signtool.exe" 2^>nul ^| findstr /i "\\x64\\"') do if not defined SIGNTOOL set "SIGNTOOL=%%S"
if not defined SIGNTOOL echo ERROR: signtool.exe not found - install the Windows SDK.& exit /b 1
set SIGNCMD="%SIGNTOOL%" sign /sha1 %STILLFRAME_CERT_SHA1% /fd sha256 /tr http://time.certum.pl /td sha256 /d Stillframe

:sign
echo Signing the programs...
for %%F in (dist\Stillframe.exe dist\StillframeWeb.exe dist\app\StillframeApp.exe dist\app\StillframeApp.dll dist\taskbar\Ledge.exe dist\taskbar\LedgeTap.dll) do if exist "%%F" %SIGNCMD% "%%F" || exit /b 1
REM Inno Setup wants quotes inside its sign command written as $q
set "ISSIGN=%SIGNCMD:"=$q%"
"%ISCC%" /Q /DSIGN "/Ssigntool=%ISSIGN% $f" installer\Stillframe.iss || exit /b 1
goto :done

:unsigned
echo No signing certificate set up: building an unsigned installer.
"%ISCC%" /Q installer\Stillframe.iss || exit /b 1

:done
echo.
echo   installer\Output\Stillframe-Setup.exe
powershell -NoProfile -Command "'  SHA256: ' + (Get-FileHash 'installer\Output\Stillframe-Setup.exe' -Algorithm SHA256).Hash"
endlocal
