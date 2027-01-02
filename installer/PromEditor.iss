
#define MyAppName "PromEditor"
#define MyAppVersion "1.1.0"
#define MyAppExe "PromEditor.exe"

[Setup]
AppId={{51363C5F-19E0-4FBD-97EB-584A65ECE536}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
DefaultDirName={autopf}\{#MyAppName}
DisableProgramGroupPage=yes

PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputBaseFilename={#MyAppName}_Setup_{#MyAppVersion}
SetupIconFile=..\src\promeditor.ico
UninstallDisplayIcon={app}\{#MyAppExe}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

CloseApplications=no

[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "contextmenu"; Description: "ファイルの右クリックに「PromEditor で開く」を追加する"; Flags: unchecked

[Files]
Source: "..\build\{#MyAppExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\Scintilla.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\Lexilla.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\git2.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\*-License.txt"; DestDir: "{app}\licenses"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\*\shell\PromEditor"; ValueType: string; ValueData: "PromEditor で開く"; Flags: uninsdeletekey; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\*\shell\PromEditor"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#MyAppExe}"; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\*\shell\PromEditor\command"; ValueType: string; ValueData: """{app}\{#MyAppExe}"" ""%1"""; Tasks: contextmenu

[Run]
Filename: "{app}\{#MyAppExe}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[Code]
const
  WV2 = '\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}';

function NotRunning(): Boolean;
begin
  Result := FindWindowByClassName('PromEditorMain') = 0;
  if not Result then
    SuppressibleMsgBox('PromEditor が起動しています。保存して終了してから、もう一度実行してください。',
      mbError, MB_OK, IDOK);
end;

function InitializeSetup(): Boolean;
begin
  Result := NotRunning();
end;

function InitializeUninstall(): Boolean;
begin
  Result := NotRunning();
end;

function HasWebView2(Root: Integer; Key: String): Boolean;
var
  V: String;
begin
  Result := RegQueryStringValue(Root, Key, 'pv', V) and (V <> '') and (V <> '0.0.0.0');
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and
     not HasWebView2(HKLM32, 'SOFTWARE' + WV2) and
     not HasWebView2(HKCU, 'Software' + WV2) then
    SuppressibleMsgBox('WebView2 ランタイムが見つかりません。ブラウザータブを使うには、' +
      'Microsoft の WebView2 ランタイムをインストールしてください。', mbInformation, MB_OK, IDOK);
end;
