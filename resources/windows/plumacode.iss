; SPDX-License-Identifier: MIT
; Copyright (c) 2026 SECURE CODE METADYNAMICS SL
;
; Inno Setup script for the PlumaCode installer (WIN-01, WIN-02). Built by
; scripts/package-windows.ps1, which passes /DVersion, /DSourceDir (the deployed app),
; /DOutputDir and /DRoot, and fills in the file types (the marker in [Registry]).
;
; Installs for the current user without administrator rights (or for everyone, if chosen),
; lists PlumaCode in "Open with" for text and code files (without changing any file type's own
; key: #228), and, optionally, "Open with PlumaCode"
; to the context menu of files, folders and the background of a folder. The uninstaller
; removes all of it.

[Setup]
AppId={{F25B236C-1A39-4426-AD52-57E209BAA351}
AppName=PlumaCode
AppVersion={#Version}
AppVerName=PlumaCode {#Version}
AppPublisher=SECURE CODE METADYNAMICS SL
AppPublisherURL=https://github.com/SecureCMD/PlumaCode
AppSupportURL=https://github.com/SecureCMD/PlumaCode/issues
VersionInfoVersion={#Version}
DefaultDirName={autopf}\PlumaCode
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=PlumaCode-{#Version}-Windows-x64-Setup
SetupIconFile={#Root}\resources\icons\plumacode.ico
UninstallDisplayIcon={app}\PlumaCode.exe
UninstallDisplayName=PlumaCode
LicenseFile={#Root}\LICENSE
WizardStyle=modern
; The language of the system, without asking (English if it is neither).
ShowLanguageDialog=auto
Compression=lzma2/max
SolidCompression=yes
ChangesAssociations=yes
; R-30: tells running programs that PATH changed (the addtopath task).
ChangesEnvironment=yes
CloseApplications=yes

[Languages]
; NF-09: the installer in the language of the system, English otherwise.
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"

[CustomMessages]
en.ContextMenuTask=Add "Open with PlumaCode" to the context menu of files and folders
es.ContextMenuTask=Añadir "Abrir con PlumaCode" al menú contextual de archivos y carpetas
en.OpenWith=Open with PlumaCode
es.OpenWith=Abrir con PlumaCode
en.TextDocument=Text Document (PlumaCode)
es.TextDocument=Documento de texto (PlumaCode)
en.PathTask=Add the plumacode command to PATH (to open WSL folders with "plumacode .")
es.PathTask=Añadir el comando plumacode al PATH (para abrir carpetas de WSL con "plumacode .")

[Tasks]
Name: "contextmenu"; Description: "{cm:ContextMenuTask}"
Name: "addtopath"; Description: "{cm:PathTask}"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\PlumaCode"; Filename: "{app}\PlumaCode.exe"
Name: "{autodesktop}\PlumaCode"; Filename: "{app}\PlumaCode.exe"; Tasks: desktopicon

[Registry]
; `PlumaCode` from Run (Win+R) and the Start menu search.
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\PlumaCode.exe"; ValueType: string; ValueName: ""; ValueData: "{app}\PlumaCode.exe"; Flags: uninsdeletekey

; "Open with": the application and the file type it offers.
Root: HKA; Subkey: "Software\Classes\Applications\PlumaCode.exe"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "PlumaCode"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Applications\PlumaCode.exe\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\PlumaCode.exe,0"
Root: HKA; Subkey: "Software\Classes\Applications\PlumaCode.exe\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\PlumaCode.exe"" ""%1"""
Root: HKA; Subkey: "Software\Classes\PlumaCode.File"; ValueType: string; ValueName: ""; ValueData: "{cm:TextDocument}"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\PlumaCode.File\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\PlumaCode.exe,0"
Root: HKA; Subkey: "Software\Classes\PlumaCode.File\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\PlumaCode.exe"" ""%1"""
;@EXTENSIONS@

; WIN-02: "Open with PlumaCode" on files, folders and the background of a folder (on Windows 11,
; under "Show more options").
Root: HKA; Subkey: "Software\Classes\*\shell\PlumaCode"; ValueType: string; ValueName: ""; ValueData: "{cm:OpenWith}"; Tasks: contextmenu; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\*\shell\PlumaCode"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\PlumaCode.exe,0"; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\*\shell\PlumaCode\command"; ValueType: string; ValueName: ""; ValueData: """{app}\PlumaCode.exe"" ""%1"""; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\Directory\shell\PlumaCode"; ValueType: string; ValueName: ""; ValueData: "{cm:OpenWith}"; Tasks: contextmenu; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Directory\shell\PlumaCode"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\PlumaCode.exe,0"; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\Directory\shell\PlumaCode\command"; ValueType: string; ValueName: ""; ValueData: """{app}\PlumaCode.exe"" ""%1"""; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\Directory\Background\shell\PlumaCode"; ValueType: string; ValueName: ""; ValueData: "{cm:OpenWith}"; Tasks: contextmenu; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Directory\Background\shell\PlumaCode"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\PlumaCode.exe,0"; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\Directory\Background\shell\PlumaCode\command"; ValueType: string; ValueName: ""; ValueData: """{app}\PlumaCode.exe"" ""%V"""; Tasks: contextmenu

[Run]
Filename: "{app}\PlumaCode.exe"; Description: "{cm:LaunchProgram,PlumaCode}"; Flags: nowait postinstall skipifsilent

[Code]
// R-30: {app}\bin (the plumacode command for WSL) in PATH, the user's or, installed for
// everyone, the system's. WSL adds Windows' PATH to its own, so "plumacode ." works there.
// The uninstaller takes it out again.
function PathKey(var Root: Integer): String;
begin
  if IsAdminInstallMode then begin
    Root := HKEY_LOCAL_MACHINE;
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment';
  end else begin
    Root := HKEY_CURRENT_USER;
    Result := 'Environment';
  end;
end;

function InPath(const Path, Dir: String): Boolean;
begin
  Result := Pos(';' + Lowercase(Dir) + ';', ';' + Lowercase(Path) + ';') > 0;
end;

// #228: versions up to 3.14.1 put PlumaCode.File in the OpenWithProgids of each extension, .bat
// and .cmd among them. That made the extension a key of its own in Software\Classes, without its
// class, and Windows then opened .bat files (and shortcuts to them) with PlumaCode. The value goes,
// and the keys it alone made too: never a key with anything else in it.
function KeyIsEmpty(Root: Integer; const Key: String): Boolean;
var
  Names: TArrayOfString;
  Value: String;
begin
  Result := False;
  if RegGetSubkeyNames(Root, Key, Names) and (GetArrayLength(Names) > 0) then exit;
  if RegGetValueNames(Root, Key, Names) and (GetArrayLength(Names) > 0) then exit;
  if RegQueryStringValue(Root, Key, '', Value) and (Value <> '') then exit;
  Result := True;
end;

procedure ForgetExtensions(Root: Integer);
var
  List, Ext, Key: String;
  P: Integer;
begin
  List := '@PREVIOUS_EXTENSIONS@' + ' ';
  while List <> '' do begin
    P := Pos(' ', List);
    Ext := Copy(List, 1, P - 1);
    Delete(List, 1, P);
    if Ext = '' then continue;
    Key := 'Software\Classes\' + Ext;
    if not RegKeyExists(Root, Key + '\OpenWithProgids') then continue;
    RegDeleteValue(Root, Key + '\OpenWithProgids', 'PlumaCode.File');
    if KeyIsEmpty(Root, Key + '\OpenWithProgids') then RegDeleteKeyIncludingSubkeys(Root, Key + '\OpenWithProgids');
    if KeyIsEmpty(Root, Key) then RegDeleteKeyIncludingSubkeys(Root, Key);
  end;
end;

procedure ForgetAllExtensions;
begin
  ForgetExtensions(HKEY_CURRENT_USER);
  if IsAdminInstallMode then ForgetExtensions(HKEY_LOCAL_MACHINE);
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Root: Integer;
  Key, Path, Dir: String;
begin
  if CurStep = ssPostInstall then ForgetAllExtensions;
  if (CurStep <> ssPostInstall) or not WizardIsTaskSelected('addtopath') then exit;
  Key := PathKey(Root);
  Dir := ExpandConstant('{app}\bin');
  if not RegQueryStringValue(Root, Key, 'Path', Path) then Path := '';
  if InPath(Path, Dir) then exit;
  if (Path <> '') and (Copy(Path, Length(Path), 1) <> ';') then Path := Path + ';';
  RegWriteExpandStringValue(Root, Key, 'Path', Path + Dir);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Root, P: Integer;
  Key, Path, Dir: String;
begin
  if CurUninstallStep <> usPostUninstall then exit;
  ForgetAllExtensions;
  Key := PathKey(Root);
  Dir := ExpandConstant('{app}\bin');
  if not RegQueryStringValue(Root, Key, 'Path', Path) then exit;
  Path := ';' + Path + ';';
  P := Pos(';' + Lowercase(Dir) + ';', Lowercase(Path));
  if P = 0 then exit;
  Delete(Path, P, Length(Dir) + 1);
  Path := Copy(Path, 2, Length(Path) - 2);
  RegWriteExpandStringValue(Root, Key, 'Path', Path);
end;
