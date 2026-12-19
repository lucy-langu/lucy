#define AppName "Lucy"
#define AppVersion "2.1.0"
#define AppPublisher "Nimacpp"
#define AppExe "lucy.exe"

[Setup]
AppId={{A72B8B8A-5D3B-4A8E-9D19-210000000001}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\Lucy
DefaultGroupName=Lucy
DisableProgramGroupPage=yes
OutputDir=..\..\dist\windows
OutputBaseFilename=Lucy-2.1.0-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesInstallIn64BitMode=x64
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
UninstallDisplayIcon={app}\lucy.exe
SetupIconFile=..\..\assets\lucy.ico
ChangesEnvironment=yes

[Tasks]
Name: "modifypath"; Description: "Add Lucy to PATH"; Flags: unchecked

[Files]
Source: "..\..\build-windows\install-root\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; Create the one per-user config in the user's home, never in the install or project folders.
Source: "..\..\packaging\lucyrc.windows"; DestDir: "{userprofile}"; DestName: ".lucyrc"; Flags: onlyifdoesntexist uninsneveruninstall

[InstallDelete]
; Remove the legacy Paw binary that older Lucy installers placed beside lucy.exe.
Type: files; Name: "{app}\paw.exe"

[Icons]
Name: "{group}\Lucy command prompt"; Filename: "{sys}\cmd.exe"; Parameters: "/k set ""PATH={app};%PATH%"""
Name: "{group}\Uninstall Lucy"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\lucy.exe"; Parameters: "--version"; Flags: runhidden waituntilterminated; Description: "Verify Lucy installation"; StatusMsg: "Checking Lucy installation..."

[Code]
var
  EnvironmentRoot: Integer;

function SelectedEnvironmentRoot(): Integer;
begin
  if IsAdminInstallMode then
    Result := HKEY_LOCAL_MACHINE
  else
    Result := HKEY_CURRENT_USER;
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  CurrentPath: string;
  AppPath: string;
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('modifypath') then
  begin
    AppPath := ExpandConstant('{app}');
    EnvironmentRoot := SelectedEnvironmentRoot();
    if RegQueryStringValue(EnvironmentRoot, 'Environment', 'Path', CurrentPath) then
    begin
      if Pos(Lowercase(AppPath), Lowercase(CurrentPath)) = 0 then
        RegWriteExpandStringValue(EnvironmentRoot, 'Environment', 'Path', CurrentPath + ';' + AppPath);
    end
    else
      RegWriteExpandStringValue(EnvironmentRoot, 'Environment', 'Path', AppPath);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  CurrentPath: string;
  AppPath: string;
  NewPath: string;
begin
  if CurUninstallStep = usUninstall then
  begin
    AppPath := ExpandConstant('{app}');
    EnvironmentRoot := SelectedEnvironmentRoot();
    if RegQueryStringValue(EnvironmentRoot, 'Environment', 'Path', CurrentPath) then
    begin
      NewPath := CurrentPath;
      StringChangeEx(NewPath, ';' + AppPath, '', True);
      StringChangeEx(NewPath, AppPath + ';', '', True);
      if CompareText(NewPath, AppPath) = 0 then NewPath := '';
      RegWriteExpandStringValue(EnvironmentRoot, 'Environment', 'Path', NewPath);
    end;
  end;
end;
