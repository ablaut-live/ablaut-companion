; Windows installer for Ablaut Companion.
; Build: ISCC.exe /DAppVersion=0.1.0 installer\companion.iss
; Expects the Release build in build\out\Release.

#ifndef AppVersion
  #define AppVersion "0.5.0-dev"
#endif
#define Out "..\build\out\Release"

[Setup]
AppId={{9E4D2B7C-3A61-4F0E-B8D5-71C6A2E94F18}
AppName=Ablaut Companion
AppVersion={#AppVersion}
AppPublisher=ablaut
AppPublisherURL=https://github.com/ablaut-live/ablaut-companion
AppSupportURL=https://github.com/ablaut-live/ablaut-companion/issues
AppUpdatesURL=https://github.com/ablaut-live/ablaut-companion/releases/latest
DefaultDirName={autopf}\Ablaut Companion
DefaultGroupName=Ablaut
DisableProgramGroupPage=yes
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=Ablaut-Companion-Setup-{#AppVersion}
SetupIconFile=..\engine\resources\ablaut.ico
UninstallDisplayIcon={app}\Ablaut Companion.exe
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
; Setup offers to close a running Companion before updating it.
CloseApplications=yes
RestartApplications=no
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: "autostart"; Description: "Start Ablaut Companion with Windows"; Flags: unchecked

[InstallDelete]
; Where a test build of the plugin installer put it before.
Type: filesandordirs; Name: "{autopf}\Ablaut\Companion"

[Files]
Source: "{#Out}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Ablaut Companion"; Filename: "{app}\Ablaut Companion.exe"

[Registry]
; The same value the app's "Start with Windows" box sets.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Ablaut Companion"; ValueData: """{app}\Ablaut Companion.exe"" --minimized"; Tasks: autostart; Flags: uninsdeletevalue

[Run]
Filename: "{app}\Ablaut Companion.exe"; Description: "Open Ablaut Companion"; Flags: nowait postinstall skipifsilent runasoriginaluser
; The app's own updater runs Setup silently: open the new version again.
Filename: "{app}\Ablaut Companion.exe"; Parameters: "{code:UpdatedAppParams}"; Flags: nowait runasoriginaluser; Check: IsUpdate

[Code]
function IsUpdate: Boolean;
begin
  Result := ExpandConstant('{param:UPDATE|0}') = '1';
end;

function UpdatedAppParams(Param: String): String;
begin
  if ExpandConstant('{param:RECONNECT|0}') = '1' then
    Result := '--reconnect'
  else
    Result := '';
end;

[UninstallRun]
Filename: "{cmd}"; Parameters: "/C taskkill /IM ""Ablaut Companion.exe"" /F"; Flags: runhidden; RunOnceId: "StopCompanion"
