; Установщик NordTorrent. Ставит программу для текущего пользователя, прав администратора не просит.
; Сборка: packaging\pack.ps1 (он передаёт AppVersion и Source).

#ifndef AppVersion
  #define AppVersion "1.1.0"
#endif
#ifndef Source
  #define Source "..\dist\NordTorrent"
#endif

[Setup]
AppId={{6F2C0F0B-8D52-4B0E-9E55-4E4F52445431}
AppName=NordTorrent
AppVersion={#AppVersion}
AppVerName=NordTorrent {#AppVersion}
AppPublisher=NordTorrent
VersionInfoVersion={#AppVersion}
VersionInfoDescription=Установка NordTorrent
DefaultDirName={autopf}\NordTorrent
DefaultGroupName=NordTorrent
DisableProgramGroupPage=yes
DisableWelcomePage=no
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
WizardStyle=modern
SetupIconFile=..\resources\nordtorrent.ico
UninstallDisplayIcon={app}\NordTorrent.exe
UninstallDisplayName=NordTorrent
OutputDir=..\dist
OutputBaseFilename=NordTorrent-{#AppVersion}-setup
Compression=lzma2/max
SolidCompression=yes
ChangesAssociations=yes
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "torrent"; Description: "Открывать файлы .torrent в NordTorrent"; GroupDescription: "Торренты:"
Name: "magnet"; Description: "Открывать magnet-ссылки в NordTorrent"; GroupDescription: "Торренты:"
Name: "desktop"; Description: "Создать значок на рабочем столе"; GroupDescription: "Дополнительно:"
Name: "autostart"; Description: "Запускать NordTorrent вместе с Windows"; GroupDescription: "Дополнительно:"; Flags: unchecked

[Files]
Source: "{#Source}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[InstallDelete]
; Библиотеки прежней версии, которых в новой может не быть.
Type: files; Name: "{app}\*.dll"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\tls"
Type: filesandordirs; Name: "{app}\multimedia"

[Icons]
Name: "{autoprograms}\NordTorrent"; Filename: "{app}\NordTorrent.exe"
Name: "{autodesktop}\NordTorrent"; Filename: "{app}\NordTorrent.exe"; Tasks: desktop

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "NordTorrent"; ValueData: """{app}\NordTorrent.exe"" --minimized"; Tasks: autostart

[Run]
Filename: "{app}\NordTorrent.exe"; Description: "Запустить NordTorrent"; Flags: nowait postinstall skipifsilent

[Code]
var
  NeedChoice: Boolean; { Windows ждёт подтверждения от пользователя }
  AutostartSynced: Boolean;

{ Просит работающую программу сохранить состояние и закрыться. }
function CloseRunning(const Exe: String): Boolean;
var
  Code: Integer;
begin
  Result := True;
  if FileExists(Exe) then
    Result := Exec(Exe, '--quit', '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not CloseRunning(ExpandConstant('{app}\NordTorrent.exe')) then
    Result := 'NordTorrent сейчас работает и не закрывается. Завершите его: «Файл → Выход», затем нажмите «Назад» и «Далее».';
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  What: String;
  Code: Integer;
begin
  if CurStep <> ssPostInstall then
    Exit;
  if AutostartSynced and not WizardIsTaskSelected('autostart') then
    RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'NordTorrent');
  What := '';
  if WizardIsTaskSelected('torrent') then
    What := 'torrent';
  if WizardIsTaskSelected('magnet') then
  begin
    if What <> '' then
      What := What + ',';
    What := What + 'magnet';
  end;
  if What = '' then
    What := 'none'; { программа всё равно появится в списке «Открыть с помощью» }
  if Exec(ExpandConstant('{app}\NordTorrent.exe'), '--associate ' + What, '', SW_HIDE, ewWaitUntilTerminated, Code) then
    NeedChoice := Code = 2;
end;

{ При обновлении показывает автозапуск таким, каким его оставили в настройках программы, а не при
  прошлой установке. }
procedure SyncAutostart;
begin
  AutostartSynced := True;
  if not RegKeyExists(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{6F2C0F0B-8D52-4B0E-9E55-4E4F52445431}_is1') then
    Exit;
  if RegValueExists(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'NordTorrent') then
    WizardSelectTasks('autostart')
  else
    WizardSelectTasks('!autostart');
end;

{ Выбор, который пользователь сделал раньше, Windows разрешает менять только ему самому. }
procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpSelectTasks) and not AutostartSynced then
    SyncAutostart;
  if (CurPageID = wpFinished) and NeedChoice then
    WizardForm.FinishedLabel.Caption := WizardForm.FinishedLabel.Caption + #13#10#13#10
      + 'Сейчас файлы .torrent или magnet-ссылки открывает другая программа, и сменить её Windows разрешает только вам. '
      + 'После нажатия «Завершить» откроются параметры Windows: щёлкните «.torrent» и «MAGNET» и выберите NordTorrent.';
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Code: Integer;
begin
  Result := True;
  if (CurPageID = wpFinished) and NeedChoice and not WizardSilent then
    ShellExec('open', 'ms-settings:defaultapps?registeredAppUser=NordTorrent', '', '', SW_SHOWNORMAL, ewNoWait, Code);
end;

function InitializeUninstall(): Boolean;
begin
  Result := CloseRunning(ExpandConstant('{app}\NordTorrent.exe'));
  if not Result then
    MsgBox('NordTorrent сейчас работает и не закрывается. Завершите его: «Файл → Выход», и повторите удаление.', mbError, MB_OK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Code: Integer;
  Data: String;
begin
  if CurUninstallStep = usUninstall then
    Exec(ExpandConstant('{app}\NordTorrent.exe'), '--unregister-associations', '', SW_HIDE, ewWaitUntilTerminated, Code);
  if CurUninstallStep = usPostUninstall then
  begin
    Data := ExpandConstant('{userappdata}\NordTorrent');
    if DirExists(Data) and not UninstallSilent then
      if MsgBox('Удалить также список торрентов и настройки NordTorrent?' + #13#10 + 'Скачанные файлы останутся в любом случае.',
                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
        DelTree(Data, True, True, True);
  end;
end;
