@echo off
setlocal
pushd "%~dp0..\..\..\..\.."
powershell.exe -NoProfile -ExecutionPolicy Bypass -File Scripts\Build-EDK2.ps1 -Platform UefiApp/Apps/Orrery/Orrery.dsc -Architecture X64 -Target RELEASE -Toolchain CLANGPDB -SkipEnvironmentCheck
if errorlevel 1 goto fail
if not exist "%~dp0Bin\X64" mkdir "%~dp0Bin\X64"
copy /y Workspace\Build\UefiApp\Orrery\RELEASE_CLANGPDB\X64\Orrery.efi "%~dp0Bin\X64\Orrery.efi"
if errorlevel 1 goto fail
popd
exit /b 0
:fail
popd
exit /b 1
