@echo off
cd /d "%~dp0"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 || exit /b 1
chcp 65001 >nul
set "VSLANG=1033"
cmake -S . -B ..\work\win64 -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build ..\work\win64 %*



