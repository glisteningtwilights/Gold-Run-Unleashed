; Per-user installer for Gold Run Unleashed, built by the release workflows with Inno Setup.
; The installed copy keeps the program in its own folder and the player's data (game, mods, saves, settings) in local app data,
; so updating or uninstalling never touches saves or the player's APK. The marker file below is what tells the launcher it is the installed version.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\GoldRunUnleashed"
#endif

[Setup]
AppId={{8E3F2C6A-5B1D-4C2E-9A47-3D6B1F0A9C55}
AppName=Gold Run Unleashed
AppVersion={#AppVersion}
VersionInfoVersion=0.1.0.0
DefaultDirName={localappdata}\Programs\Gold Run Unleashed
DefaultGroupName=Gold Run Unleashed
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputBaseFilename=GoldRunUnleashed-Setup-{#AppVersion}
SetupIconFile=..\resources\app.ico
UninstallDisplayIcon={app}\GoldRunUnleashed.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=yes
RestartApplications=no

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion
Source: "install-marker.txt"; DestName: "GoldRunUnleashed.install"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Gold Run Unleashed"; Filename: "{app}\GoldRunUnleashed.exe"
Name: "{autodesktop}\Gold Run Unleashed"; Filename: "{app}\GoldRunUnleashed.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\GoldRunUnleashed.exe"; Description: "Start Gold Run Unleashed"; Flags: nowait postinstall skipifsilent
Filename: "{app}\GoldRunUnleashed.exe"; Flags: nowait; Check: WizardSilent
