; ideOverlay's setup (PLAN.md M10). Built by `.\build.ps1 installer` with Inno Setup 6:
; installs for all users into Program Files, sets up Start with Windows through the app
; itself, and closes and restarts a running copy when upgrading.

#define AppName "ideOverlay"
#ifndef ExeFile
  #define ExeFile "..\build\release\ideOverlay.exe"
#endif
; The version comes from the built exe (src/app/Version.h), so it is set in one place.
#define AppVersion GetStringFileInfo(ExeFile, "ProductVersion")
#ifndef OutDir
  #define OutDir "..\dist"
#endif

[Setup]
; Never change AppId: it is how Windows and upgrades know this is the same app.
AppId={{A1DFC812-92D6-49F7-8B7D-DA648FA9A77E}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=ideobyte
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\{#AppName}
; Only admins can change Program Files: the overlay runs elevated from its task, so its
; exe must not sit where the user (or anything running as them) can replace it.
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
DisableProgramGroupPage=yes
DisableDirPage=auto
DisableReadyPage=yes
LicenseFile=..\LICENSE
SetupIconFile=..\res\app.ico
UninstallDisplayIcon={app}\ideOverlay.exe
UninstallDisplayName={#AppName}
WizardStyle=modern dynamic
OutputDir={#OutDir}
OutputBaseFilename=ideOverlay-setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
; The script closes a running copy itself (it saves its settings on the way out), so
; Restart Manager isn't needed.
CloseApplications=no
RestartApplications=no

[Tasks]
Name: autostart; Description: "Start with Windows (as administrator, so FPS and CPU temperature can be read)"
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#ExeFile}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"
Source: "..\THIRD-PARTY-NOTICES.md"; DestDir: "{app}"
Source: "..\third_party\pawnio-modules\COPYING"; DestDir: "{app}\licenses"; DestName: "PawnIO.Modules-LGPL-2.1.txt"

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\ideOverlay.exe"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\ideOverlay.exe"; Tasks: desktopicon

[Run]
; Start with Windows is the app's own scheduled task, made by the app (one way to make it).
; It replaces a task that pointed at another copy. Unticked, an existing task is removed.
Filename: "{app}\ideOverlay.exe"; Parameters: "--setup-task"; Tasks: autostart; Flags: runhidden waituntilterminated; StatusMsg: "Setting up Start with Windows..."
Filename: "{app}\ideOverlay.exe"; Parameters: "--remove-task"; Tasks: not autostart; Flags: runhidden waituntilterminated
; Started as the user: with the task in place, the app hands itself to the task and so runs
; as administrator; without it, it runs as the user and offers "Restart as admin".
; A silent update (M11) runs this too, so the overlay comes back after updating.
Filename: "{app}\ideOverlay.exe"; Description: "Start {#AppName} now"; Flags: postinstall nowait runasoriginaluser

[UninstallRun]
Filename: "{app}\ideOverlay.exe"; Parameters: "--remove-task"; Flags: runhidden waituntilterminated; RunOnceId: "RemoveTask"

[Code]
const
  WM_CLOSE = $0010;
  ControllerClass = 'ideOverlay.Controller';
  InstanceMutex = 'Local\ideOverlay.SingleInstance';

// Asks a running copy to exit (it saves its settings first) and waits up to 10 s for it.
// Returns false only if one is still running.
function CloseRunningCopy(): Boolean;
var
  Wnd: HWND;
  I: Integer;
begin
  Result := True;
  Wnd := FindWindowByClassName(ControllerClass);
  if Wnd = 0 then
    Exit;
  PostMessage(Wnd, WM_CLOSE, 0, 0);
  for I := 1 to 100 do
  begin
    if (FindWindowByClassName(ControllerClass) = 0) and not CheckForMutexes(InstanceMutex) then
      Exit;
    Sleep(100);
  end;
  Result := False;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not CloseRunningCopy() then
    Result := '{#AppName} is still running. Quit it from its tray icon, then try again.';
end;

function InitializeUninstall(): Boolean;
begin
  Result := CloseRunningCopy();
  if not Result then
    MsgBox('{#AppName} is still running. Quit it from its tray icon, then try again.', mbError, MB_OK);
end;

// Settings live in %APPDATA%\ideOverlay. Kept unless the user says otherwise (and always
// kept by a silent uninstall).
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Dir: String;
begin
  if CurUninstallStep <> usPostUninstall then
    Exit;
  Dir := ExpandConstant('{userappdata}\{#AppName}');
  if UninstallSilent() or not DirExists(Dir) then
    Exit;
  if MsgBox('Keep your {#AppName} settings?' + #13#10 + #13#10 +
            'They stay in ' + Dir + ' and are used again if you reinstall.',
            mbConfirmation, MB_YESNO) = IDNO then
    DelTree(Dir, True, True, True);
end;
