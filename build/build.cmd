@echo off
setlocal EnableExtensions
pushd "%~dp0" || exit /b 1
call :build
set "result=%errorlevel%"
popd
exit /b %result%

:build
if not exist "%DXSDK_DIR%\Include\xnamath.h" goto sdk_missing
if not exist "%DXSDK_DIR%\Lib\x64\d3dx11.lib" goto sdk_missing
set "locator=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%locator%" goto tools_missing
set "vsroot="
for /f "usebackq delims=" %%I in (`"%locator%" -latest -products * -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsroot=%%I"
if not exist "%vsroot%\MSBuild\Current\Bin\MSBuild.exe" goto tools_missing
"%vsroot%\MSBuild\Current\Bin\MSBuild.exe" msbuild\Celeris.vcxproj /m /nologo /p:Configuration=Release /p:Platform=x64
exit /b %errorlevel%

:sdk_missing
echo Set DXSDK_DIR to the June 2010 DirectX SDK root.
exit /b 1

:tools_missing
echo Install Visual Studio Build Tools with MSBuild, MSVC v143 x64 and a Windows SDK.
exit /b 1

