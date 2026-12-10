; DynamicIsland.iss — per-user installer for Dynamic Island for Windows.
;
; Build: powershell -File scripts\build-installer.ps1   (or ISCC installer\DynamicIsland.iss)
; The version is read from the built exe's VERSIONINFO (which comes from
; version.h), so there is a single source of truth. Override for testing with
; ISCC /DAppVersion=1.5.1.
;
; Design:
;  - Never needs admin: PrivilegesRequired=lowest, installs to
;    %LOCALAPPDATA%\Programs\Dynamic Island for Windows by default.
;  - Settings live in %LOCALAPPDATA%\DynamicIslandForWindows and are never
;    touched by install or upgrade. Uninstall asks before deleting them and
;    never deletes them in silent mode.
;  - A running copy (any version) is closed by posting WM_CLOSE to its host
;    window and waiting for the process to exit; Restart Manager is the fallback.
;  - Silent command line for the updater:
;      DynamicIsland-Setup-x64.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /RELAUNCH

#ifndef SourceDir
  #define SourceDir "..\build\release"
#endif
#define ExeName "dynamic-island.exe"
#define ExeSource SourceDir + "\" + ExeName

#if !FileExists(ExeSource)
  #error Build the app first (build.bat release): {#ExeSource} not found.
#endif

#ifndef AppVersion
  #define VerMajor
  #define VerMinor
  #define VerPatch
  #define VerBuild
  #expr GetVersionComponents(ExeSource, VerMajor, VerMinor, VerPatch, VerBuild)
  #define AppVersion Str(VerMajor) + "." + Str(VerMinor) + "." + Str(VerPatch)
#endif

#define AppName "Dynamic Island for Windows"
#define AppPublisher "Dynamic Island for Windows contributors"
; build-installer.ps1 passes /DAppURL=https://github.com/<owner>/<repo> from DI_UPDATE_REPO.
#ifndef AppURL
  #define AppURL "https://github.com/devcode90/Dynamic-Island-for-Windows"
#endif
; Never change AppId: it is how upgrades find the previous installation.
#define AppId "{{59B0E1DC-3ECB-445B-9978-96E000852F17}"
#define AppIdPlain "{59B0E1DC-3ECB-445B-9978-96E000852F17}"

