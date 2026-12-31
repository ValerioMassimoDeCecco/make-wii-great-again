#define AppVersion GetEnv("WII_STUDIO_VERSION")
#define StudioExe GetEnv("WII_STUDIO_EXE")
#if AppVersion == "" || StudioExe == ""
  #error WII_STUDIO_VERSION and WII_STUDIO_EXE must be supplied
#endif

[Setup]
AppId=MakeWiiGreatAgain.Studio
AppName=Make Wii Great Again Studio
AppVersion={#AppVersion}
AppPublisher=Make Wii Great Again
SetupIconFile=studio.ico
DefaultDirName={localappdata}\Programs\Make Wii Great Again Studio
DefaultGroupName=Make Wii Great Again Studio
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputBaseFilename=MakeWiiGreatAgain_Studio_Setup
Compression=lzma2
SolidCompression=yes
UninstallDisplayIcon={app}\MakeWiiGreatAgain_Studio.exe
RestartApplications=no

[Languages]
Name: "italian"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "startmenuicon"; Description: "Crea collegamento nel menu Start"; Flags: checkedonce
Name: "desktopicon"; Description: "Crea collegamento sul desktop"; Flags: unchecked

[Files]
Source: "{#StudioExe}"; DestDir: "{app}"; Flags: ignoreversion

[InstallDelete]
Type: files; Name: "{app}\MakeWiiGreatAgainLauncher.exe"
Type: files; Name: "{userprograms}\Make Wii Great Again Launcher.lnk"

[Icons]
Name: "{userprograms}\Make Wii Great Again Studio"; Filename: "{app}\MakeWiiGreatAgain_Studio.exe"; WorkingDir: "{app}"; Tasks: startmenuicon
Name: "{userdesktop}\Make Wii Great Again Studio"; Filename: "{app}\MakeWiiGreatAgain_Studio.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\MakeWiiGreatAgain_Studio.exe"; WorkingDir: "{app}"; Flags: nowait; Check: RestartStudio
Filename: "{app}\MakeWiiGreatAgain_Studio.exe"; WorkingDir: "{app}"; Description: "Avvia Make Wii Great Again Studio"; Flags: nowait postinstall skipifsilent; Check: not RestartStudio

[Code]
function RestartStudio: Boolean;
begin
  Result := ExpandConstant('{param:RESTARTSTUDIO|0}') = '1';
end;
