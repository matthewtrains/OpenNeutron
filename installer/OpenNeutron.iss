; The installer, made by .github/workflows/windows.yml from the files of the portable version. Installs for the current user.
[Setup]
AppId={{B1D6A0C4-2B7E-4B0C-9E55-6F1C6B8E7A31}
AppName=OpenNeutron
AppVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\OpenNeutron
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile={#Files}\LICENSE
OutputBaseFilename=OpenNeutron-{#AppVersion}-setup
SetupIconFile={#Files}\launcher\OpenNeutron.ico
UninstallDisplayIcon={app}\OpenNeutron.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#Files}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{userprograms}\OpenNeutron"; Filename: "{app}\OpenNeutron.exe"
Name: "{userdesktop}\OpenNeutron"; Filename: "{app}\OpenNeutron.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\OpenNeutron.exe"; Description: "{cm:LaunchProgram,OpenNeutron}"; Flags: nowait postinstall skipifsilent
; Built games and saves are in the OpenNeutron folder of the user profile and stay when this is uninstalled.
