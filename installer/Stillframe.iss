; Stillframe installer (Inno Setup 6)
; Per-user install: no admin rights needed.

#define AppName "Stillframe"
#define AppVersion "1.6.2"
#define AppExe "Stillframe.exe"

[Setup]
AppId={{8D2B6F41-93C7-4E1A-B5D0-2A7C9E4F6B58}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Somesh Thakur
AppPublisherURL=https://someshthakur.tech/Stillframe/
AppSupportURL=https://github.com/Somesh-Thakur/Stillframe/issues
AppUpdatesURL=https://github.com/Somesh-Thakur/Stillframe/releases
VersionInfoCompany=Somesh Thakur
VersionInfoDescription=Stillframe installer
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir=Output
OutputBaseFilename=Stillframe-Setup
SetupIconFile=..\Stillframe.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
ChangesAssociations=yes
; build-installer.bat passes /DSIGN and a "signtool" command when a code-signing certificate is set up
#ifdef SIGN
SignTool=signtool
SignedUninstaller=yes
#endif

[Tasks]
Name: "autostart"; Description: "Start Stillframe when I sign in to Windows"
Name: "openwith"; Description: "Add Stillframe to ""Open with"" for video files"
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
; dist\ = the player (Stillframe.exe) + the app window (app\StillframeApp.exe, self-contained)
Source: "..\dist\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{userprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{userdesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Stillframe"; ValueData: """{app}\{#AppExe}"" --minimized"; Tasks: autostart; Flags: uninsdeletevalue
; "Open with -> Stillframe" (does not change the default video player)
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "Stillframe (set as wallpaper)"; Tasks: openwith; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" --video ""%1"""; Tasks: openwith
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".mp4"; ValueData: ""; Tasks: openwith
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".m4v"; ValueData: ""; Tasks: openwith
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".mov"; ValueData: ""; Tasks: openwith
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".wmv"; ValueData: ""; Tasks: openwith
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".mkv"; ValueData: ""; Tasks: openwith
Root: HKCU; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".webm"; ValueData: ""; Tasks: openwith
Root: HKCU; Subkey: "Software\Classes\.mp4\OpenWithList\{#AppExe}"; ValueType: none; Tasks: openwith; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.mov\OpenWithList\{#AppExe}"; ValueType: none; Tasks: openwith; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.mkv\OpenWithList\{#AppExe}"; ValueType: none; Tasks: openwith; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.webm\OpenWithList\{#AppExe}"; ValueType: none; Tasks: openwith; Flags: uninsdeletekey

[Run]
Filename: "{app}\{#AppExe}"; Description: "Start Stillframe now"; Flags: postinstall nowait skipifsilent
; A silent update (winget upgrade) closed a running Stillframe: bring the wallpaper back
Filename: "{app}\{#AppExe}"; Parameters: "--minimized"; Flags: nowait skipifnotsilent; Check: WasRunning
; The Update button in the app passes /REOPEN=1: open the window again on the new version
Filename: "{app}\{#AppExe}"; Flags: nowait skipifnotsilent; Check: Reopen

[UninstallRun]
; Close Stillframe (your normal wallpaper comes back) and remove its autostart entry.
Filename: "{app}\{#AppExe}"; Parameters: "--cleanup"; RunOnceId: "StillframeCleanup"; Flags: waituntilterminated

[InstallDelete]
; Files from older versions that are no longer used
Type: files; Name: "{app}\app\*.tmp"
Type: files; Name: "{localappdata}\Stillframe\pexels.key"

[UninstallDelete]
Type: filesandordirs; Name: "{localappdata}\Stillframe"
; Taskbar engine settings and logs (its Explorer add-on copy is removed at next sign-in)
Type: files; Name: "{localappdata}\Ledge\Ledge.ini"
Type: files; Name: "{localappdata}\Ledge\*.log"
Type: files; Name: "{localappdata}\Ledge\notice.txt"

[Code]
var
  PlayerWasRunning: Boolean;

function Reopen: Boolean;
begin
  Result := ExpandConstant('{param:REOPEN|0}') = '1';
end;

function WasRunning: Boolean;
begin
  Result := PlayerWasRunning and not Reopen;
end;

// Close a running Stillframe the normal way before replacing its files.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ResultCode: Integer;
begin
  PlayerWasRunning := FindWindowByClassName('StillframeMain_v1') <> 0;
  if FileExists(ExpandConstant('{app}\{#AppExe}')) then
    Exec(ExpandConstant('{app}\{#AppExe}'), '--exit', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  // Close the app window too, so its files can be replaced.
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM StillframeApp.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  // Stillframe now includes the taskbar engine: close a separately installed Ledge so the two
  // never run at once (its settings in %LOCALAPPDATA%\Ledge carry over).
  if FileExists(ExpandConstant('{localappdata}\Programs\Ledge\Ledge.exe')) then
    Exec(ExpandConstant('{localappdata}\Programs\Ledge\Ledge.exe'), '--exit', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  RegDeleteValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Ledge');
  RegDeleteValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\RunOnce', 'StillframeTaskbarCleanup');
  Result := '';
end;

// Explorer keeps its copy of the taskbar add-on locked until sign-out: remove just those
// copies once at the next sign-in, and the folder only if it is then empty.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Dir: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    Dir := ExpandConstant('{localappdata}\Ledge');
    if DirExists(Dir) then
      RegWriteStringValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\RunOnce',
        'StillframeTaskbarCleanup', 'cmd.exe /c del /q "' + Dir + '\LedgeTap_run_*.dll" & rd "' + Dir + '"');
  end;
end;
