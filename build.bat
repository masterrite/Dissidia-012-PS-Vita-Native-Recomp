@echo off
setlocal
rem Builds D012Native.vpk in WSL's Ubuntu. Double-click this file.
rem
rem Needs WSL with Ubuntu (wsl --install -d Ubuntu) and, in the game folder
rem beside this file, your EBOOT.ELF, OVL_BATTLE_APP.ELF, OVL_MENU_APP.ELF,
rem OVL_EXTRA_APP.ELF and LIBSUPPREACC.PRX.
rem
rem The source is copied to /root/D012Native inside Ubuntu (much faster to build
rem there), the build tools, the VitaSDK and FFmpeg are installed the first time,
rem and D012Native.vpk and d012_pmu.skprx are copied back beside this file.

set "HERE=%~dp0"
wsl -d Ubuntu -u root --exec true >nul 2>&1
if errorlevel 1 (
    echo WSL with Ubuntu is not installed. In an administrator PowerShell run:
    echo     wsl --install -d Ubuntu
    echo then restart Windows and double-click this file again.
    pause
    exit /b 1
)
if not exist "%HERE%game\EBOOT.ELF" (
    echo game\EBOOT.ELF is missing. Put your EBOOT.ELF and the four overlay files
    echo in the game folder beside this file (README.md, "Preparing the game files"^).
    pause
    exit /b 1
)
for /f "delims=" %%P in ('wsl -d Ubuntu -u root --exec wslpath -a "%HERE%."') do set "WHERE=%%P"

wsl -d Ubuntu -u root --exec bash -lc "set -e; command -v rsync >/dev/null || { apt-get update && apt-get install -y rsync; }; mkdir -p /root/D012Native; rsync -a --delete --exclude=/vita/work/ --exclude=/build/ --exclude=/build-tools/ --exclude=/.git/ --exclude='*.vpk' --exclude='*.skprx' '%WHERE%/' /root/D012Native/; cd /root/D012Native; sed -i 's/\r$//' setup-wsl.sh build.sh vita/*.sh vita/perf/*.sh; bash setup-wsl.sh; cp build/D012Native.vpk '%WHERE%/D012Native.vpk'; if [ -f build/d012_pmu.skprx ]; then cp build/d012_pmu.skprx '%WHERE%/d012_pmu.skprx'; fi; echo; echo Built: D012Native.vpk is beside build.bat."
if errorlevel 1 (
    echo.
    echo The build failed: the lines above say why.
)
pause
