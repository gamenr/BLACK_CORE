; =====================================================================================================
;  BLACK//CORE  -  Inno Setup script (first-time installer).
;  Updates after the first install are done by the Launcher itself (GitHub Releases), NOT by this Setup.
;  Build:  .\tools\make-setup.ps1      (or open this file in the Inno Setup Compiler and press Ctrl+F9)
; =====================================================================================================
#ifndef AppVersion
  #error AppVersion must be supplied from VERSION by tools/make-setup.ps1
#endif
#ifndef SrcDir
  #define SrcDir "..\build\Release"
#endif
#define AppName      "BLACK CORE"
#define AppPublisher "BLACK//CORE"
#define AppExe       "BLACK_CORE_Launcher.exe"

[Setup]
; Never change AppId: it is how Windows (and later Setup versions) recognise this installation.
AppId={{5130E584-7FA5-4F62-8858-F9C570CD6933}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
VersionInfoVersion={#AppVersion}.0
VersionInfoDescription={#AppName} Setup

; PER-USER install. The Launcher replaces files in the install folder without asking for administrator rights,
; so the folder must be writable by the normal user (default: %LOCALAPPDATA%\Programs\BLACK_CORE, NOT Program Files).
PrivilegesRequired=lowest
DefaultDirName={autopf}\BLACK_CORE
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UsePreviousAppDir=yes

ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763

OutputDir=..\release
OutputBaseFilename=BLACK_CORE_Setup_{#AppVersion}
SetupIconFile=..\resources\app.ico
UninstallDisplayIcon={app}\{#AppExe}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern

; close a running Launcher / app (Restart Manager) instead of failing on locked files
CloseApplications=yes
CloseApplicationsFilter=BLACK_CORE.exe,BLACK_CORE_Launcher.exe
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SrcDir}\BLACK_CORE.exe";          DestDir: "{app}";     Flags: ignoreversion
Source: "{#SrcDir}\BLACK_CORE_Launcher.exe"; DestDir: "{app}";     Flags: ignoreversion
Source: "{#SrcDir}\web\*";                  DestDir: "{app}\web"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
; shortcuts open the LAUNCHER so every start checks for updates
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}";  Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; the Launcher adds/replaces files after Setup ran (updates, .bcold leftovers): remove the whole app folder
Type: filesandordirs; Name: "{app}"

[Code]
const
  WebView2Id = '{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}';

function HasRuntimeVersion(RootKey: Integer; const SubKey: String): Boolean;
var
  V: String;
begin
  Result := False;
  if RegQueryStringValue(RootKey, SubKey, 'pv', V) then
    Result := (V <> '') and (V <> '0.0.0.0');
end;

// Microsoft Edge WebView2 Evergreen Runtime (needed to draw the UI). Preinstalled on current Windows 11.
function IsWebView2Installed: Boolean;
var
  Key: String;
begin
  Key := 'Microsoft\EdgeUpdate\Clients\' + WebView2Id;
  Result := HasRuntimeVersion(HKLM32, 'SOFTWARE\' + Key)
         or HasRuntimeVersion(HKLM64, 'SOFTWARE\' + Key)
         or HasRuntimeVersion(HKCU, 'Software\' + Key);
end;

function InitializeSetup: Boolean;
begin
  Result := True;
  if (not WizardSilent) and (not IsWebView2Installed) then
    Result := MsgBox('Microsoft Edge WebView2 Runtime was not found on this PC.' + #13#10 +
                     'BLACK CORE needs it to display its windows.' + #13#10#13#10 +
                     'Install it from:' + #13#10 +
                     'https://go.microsoft.com/fwlink/p/?LinkId=2124703' + #13#10#13#10 +
                     'Continue installing BLACK CORE anyway?', mbConfirmation, MB_YESNO) = IDYES;
end;

// Refuse folders that need administrator rights: automatic updates could not write there.
function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir: String;
begin
  Result := True;
  if CurPageID = wpSelectDir then
  begin
    Dir := AddBackslash(Lowercase(WizardDirValue));
    if (Pos(AddBackslash(Lowercase(ExpandConstant('{commonpf32}'))), Dir) = 1) or
       (Pos(AddBackslash(Lowercase(ExpandConstant('{commonpf64}'))), Dir) = 1) or
       (Pos(AddBackslash(Lowercase(ExpandConstant('{win}'))), Dir) = 1) then
    begin
      MsgBox('Please choose a folder you can write to without administrator rights ' +
             '(for example inside your user profile).' + #13#10 +
             'BLACK CORE updates itself and cannot do that inside Program Files or Windows folders.', mbError, MB_OK);
      Result := False;
    end;
  end;
end;

// Offer (default: NO) to remove settings, history, backups and logs.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    DataDir := ExpandConstant('{localappdata}\BLACK_CORE');
    if DirExists(DataDir) and (not UninstallSilent) then
      if MsgBox('Also delete BLACK CORE settings, update history, backups and logs?' + #13#10#13#10 +
                'Note: tweaks you applied to Windows STAY active and can no longer be reverted from the app. ' +
                'Choose No if you want to keep this data (recommended), or use REVERT ALL in BLACK CORE first.',
                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
        DelTree(DataDir, True, True, True);
  end;
end;