[Setup]
AppId={#AppId}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} Setup
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
; Per-user, no UAC prompt.
PrivilegesRequired=lowest
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
DefaultGroupName={#AppName}
UsePreviousAppDir=yes
UsePreviousTasks=yes
LicenseFile=..\LICENSE
SetupIconFile=..\resources\app.ico
UninstallDisplayIcon={app}\{#ExeName}
UninstallDisplayName={#AppName}
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1809: C++/WinRT media and notification APIs the app uses.
MinVersion=10.0.17763
OutputDir=..\build\installer
OutputBaseFilename=DynamicIsland-Setup-x64
Compression=lzma2/max
SolidCompression=yes
; Our own close logic runs first (PrepareToInstall); Restart Manager is the fallback.
CloseApplications=yes
CloseApplicationsFilter=*.exe
RestartApplications=no
SetupLogging=yes
; Code signing (Stage 7): ISCC /Ssigntool="signtool.exe sign /fd sha256 /tr ... $f" /DSign
#ifdef Sign
SignTool=signtool
SignedUninstaller=yes
#endif

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
english.TaskStartup=Start Dynamic Island when I sign in to Windows
english.TaskDesktop=Create a &desktop shortcut
english.LaunchApp=Launch Dynamic Island now
english.SettingsShortcut=Dynamic Island Settings

[Tasks]
; Checked by default on a fresh install. On an interactive upgrade the box shows
; the current state (Settings > System or Task Manager may have changed it); a
; silent upgrade (the updater) leaves it exactly as it is. Applied in code
; (ApplyStartupChoice), not [Registry], so a stale "disabled" flag in
; StartupApproved is cleared too.
Name: "startup"; Description: "{cm:TaskStartup}"
Name: "desktopicon"; Description: "{cm:TaskDesktop}"; Flags: unchecked

[Files]
Source: "{#ExeSource}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\settings.ini.example"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#ExeName}"; Comment: "Contextual activity layer for your desktop"
Name: "{autoprograms}\{cm:SettingsShortcut}"; Filename: "{app}\{#ExeName}"; Parameters: "--settings"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#ExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#ExeName}"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall skipifsilent
; Silent upgrades (the updater) relaunch only when asked to with /RELAUNCH.
Filename: "{app}\{#ExeName}"; Flags: nowait; Check: RelaunchAfterSilentInstall

[Code]
const
  HostWindowClass = 'DynamicIslandHostWindow';
  WM_CLOSE = $0010;
  SYNCHRONIZE = $00100000;
  WAIT_OBJECT_0 = 0;
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
  ApprovedKey = 'Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run';
  RunValue = 'DynamicIslandForWindows';
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#AppIdPlain}_is1';

var
  PreviousVersion: String;
  TasksPageInitialised: Boolean;

function GetWindowThreadProcessId(Wnd: HWND; var ProcessId: DWORD): DWORD;
  external 'GetWindowThreadProcessId@user32.dll stdcall';
function OpenProcess(Access: DWORD; Inherit: BOOL; ProcessId: DWORD): THandle;
  external 'OpenProcess@kernel32.dll stdcall';
function WaitForSingleObject(Handle: THandle; Milliseconds: DWORD): DWORD;
  external 'WaitForSingleObject@kernel32.dll stdcall';
function CloseHandle(Handle: THandle): BOOL;
  external 'CloseHandle@kernel32.dll stdcall';

function IsUpgrade(): Boolean;
begin
  Result := PreviousVersion <> '';
end;

// Asks a running copy to exit (works for every version: the host window class
// has not changed) and waits for its process to end so the exe is unlocked.
function CloseRunningApp(TimeoutMs: Integer): Boolean;
var
  Wnd: HWND;
  Pid: DWORD;
  Proc: THandle;
  Waited: Integer;
begin
  Result := True;
  Wnd := FindWindowByClassName(HostWindowClass);
  while Wnd <> 0 do
  begin
    Pid := 0;
    GetWindowThreadProcessId(Wnd, Pid);
    Proc := 0;
    if Pid <> 0 then
      Proc := OpenProcess(SYNCHRONIZE, False, Pid);
    Log(Format('Closing running Dynamic Island (pid %d).', [Pid]));
    PostMessage(Wnd, WM_CLOSE, 0, 0);
    if Proc <> 0 then
    begin
      if WaitForSingleObject(Proc, TimeoutMs) <> WAIT_OBJECT_0 then
        Result := False;
      CloseHandle(Proc);
    end else begin
      Waited := 0;
      while (FindWindowByClassName(HostWindowClass) = Wnd) and (Waited < TimeoutMs) do
      begin
        Sleep(200);
        Waited := Waited + 200;
      end;
      Sleep(500);
    end;
    if not Result then
    begin
      Log('Dynamic Island did not exit in time.');
      Exit;
    end;
    Wnd := FindWindowByClassName(HostWindowClass);  // another copy (e.g. portable)?
  end;
end;

function InitializeSetup(): Boolean;
var
  Prev, Cur: Int64;
begin
  Result := True;
  if not RegQueryStringValue(HKCU, UninstallKey, 'DisplayVersion', PreviousVersion) then
    PreviousVersion := '';
  if IsUpgrade() then
  begin
    Log('Previous version: ' + PreviousVersion);
    if StrToVersion(PreviousVersion, Prev) and StrToVersion('{#AppVersion}', Cur) and
       (ComparePackedVersion(Prev, Cur) > 0) then
    begin
      Result := SuppressibleMsgBox(
        'A newer version (' + PreviousVersion + ') of {#AppName} is already installed.' + #13#10#13#10 +
        'Install the older version {#AppVersion} anyway? Your settings are kept, but this version may not understand settings saved by the newer one.',
        mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES;
    end;
  end;
end;

procedure InitializeWizard();
begin
  if IsUpgrade() then
    WizardForm.WelcomeLabel2.Caption :=
      'Setup will update {#AppName} from version ' + PreviousVersion + ' to {#AppVersion}.' + #13#10#13#10 +
      'Your settings, File Tray and lyrics cache are kept. If Dynamic Island is running it will be closed during the update.' + #13#10#13#10 +
      'Click Next to continue.';
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := '';
  if IsUpgrade() then
    Result := 'Update:' + NewLine + Space + PreviousVersion + ' -> {#AppVersion} (settings are kept)' + NewLine + NewLine;
  Result := Result + MemoDirInfo + NewLine;
  if MemoTasksInfo <> '' then
    Result := Result + NewLine + MemoTasksInfo + NewLine;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not CloseRunningApp(15000) then
    Result := 'Dynamic Island is still running and could not be closed automatically.' + #13#10 +
              'Right-click its tray icon, choose Exit, then click Back and Next to try again.';
end;

// ------------------------------------------------------- Start with Windows --

// True when Windows will start the app at sign-in: the Run value exists and
// Task Manager has not disabled it (StartupApproved byte 0 odd = disabled).
function StartupEnabled(): Boolean;
var
  Cmd: String;
  Approved: AnsiString;
begin
  Result := RegQueryStringValue(HKCU, RunKey, RunValue, Cmd) and (Cmd <> '');
  if Result and RegQueryBinaryValue(HKCU, ApprovedKey, RunValue, Approved) and (Length(Approved) > 0) then
    Result := (Ord(Approved[1]) and 1) = 0;
end;

// Removes the Start-with-Windows entry if it points into this installation
// (it may have been created by the app itself rather than by Setup).
procedure RemoveStartupEntry();
var
  Cmd: String;
begin
  if RegQueryStringValue(HKCU, RunKey, RunValue, Cmd) then
    if Pos(Lowercase(ExpandConstant('{app}')), Lowercase(Cmd)) > 0 then
    begin
      RegDeleteValue(HKCU, RunKey, RunValue);
      RegDeleteValue(HKCU, ApprovedKey, RunValue);
      Log('Removed startup entry: ' + Cmd);
    end;
end;

function TasksGivenOnCommandLine(): Boolean;
var
  Tail: String;
begin
  Tail := Uppercase(GetCmdTail());
  Result := (Pos('/TASKS=', Tail) > 0) or (Pos('/MERGETASKS=', Tail) > 0);
end;

procedure ApplyStartupChoice();
var
  Cmd: String;
begin
  // The updater upgrades silently without /TASKS: keep the user's choice as is.
  if IsUpgrade() and WizardSilent() and not TasksGivenOnCommandLine() then
  begin
    Log('Silent upgrade: startup setting left unchanged.');
    Exit;
  end;
  if WizardIsTaskSelected('startup') then
  begin
    // Same value the app's StartupManager writes, so the two never duplicate.
    Cmd := '"' + ExpandConstant('{app}\{#ExeName}') + '" --autostart';
    if RegWriteStringValue(HKCU, RunKey, RunValue, Cmd) then
      Log('Startup entry written: ' + Cmd)
    else
      Log('Could not write the startup entry.');
    // Deleting our StartupApproved value returns it to the default (enabled).
    RegDeleteValue(HKCU, ApprovedKey, RunValue);
  end else
    RemoveStartupEntry();
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  // Silent installs also pass through here: never override their tasks.
  if (CurPageID = wpSelectTasks) and IsUpgrade() and not TasksPageInitialised and
     not WizardSilent() and not TasksGivenOnCommandLine() then
  begin
    TasksPageInitialised := True;
    if StartupEnabled() then
      WizardSelectTasks('startup')
    else
      WizardSelectTasks('!startup');
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    ApplyStartupChoice();
end;

function RelaunchAfterSilentInstall(): Boolean;
begin
  Result := WizardSilent() and (ExpandConstant('{param:RELAUNCH|0}') <> '0');
  if not Result then
    Result := WizardSilent() and (Pos('/RELAUNCH', Uppercase(GetCmdTail())) > 0);
end;

// ---------------------------------------------------------------- Uninstall --

function InitializeUninstall(): Boolean;
begin
  Result := CloseRunningApp(15000);
  if not Result then
    SuppressibleMsgBox('Dynamic Island is still running. Right-click its tray icon, choose Exit, then run the uninstaller again.',
      mbError, MB_OK, IDOK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
begin
  if CurUninstallStep = usUninstall then
    RemoveStartupEntry();
  if CurUninstallStep = usPostUninstall then
  begin
    DataDir := ExpandConstant('{localappdata}\DynamicIslandForWindows');
    // Never delete user data silently: in silent mode it is always kept.
    if DirExists(DataDir) and not UninstallSilent() then
    begin
      if MsgBox('Do you also want to delete your Dynamic Island settings and data?' + #13#10#13#10 +
                'This removes your settings, settings backups, File Tray list, lyrics cache and logs in:' + #13#10 +
                DataDir + #13#10#13#10 +
                'Choose No to keep them (recommended if you plan to reinstall).',
                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
      begin
        if DelTree(DataDir, True, True, True) then
          Log('Deleted user data: ' + DataDir)
        else
          MsgBox('Some files in ' + DataDir + ' could not be deleted.', mbInformation, MB_OK);
      end;
    end;
  end;
end;
