@echo off
setlocal DisableDelayedExpansion
set "PSPLLR_SOURCE_ROOT=%~dp0runtime"
set "PSPLLR_MSBUILD=%ProgramFiles%\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
if not exist "%PSPLLR_MSBUILD%" (
  echo Install Visual Studio 2022 Community C++ tools, MSVC 14.41 and Windows SDK 10.0.22621.0.
  exit /b 2
)
set "_CL_=/MP2"
set "VCPKG_ROOT=%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\vcpkg"
"%PSPLLR_MSBUILD%" "%PSPLLR_SOURCE_ROOT%\Windows\PPSSPP.sln" /t:PPSSPPHeadless /m:1 /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 /p:VCToolsVersion=14.41.34120 /p:WindowsTargetPlatformVersion=10.0.22621.0 /p:PreferredToolArchitecture=x64 /nologo /v:minimal
exit /b %errorlevel%
