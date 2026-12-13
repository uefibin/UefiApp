@echo off
setlocal
pushd "%~dp0"
if not exist esp\EFI\BOOT mkdir esp\EFI\BOOT
copy /y Bin\X64\Orrery.efi esp\EFI\BOOT\BOOTX64.EFI || goto fail
set "fw=..\..\..\..\Build\OvmfX64\DEBUG_CLANGPDB\FV\OVMF.fd"
if not exist "%fw%" goto fail
if not defined QEMU_EXE set "QEMU_EXE=..\..\..\..\..\Toolchain\qemu\qemu-system-x86_64.exe"
if not exist "%QEMU_EXE%" set "QEMU_EXE=qemu-system-x86_64.exe"
"%QEMU_EXE%" -name Orrery-v4.1 -machine q35 -accel tcg -m 256 -vga std -nic none -bios "%fw%" -drive format=raw,file=fat:ro:esp,readonly=on,if=virtio -no-reboot
if errorlevel 1 goto fail
popd
exit /b 0
:fail
echo Check QEMU_EXE, DevKit OVMF.fd and Build.cmd
pause
popd
exit /b 1
