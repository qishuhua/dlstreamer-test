; FaceAlert 人脸识别告警 Windows 安装脚本（Inno Setup 6）
; 编译: scripts\package_windows.ps1，或手动:
;   ISCC /DSourceRoot=<repo根目录> installer\face-alert.iss

#ifndef SourceRoot
#define SourceRoot ".."
#endif

#define AppVersion "1.0.0"
#define ServicePort "48080"

[Setup]
AppId={{32B53011-4179-4EB6-B0C6-451CB880812A}
AppName=FaceAlert 人脸识别告警
AppVersion={#AppVersion}
AppPublisher=FaceAlert
UninstallDisplayName=FaceAlert 人脸识别告警
; 每用户安装：不需要管理员权限，与用户目录数据、登录自启保持一致
DefaultDirName={localappdata}\Programs\FaceAlert
PrivilegesRequired=lowest
OutputDir={#SourceRoot}\dist
OutputBaseFilename=FaceAlertSetup-{#AppVersion}-x64
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
DisableProgramGroupPage=yes
MinVersion=10.0

[Files]
Source: "{#SourceRoot}\dist\staging\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
; 桌面/开始菜单图标：点击打开浏览器管理页面
Name: "{autodesktop}\人脸识别告警"; Filename: "http://localhost:{#ServicePort}/"; IconFilename: "{app}\face-alert.exe"; Comment: "打开人脸识别告警管理页面"
Name: "{autoprograms}\人脸识别告警"; Filename: "http://localhost:{#ServicePort}/"; IconFilename: "{app}\face-alert.exe"; Comment: "打开人脸识别告警管理页面"
; 登录自启：启动文件夹快捷方式（不写 HKCU Run，避免被终端安全软件的自启动项防护拦截）
Name: "{userstartup}\人脸识别告警"; Filename: "{app}\face-alert.exe"; WorkingDir: "{app}"; Comment: "登录后后台启动人脸识别告警服务"

[Run]
; 安装完成后立即后台启动服务
Filename: "{app}\face-alert.exe"; WorkingDir: "{app}"; Flags: nowait skipifdoesntexist

[Code]
var
  ResultCode: Integer;

function InitializeSetup(): Boolean;
begin
  // 覆盖安装时先结束正在运行的后台进程，避免文件占用
  Exec(ExpandConstant('{cmd}'), '/C taskkill /F /IM face-alert.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Sleep(1000);
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then begin
    // 卸载删除文件前结束后台进程
    Exec(ExpandConstant('{cmd}'), '/C taskkill /F /IM face-alert.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    Sleep(1000);
  end;
  if CurUninstallStep = usPostUninstall then begin
    // 交互式卸载时询问；静默卸载默认保留用户数据
    if not UninstallSilent() then begin
      if MsgBox('是否同时删除用户数据（人脸库、设置、事件记录）？', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then begin
        DelTree(ExpandConstant('{localappdata}\FaceAlert'), True, True, True);
      end;
    end;
  end;
end;
