@echo off
cd /d "%~dp0"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 || exit /b 1
chcp 65001 >nul
set "VSLANG=1033"
set "CMAKE_BUILD_PARALLEL_LEVEL=4"
set "OFFLINE_FLAG="
if exist "..\work\release\_deps" set "OFFLINE_FLAG=-DFETCHCONTENT_FULLY_DISCONNECTED=ON"
cmake -S . -B ..\work\win64 -G Ninja -DCMAKE_BUILD_TYPE=Release %OFFLINE_FLAG% || exit /b 1
start "" /belownormal /b /wait cmake --build ..\work\win64 -j 4 %*
exit /b %errorlevel%



