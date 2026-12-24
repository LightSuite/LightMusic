; LightMusic per-user installer (no admin rights). Build with:
;   ISCC.exe /DAppVersion=<version> installer\LightMusic.iss
; Override the exe location with /DExePath=... when building elsewhere.

#ifndef AppVersion
  #define AppVersion "1.1.0"
#endif
#ifndef ExePath
  #define ExePath "..\build\LightMusic.exe"
#endif

[Setup]
AppId={{51174A4B-9780-46BF-9154-75CB20CC3D1C}
AppName=LightMusic
AppVersion={#AppVersion}
AppPublisher=LightSuite
AppPublisherURL=https://github.com/LightSuite/LightMusic
AppSupportURL=https://github.com/LightSuite/LightMusic/issues
DefaultDirName={localappdata}\Programs\LightMusic
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19045
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=LightMusic-v{#AppVersion}-win64-setup
Compression=lzma2
SolidCompression=yes
CloseApplications=yes
UninstallDisplayIcon={app}\LightMusic.exe

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: checkedonce

[Files]
Source: "{#ExePath}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\LightMusic"; Filename: "{app}\LightMusic.exe"; Comment: "LightMusic"
Name: "{autodesktop}\LightMusic"; Filename: "{app}\LightMusic.exe"; Comment: "LightMusic"; Tasks: desktopicon

[Run]
Filename: "{app}\LightMusic.exe"; Description: "Launch LightMusic"; Flags: nowait postinstall skipifsilent
