; Klara Windows Installer Script (Inno Setup 6+)
#ifndef AppVersion
  #define AppVersion "1.4.5"
#endif

[Setup]
AppId={{8D4F6A21-6C9B-4E73-A102-9B4C2E11F508}
AppName=Klara
AppVersion={#AppVersion}
AppVerName=Klara {#AppVersion}
AppPublisher=panpanda318
AppPublisherURL=https://github.com/sukibayashi/klara
AppSupportURL=https://github.com/sukibayashi/klara/issues
AppUpdatesURL=https://github.com/sukibayashi/klara/releases
DefaultDirName={localappdata}\Programs\Klara
DefaultGroupName=Klara
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
OutputDir=..\dist
OutputBaseFilename=Klara_v{#AppVersion}_Setup
SetupIconFile=..\assets\klara.ico
UninstallDisplayIcon={app}\Klara.exe
UninstallDisplayName=Klara {#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
CloseApplications=force
RestartApplications=no
ShowLanguageDialog=auto

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
Name: "chinesetraditional"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"

[CustomMessages]
english.LaunchAfter=Launch Klara after installation
chinesesimplified.LaunchAfter=安装完成后立即启动清澜 Klara
chinesetraditional.LaunchAfter=安裝完成後立即啟動清瀾 Klara
japanese.LaunchAfter=インストール完了後に Klara を起動する
korean.LaunchAfter=설치 완료 후 Klara 실행

english.CreateDesktopIcon=Create a desktop shortcut
chinesesimplified.CreateDesktopIcon=创建桌面快捷方式
chinesetraditional.CreateDesktopIcon=建立桌面捷徑
japanese.CreateDesktopIcon=デスクトップにショートカットを作成する
korean.CreateDesktopIcon=바탕 화면 바로 가기 만들기

english.LaunchAtStartup=Launch silently in system tray at Windows startup
chinesesimplified.LaunchAtStartup=开机时静默启动至系统托盘
chinesetraditional.LaunchAtStartup=開機時靜默啟動至系統匣
japanese.LaunchAtStartup=Windows 起動時にトレイへ最小化起動する
korean.LaunchAtStartup=Windows 시작 시 트레이로 자동 실행

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "{cm:LaunchAtStartup}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\Klara.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\KlaraEngine.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\Uninstall.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\deep_filter_ladspa.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\eq_profiles\Klara_Normal.txt"; DestDir: "{app}\eq_profiles"; Flags: ignoreversion onlyifdoesntexist
Source: "..\eq_profiles\Klara_Normal_Beat.txt"; DestDir: "{app}\eq_profiles"; Flags: ignoreversion onlyifdoesntexist
Source: "..\eq_profiles\Klara_Game_Balanced.txt"; DestDir: "{app}\eq_profiles"; Flags: ignoreversion onlyifdoesntexist
Source: "..\eq_profiles\Klara_Game_Footstep.txt"; DestDir: "{app}\eq_profiles"; Flags: ignoreversion onlyifdoesntexist
Source: "..\eq_profiles\Klara_Game_APEX.txt"; DestDir: "{app}\eq_profiles"; Flags: ignoreversion onlyifdoesntexist
Source: "..\eq_profiles\Klara_Game_Overwatch.txt"; DestDir: "{app}\eq_profiles"; Flags: ignoreversion onlyifdoesntexist
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_LICENSES.md"; DestDir: "{app}"; Flags: ignoreversion

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Klara"; ValueData: """{app}\Klara.exe"" --minimized"; Tasks: autostart; Flags: uninsdeletevalue

[Icons]
Name: "{group}\Klara"; Filename: "{app}\Klara.exe"; IconFilename: "{app}\Klara.exe"
Name: "{group}\Uninstall Klara"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Klara"; Filename: "{app}\Klara.exe"; IconFilename: "{app}\Klara.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Klara.exe"; Description: "{cm:LaunchAfter}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
; Delegate to Klara's UAC-aware Uninstall.exe /silent to cleanly stop Klara, unregister KlaraEngine.dll, restore 100% original system audio, and clean startup/cache traces
Filename: "{app}\Uninstall.exe"; Parameters: "/silent"; Flags: waituntilterminated; RunOnceId: "KlaraUninstallEngine"

[UninstallDelete]
Type: filesandordirs; Name: "{userappdata}\Klara"

[Code]
function FindWindowByClassName(ClassName: String): HWND;
  external 'FindWindowW@user32.dll stdcall';

function PostMessageW(hWnd: HWND; Msg: UINT; wParam: LongInt; lParam: LongInt): BOOL;
  external 'PostMessageW@user32.dll stdcall';

// Gracefully close any running Klara instance before upgrading/reinstalling so EQ bypass restores cleanly without audio pops
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Hwnd: HWND;
  I: Integer;
begin
  Result := '';
  Hwnd := FindWindowByClassName('KlaraMainWindow');
  if Hwnd <> 0 then
  begin
    PostMessageW(Hwnd, $0111, 3202, 0); // WM_COMMAND / IDM_EXIT
    for I := 0 to 25 do
    begin
      if FindWindowByClassName('KlaraMainWindow') = 0 then
        Break;
      Sleep(100);
    end;
  end;
end;
